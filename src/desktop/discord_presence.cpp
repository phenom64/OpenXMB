#include "openxmb/desktop/discord_presence.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace openxmb::desktop::discord {
namespace {

constexpr std::size_t kHeader = 8;
constexpr std::uint32_t kMaxFrame = 64U * 1024U;
constexpr std::size_t kMaxField = 128;

void put_u32(std::string& out, std::uint32_t v) {
  for(int i = 0; i < 4; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFFU));
}
[[nodiscard]] std::uint32_t get_u32(const std::string& b, std::size_t o) {
  std::uint32_t v = 0;
  for(std::size_t i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(b[o + i])) << (8 * i);
  return v;
}

// Clamps to Discord's field limit without splitting a UTF-8 sequence.
[[nodiscard]] std::string clamp(std::string_view text) {
  if(text.size() <= kMaxField) return std::string(text);
  std::size_t end = kMaxField;
  while(end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) --end;
  return std::string(text.substr(0, end));
}

// Discord rejects one-character text fields.
void put_text(nlohmann::json& object, const char* key, std::string_view text) {
  auto value = clamp(text);
  if(value.size() >= 2) object[key] = std::move(value);
}

[[nodiscard]] std::int64_t current_process_id() {
#ifdef _WIN32
  return static_cast<std::int64_t>(GetCurrentProcessId());
#else
  return static_cast<std::int64_t>(getpid());
#endif
}

