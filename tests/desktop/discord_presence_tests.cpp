#include "openxmb/desktop/discord_presence.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace openxmb::desktop::discord;
using namespace std::chrono_literals;

namespace {
void require(bool condition, const char* message) {
  if(!condition) throw std::runtime_error(message);
}

void test_framing() {
  auto bytes = encode_frame(Opcode::frame, R"({"a":1})");
  require(bytes.size() == 8 + 7, "frame = 8-byte header + payload");
  require(bytes[0] == 1 && bytes[4] == 7, "opcode and length are little-endian u32");
  std::string buffer = bytes.substr(0, 10);
  require(!take_frame(buffer).has_value(), "a partial frame waits for more bytes");
  buffer += bytes.substr(10) + encode_frame(Opcode::ping, "{}");
  auto first = take_frame(buffer);
  require(first && first->opcode == Opcode::frame && first->json == R"({"a":1})", "first frame decodes");
  auto second = take_frame(buffer);
  require(second && second->opcode == Opcode::ping && buffer.empty(), "frames decode back to back");
  std::string corrupt = encode_frame(Opcode::frame, "{}");
  corrupt[0] = 9;
  bool threw = false;
  try {
    (void)take_frame(corrupt);
  } catch(const std::runtime_error&) {
    threw = true;
  }
  require(threw, "an unknown opcode is rejected");
}

void test_payloads() {
  const auto hello = nlohmann::json::parse(handshake_payload("123"));
  require(hello["v"] == 1 && hello["client_id"] == "123", "handshake carries version 1 and the client id");

  Activity a;
  a.details = "Burnout 3: Takedown";
  a.state = "PlayStation 2";
  a.start_unix_seconds = 1700000000;
  a.large_image = "openxmb";
  a.small_image = "x";   // too short for Discord: dropped
  const auto set = nlohmann::json::parse(set_activity_payload(a, 42, "7"));
  require(set["cmd"] == "SET_ACTIVITY" && set["nonce"] == "7" && set["args"]["pid"] == 42, "SET_ACTIVITY envelope");
  const auto& act = set["args"]["activity"];
  require(act["details"] == "Burnout 3: Takedown" && act["state"] == "PlayStation 2", "title and platform lines");
  require(act["timestamps"]["start"] == 1700000000, "elapsed time starts at the session start");
  require(act["assets"]["large_image"] == "openxmb" && !act["assets"].contains("small_image"), "one-character fields are omitted");

  const auto cleared = nlohmann::json::parse(set_activity_payload(std::nullopt, 42, "8"));
  require(cleared["args"]["activity"].is_null(), "no activity clears the presence");

  Activity long_title;
  long_title.details = std::string(127, 'a') + "\xC3\xA9";   // 129 bytes, ends in a 2-byte character
  const auto clamped = nlohmann::json::parse(set_activity_payload(long_title, 1, "9"));
  require(clamped["args"]["activity"]["details"].get<std::string>().size() == 127, "clamping never splits UTF-8");

  require(platform_label("pcsx2", "") == "PlayStation 2" && platform_label("rpcs3", "") == "PlayStation 3" &&
              platform_label("duckstation", "") == "PlayStation" && platform_label("native", "") == "PC",
          "platform labels follow the runner");
}

// A scripted Discord: answers the handshake with READY and records frames.
struct FakeDiscord {
  std::mutex lock;
  std::vector<nlohmann::json> received;
  std::atomic<int> connects{0};
  std::atomic<bool> available{true};
  std::atomic<bool> drop{false};
};

class FakeTransport final : public Transport {
  FakeDiscord& d_;
  std::string inbox_;
  bool open_{false};
public:
  explicit FakeTransport(FakeDiscord& d) : d_(d) {}
  bool connect() override {
    if(!d_.available) return false;
    ++d_.connects;
    d_.drop = false;
    open_ = true;
    return true;
  }
  bool write(std::string_view bytes) override {
    if(!open_ || d_.drop) return false;
    std::string buffer(bytes);
    while(auto frame = take_frame(buffer)) {
      auto json = nlohmann::json::parse(frame->json);
      if(frame->opcode == Opcode::handshake) {
        inbox_ += encode_frame(Opcode::frame, R"({"cmd":"DISPATCH","evt":"READY"})");
      } else {
        std::scoped_lock l(d_.lock);
        d_.received.push_back(std::move(json));
      }
    }
    return true;
  }
  bool read(std::string& into, std::chrono::milliseconds timeout) override {
    if(!open_ || d_.drop) return false;
    if(inbox_.empty()) {
      std::this_thread::sleep_for(std::min(timeout, std::chrono::milliseconds(5)));
      return true;
    }
    into += inbox_;
    inbox_.clear();
    return true;
  }
  void close() override { open_ = false; }
};

template<class F> bool eventually(F condition) {
  const auto until = std::chrono::steady_clock::now() + 3s;
  while(std::chrono::steady_clock::now() < until) {
    if(condition()) return true;
    std::this_thread::sleep_for(5ms);
  }
  return condition();
}

void test_rich_presence_worker() {
  FakeDiscord discord;
  discord.available = false;
  RichPresence::Timing timing{20ms, 80ms, 10ms};
  RichPresence presence("123", [&] { return std::make_unique<FakeTransport>(discord); }, timing);
  Activity game;
  game.details = "Gran Turismo 4";
  game.state = "PlayStation 2";
  presence.publish(game);
  std::this_thread::sleep_for(60ms);
  require(!presence.connected(), "nothing connects while Discord is not running");

  discord.available = true;
  require(eventually([&] { return presence.connected(); }), "connects once Discord starts");
  require(eventually([&] {
            std::scoped_lock l(discord.lock);
            return !discord.received.empty() && discord.received.back()["args"]["activity"]["details"] == "Gran Turismo 4";
          }),
          "publishes the requested presence after the handshake");

  // Discord restarts: the presence is re-sent on the new connection.
  {
    std::scoped_lock l(discord.lock);
    discord.received.clear();
  }
  discord.drop = true;
  require(eventually([&] { return discord.connects.load() >= 2; }), "reconnects after Discord drops the pipe");
  require(eventually([&] {
            std::scoped_lock l(discord.lock);
            return !discord.received.empty() && discord.received.back()["args"]["activity"]["details"] == "Gran Turismo 4";
          }),
          "re-sends the presence after reconnecting");

  presence.publish(std::nullopt);
  require(eventually([&] {
            std::scoped_lock l(discord.lock);
            return discord.received.back()["args"]["activity"].is_null();
          }),
          "clearing is published");
  const auto count = [&] {
    std::scoped_lock l(discord.lock);
    return discord.received.size();
  };
  const auto before = count();
  presence.publish(std::nullopt);
  std::this_thread::sleep_for(60ms);
  require(count() == before, "an unchanged presence is not re-sent");
}
} // namespace

int main() {
  try {
    test_framing();
    test_payloads();
    test_rich_presence_worker();
    std::cout << "Discord presence tests passed\n";
    return 0;
  } catch(const std::exception& error) {
    std::cerr << "Discord presence test failure: " << error.what() << '\n';
    return 1;
  }
}
