#pragma once
// A deliberately small D-Bus client over a dlopen'd libdbus-1, so OpenXMB has no
// link-time dependency on D-Bus. Only the calls needed by the xdg-desktop-portal
// clients (Screenshot, GlobalShortcuts) and their test double are wrapped.
// libdbus-1's ABI is stable; DBusMessageIter/DBusError are treated as opaque,
// suitably aligned storage larger than their real size.
#ifdef __linux__
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace openxmb::integrations::dbus {

enum class MessageType { invalid = 0, method_call = 1, method_return = 2, error = 3, signal = 4 };

class Message {
public:
  Message() = default;
  explicit Message(void* raw) : raw_(raw) {}
  Message(Message&& other) noexcept : raw_(other.raw_) { other.raw_ = nullptr; }
  Message& operator=(Message&& other) noexcept;
  Message(const Message&) = delete;
  Message& operator=(const Message&) = delete;
  ~Message();
  [[nodiscard]] static Message method_call(const char* destination, const char* path, const char* interface_name, const char* member);
  [[nodiscard]] static Message method_return(const Message& call);
  [[nodiscard]] static Message signal(const char* path, const char* interface_name, const char* member);
  [[nodiscard]] explicit operator bool() const { return raw_ != nullptr; }
  [[nodiscard]] void* raw() const { return raw_; }
  [[nodiscard]] MessageType type() const;
  [[nodiscard]] std::string path() const;
  [[nodiscard]] std::string interface_name() const;
  [[nodiscard]] std::string member() const;
  [[nodiscard]] std::string sender() const;
  [[nodiscard]] std::string error_name() const;
  [[nodiscard]] bool is_signal(std::string_view interface_name, std::string_view member) const;
  [[nodiscard]] bool is_call(std::string_view interface_name, std::string_view member) const;
  // Argument builders; each returns false (and the message is unusable) on failure.
  bool append_string(std::string_view value);
  bool append_object_path(std::string_view value);
  bool append_uint32(std::uint32_t value);
  bool append_uint64(std::uint64_t value);
  // a{sv} with string/bool/uint32 values.
  using Option = std::pair<std::string, std::variant<std::string, bool, std::uint32_t>>;
  bool append_options(const std::vector<Option>& options);
  // a(sa{sv}): the GlobalShortcuts BindShortcuts argument.
  struct Shortcut { std::string id, description, preferred_trigger; };
  bool append_shortcuts(const std::vector<Shortcut>& shortcuts);
private:
  void* raw_{};
};

// Read cursor over a message body. Copyable (it is a plain iterator).
class Reader {
public:
  explicit Reader(const Message& message);
  [[nodiscard]] bool valid() const { return valid_; }
  // D-Bus type code of the current argument ('s', 'o', 'u', 'v', 'a', 'e', ...), 0 at the end.
  [[nodiscard]] int type() const;
  bool next();
  [[nodiscard]] Reader recurse() const;
  [[nodiscard]] std::string string() const;  // 's' / 'o' / 'g'
  [[nodiscard]] std::uint32_t uint32() const;
  [[nodiscard]] bool boolean() const;
private:
  Reader() = default;
  alignas(8) unsigned char storage_[128]{};
  bool valid_{};
};

struct Response {
  bool ok{};
  std::uint32_t code{};
  std::string message;
  // Results of type string / object path / uint32, as text (e.g. "uri", "session_handle").
  std::vector<std::pair<std::string, std::string>> results;
  [[nodiscard]] const std::string* find(std::string_view key) const;
};
// Parses org.freedesktop.portal.Request.Response(u, a{sv}).
[[nodiscard]] Response parse_response(const Message& signal);

class Connection {
public:
  ~Connection();
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;
  // Private connection to the session bus. Null with `error` set when libdbus-1
  // or the bus is unavailable.
  [[nodiscard]] static std::unique_ptr<Connection> session(std::string& error);
  [[nodiscard]] std::string unique_name() const;
  bool add_match(const std::string& rule, std::string& error);
  bool request_name(const char* name, std::string& error);
  // Blocks up to timeout_ms; an error reply is returned as an empty Message with `error` set.
  [[nodiscard]] Message call(const Message& message, int timeout_ms, std::string& error);
  bool send(const Message& message);
  // Reads/writes for at most timeout_ms; false once the connection dropped.
  bool pump(int timeout_ms);
  [[nodiscard]] Message pop();
private:
  Connection() = default;
  void* raw_{};
};
// True when libdbus-1 could be loaded.
[[nodiscard]] bool available();
} // namespace openxmb::integrations::dbus
#endif