#ifdef _WIN32
class LocalTransport final : public Transport {
  HANDLE pipe_{INVALID_HANDLE_VALUE};
public:
  ~LocalTransport() override { close(); }
  bool connect() override {
    close();
    for(int i = 0; i < 10; ++i) {
      const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
      pipe_ = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
      if(pipe_ != INVALID_HANDLE_VALUE) return true;
    }
    return false;
  }
  bool write(std::string_view bytes) override {
    while(!bytes.empty()) {
      DWORD written = 0;
      if(!WriteFile(pipe_, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || written == 0) return false;
      bytes.remove_prefix(written);
    }
    return true;
  }
  bool read(std::string& into, std::chrono::milliseconds timeout) override {
    const auto until = std::chrono::steady_clock::now() + timeout;
    for(;;) {
      DWORD available = 0;
      if(!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr)) return false;
      if(available > 0) {
        std::string chunk(available, '\0');
        DWORD got = 0;
        if(!ReadFile(pipe_, chunk.data(), available, &got, nullptr)) return false;
        into.append(chunk.data(), got);
        return true;
      }
      if(std::chrono::steady_clock::now() >= until) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  void close() override {
    if(pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
    pipe_ = INVALID_HANDLE_VALUE;
  }
};
#else
[[nodiscard]] std::vector<std::filesystem::path> socket_directories() {
  std::vector<std::filesystem::path> roots;
  for(const char* name : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"})
    if(const char* value = std::getenv(name); value && *value) roots.emplace_back(value);
  roots.emplace_back("/tmp");
  std::vector<std::filesystem::path> out;
  // Flatpak and Snap Discord builds place the socket in their own sandboxes.
  for(const auto& root : roots)
    for(const char* sub : {"", "app/com.discordapp.Discord", "app/com.discordapp.DiscordCanary", "snap.discord",
                           ".flatpak/dev.vencord.Vesktop/xdg-run"})
      out.push_back(*sub ? root / sub : root);
  return out;
}

class LocalTransport final : public Transport {
  int fd_{-1};
public:
  ~LocalTransport() override { close(); }
  bool connect() override {
    close();
    for(const auto& dir : socket_directories())
      for(int i = 0; i < 10; ++i) {
        const std::string path = (dir / ("discord-ipc-" + std::to_string(i))).string();
        sockaddr_un address{};
        if(path.size() >= sizeof(address.sun_path)) continue;
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
        fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if(fd_ < 0) return false;
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(fd_, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        if(::connect(fd_, reinterpret_cast<const sockaddr*>(&address), sizeof address) == 0) return true;
        ::close(fd_);
        fd_ = -1;
      }
    return false;
  }
  bool write(std::string_view bytes) override {
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    while(!bytes.empty()) {
      const auto sent = ::send(fd_, bytes.data(), bytes.size(), flags);
      if(sent < 0 && errno == EINTR) continue;
      if(sent <= 0) return false;
      bytes.remove_prefix(static_cast<std::size_t>(sent));
    }
    return true;
  }
  bool read(std::string& into, std::chrono::milliseconds timeout) override {
    pollfd p{fd_, POLLIN, 0};
    const int ready = ::poll(&p, 1, static_cast<int>(timeout.count()));
    if(ready < 0) return errno == EINTR;
    if(ready == 0) return true;
    std::array<char, 4096> chunk{};
    const auto got = ::recv(fd_, chunk.data(), chunk.size(), 0);
    if(got <= 0) return false;
    into.append(chunk.data(), static_cast<std::size_t>(got));
    return true;
  }
  void close() override {
    if(fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }
};
#endif

} // namespace

std::string encode_frame(Opcode opcode, std::string_view json) {
  std::string out;
  out.reserve(kHeader + json.size());
  put_u32(out, static_cast<std::uint32_t>(opcode));
  put_u32(out, static_cast<std::uint32_t>(json.size()));
  out.append(json);
  return out;
}

std::optional<Frame> take_frame(std::string& buffer) {
  if(buffer.size() < kHeader) return std::nullopt;
  const std::uint32_t opcode = get_u32(buffer, 0), length = get_u32(buffer, 4);
  if(opcode > static_cast<std::uint32_t>(Opcode::pong) || length > kMaxFrame) throw std::runtime_error("corrupt Discord IPC frame");
  if(buffer.size() < kHeader + length) return std::nullopt;
  Frame frame{static_cast<Opcode>(opcode), buffer.substr(kHeader, length)};
  buffer.erase(0, kHeader + length);
  return frame;
}

std::string handshake_payload(std::string_view client_id) {
  return nlohmann::json{{"v", 1}, {"client_id", std::string(client_id)}}.dump();
}

std::string set_activity_payload(const std::optional<Activity>& activity, std::int64_t process_id, std::string_view nonce) {
  nlohmann::json args{{"pid", process_id}};
  if(activity) {
    nlohmann::json a = nlohmann::json::object();
    put_text(a, "details", activity->details);
    put_text(a, "state", activity->state);
    if(activity->start_unix_seconds) a["timestamps"] = {{"start", activity->start_unix_seconds}};
    nlohmann::json assets = nlohmann::json::object();
    put_text(assets, "large_image", activity->large_image);
    put_text(assets, "large_text", activity->large_text);
    put_text(assets, "small_image", activity->small_image);
    put_text(assets, "small_text", activity->small_text);
    if(!assets.empty()) a["assets"] = std::move(assets);
    args["activity"] = std::move(a);
  } else {
    args["activity"] = nullptr;
  }
  return nlohmann::json{{"cmd", "SET_ACTIVITY"}, {"args", std::move(args)}, {"nonce", std::string(nonce)}}.dump();
}

std::string platform_label(std::string_view runner, std::string_view provider) {
  if(runner == "rpcs3" || provider == "rpcs3") return "PlayStation 3";
  if(runner == "pcsx2") return "PlayStation 2";
  if(runner == "duckstation") return "PlayStation";
  if(runner == "ppsspp") return "PlayStation Portable";
  if(runner == "retroarch") return "RetroArch";
  if(runner == "steam") return "Steam";
  if(runner == "youtube") return "YouTube";
  return "PC";
}

std::unique_ptr<Transport> make_local_transport() { return std::make_unique<LocalTransport>(); }

struct RichPresence::Impl {
  std::string client_id;
  TransportFactory factory;
  Timing timing;
  mutable std::mutex lock;
  std::condition_variable wake;
  std::optional<Activity> desired;
  std::uint64_t desired_version{0};
  bool stop{false};
  std::atomic<bool> is_connected{false};
  std::thread worker;

  // Sleeps until `delay` passes, stop is requested or a new presence arrives
  // (`wake_on_publish`). Returns false when stopping.
  bool idle(std::chrono::milliseconds delay, std::uint64_t seen_version, bool wake_on_publish) {
    std::unique_lock l(lock);
    wake.wait_for(l, delay, [&] { return stop || (wake_on_publish && desired_version != seen_version); });
    return !stop;
  }

  void run() {
    std::uint64_t sent_version = 0;
    std::uint64_t nonce = 0;
    auto backoff = timing.retry_min;
    while(true) {
      {
        std::scoped_lock l(lock);
        if(stop) return;
      }
      std::unique_ptr<Transport> transport;
      try {
        transport = factory();
      } catch(...) {
      }
      bool ready = false;
      std::string buffer;
      if(transport && transport->connect() && transport->write(encode_frame(Opcode::handshake, handshake_payload(client_id)))) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        try {
          while(!ready && std::chrono::steady_clock::now() < until && transport->read(buffer, timing.poll))
            while(auto frame = take_frame(buffer)) {
              if(frame->opcode == Opcode::close) break;
              const auto message = nlohmann::json::parse(frame->json, nullptr, false);
              if(!message.is_discarded() && message.value("evt", std::string{}) == "READY") ready = true;
            }
        } catch(...) {
          ready = false;
        }
      }
      if(!ready) {
        if(transport) transport->close();
        if(!idle(backoff, 0, false)) return;
        backoff = std::min(backoff * 2, timing.retry_max);
        continue;
      }
      backoff = timing.retry_min;
      is_connected = true;
      sent_version = 0;   // a fresh connection has no presence yet
      bool alive = true;
      while(alive) {
        std::optional<Activity> pending;
        std::uint64_t version = 0;
        {
          std::scoped_lock l(lock);
          if(stop) break;
          version = desired_version;
          if(version != sent_version) pending = desired;
        }
        if(version != sent_version) {
          alive = transport->write(encode_frame(Opcode::frame, set_activity_payload(pending, current_process_id(), std::to_string(++nonce))));
          if(alive) sent_version = version;
        }
        if(!alive) break;
        alive = transport->read(buffer, timing.poll);
        try {
          while(alive)
            if(auto frame = take_frame(buffer)) {
              if(frame->opcode == Opcode::close) alive = false;
              else if(frame->opcode == Opcode::ping) alive = transport->write(encode_frame(Opcode::pong, frame->json));
            } else {
              break;
            }
        } catch(...) {
          alive = false;
        }
        if(alive && !idle(std::chrono::milliseconds(0), sent_version, true)) break;
      }
      is_connected = false;
      transport->close();
      {
        std::scoped_lock l(lock);
        if(stop) return;
      }
      if(!idle(timing.retry_min, 0, false)) return;
    }
  }
};

RichPresence::RichPresence(std::string client_id, TransportFactory factory, Timing timing) : impl_(std::make_shared<Impl>()) {
  impl_->client_id = std::move(client_id);
  impl_->factory = std::move(factory);
  impl_->timing = timing;
  impl_->worker = std::thread([impl = impl_] { impl->run(); });
}

RichPresence::~RichPresence() {
  {
    std::scoped_lock l(impl_->lock);
    impl_->stop = true;
  }
  impl_->wake.notify_all();
  if(impl_->worker.joinable()) impl_->worker.join();
}

void RichPresence::publish(std::optional<Activity> activity) {
  {
    std::scoped_lock l(impl_->lock);
    if(impl_->desired == activity && impl_->desired_version != 0) return;
    impl_->desired = std::move(activity);
    ++impl_->desired_version;
  }
  impl_->wake.notify_all();
}

bool RichPresence::connected() const { return impl_->is_connected; }

} // namespace openxmb::desktop::discord
