#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace openxmb::desktop::discord {

// Discord Rich Presence over the local client's IPC socket (Windows named
// pipe \\.\pipe\discord-ipc-N, elsewhere a Unix socket discord-ipc-N in the
// runtime/temp directory). Frames are {u32 opcode, u32 length} little-endian
// followed by UTF-8 JSON. Only presence is published; nothing is read from
// the user's Discord account.

enum class Opcode : std::uint32_t { handshake = 0, frame = 1, close = 2, ping = 3, pong = 4 };

struct Frame {
  Opcode opcode{};
  std::string json;
};

[[nodiscard]] std::string encode_frame(Opcode opcode, std::string_view json);
// Removes and returns one complete frame from the front of `buffer`, or
// nullopt when more bytes are needed. Throws on a corrupt header.
[[nodiscard]] std::optional<Frame> take_frame(std::string& buffer);

struct Activity {
  std::string details;      // first line, e.g. the game title
  std::string state;        // second line, e.g. "PlayStation 2"
  std::string large_image, large_text, small_image, small_text;
  std::uint64_t start_unix_seconds{};
  bool operator==(const Activity&) const = default;
};

[[nodiscard]] std::string handshake_payload(std::string_view client_id);
// SET_ACTIVITY; nullopt clears the presence. Strings are clamped to
// Discord's 128-byte limit on UTF-8 boundaries.
[[nodiscard]] std::string set_activity_payload(const std::optional<Activity>& activity, std::int64_t process_id,
                                               std::string_view nonce);

// The platform line shown under the game title, from a session's runner.
[[nodiscard]] std::string platform_label(std::string_view runner, std::string_view provider);

class Transport {
public:
  virtual ~Transport() = default;
  [[nodiscard]] virtual bool connect() = 0;
  [[nodiscard]] virtual bool write(std::string_view bytes) = 0;
  // Appends whatever arrives within `timeout`; false when the peer closed.
  [[nodiscard]] virtual bool read(std::string& into, std::chrono::milliseconds timeout) = 0;
  virtual void close() = 0;
};
[[nodiscard]] std::unique_ptr<Transport> make_local_transport();

// Owns a worker that keeps the requested presence published: it connects
// when Discord is running, re-sends after reconnects and backs off while
// Discord is absent. publish() never blocks on IPC.
class RichPresence {
public:
  using TransportFactory = std::function<std::unique_ptr<Transport>()>;
  struct Timing {
    std::chrono::milliseconds retry_min{std::chrono::seconds(5)}, retry_max{std::chrono::minutes(2)};
    std::chrono::milliseconds poll{std::chrono::milliseconds(250)};
  };
  RichPresence(std::string client_id, TransportFactory factory, Timing timing);
  explicit RichPresence(std::string client_id) : RichPresence(std::move(client_id), make_local_transport, Timing{}) {}
  ~RichPresence();
  RichPresence(const RichPresence&) = delete;
  RichPresence& operator=(const RichPresence&) = delete;
  void publish(std::optional<Activity> activity);
  [[nodiscard]] bool connected() const;

private:
  struct Impl;
  std::shared_ptr<Impl> impl_;
};

} // namespace openxmb::desktop::discord
