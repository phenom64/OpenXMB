#ifdef __linux__
#include "xdg_portal.hpp"
#include "openxmb/integrations/wayland_session.hpp"
#include "portal_dbus.hpp"
#include "wayland_logic.hpp"
#include <chrono>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <utility>
#include <vector>
#include <optional>
#include <unistd.h>

namespace openxmb::integrations {
namespace {
using namespace std::chrono_literals;
namespace wl = wayland_logic;
constexpr const char* portal_name = "org.freedesktop.portal.Desktop";
constexpr const char* portal_path = "/org/freedesktop/portal/desktop";
constexpr const char* request_interface = "org.freedesktop.portal.Request";

std::string fresh_token(const char* prefix) {
  static std::atomic<unsigned> serial{};
  return std::string(prefix) + std::to_string(getpid()) + "_" + std::to_string(++serial);
}
std::string response_rule(const std::string& path) {
  return std::string("type='signal',sender='") + portal_name + "',interface='" + request_interface +
         "',member='Response',path='" + path + "'";
}
// Calls a portal method that answers with a Request handle and waits for that
// request's Response signal. The Response match is installed before the call so
// a fast portal cannot be missed. `other` sees every unrelated message.
std::optional<dbus::Response> invoke(dbus::Connection& connection, const dbus::Message& call, std::string expected_path,
                                     std::stop_token stop, std::chrono::milliseconds timeout, std::string& error,
                                     const std::function<void(const dbus::Message&)>& other = {}) {
  if (!connection.add_match(response_rule(expected_path), error)) return std::nullopt;
  const auto reply = connection.call(call, 10000, error);
  if (!reply) return std::nullopt;
  if (const auto handle = dbus::Reader(reply).string(); !handle.empty() && handle != expected_path) {
    // Older portals pick their own request path; follow whatever they returned.
    expected_path = handle;
    if (!connection.add_match(response_rule(expected_path), error)) return std::nullopt;
  }
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  for (;;) {
    while (auto message = connection.pop()) {
      if (message.is_signal(request_interface, "Response") && message.path() == expected_path)
        return dbus::parse_response(message);
      if (other) other(message);
    }
    if (stop.stop_requested()) { error = "Cancelled."; return std::nullopt; }
    if (std::chrono::steady_clock::now() >= deadline) { error = "The desktop portal did not answer in time."; return std::nullopt; }
    if (!connection.pump(50)) { error = "The D-Bus connection closed."; return std::nullopt; }
  }
}
} // namespace

SessionCaptureResult capture_portal_screenshot(const std::filesystem::path& destination, std::stop_token cancellation) {
  const auto unavailable = [&](std::string message) { return SessionCaptureResult{CaptureState::unavailable, std::move(message)}; };
  if (cancellation.stop_requested()) return unavailable("Screenshot capture cancelled.");
  std::error_code ec;
  if (std::filesystem::exists(destination, ec) || ec) return unavailable("The screenshot destination already exists or cannot be inspected.");
  std::string error;
  auto connection = dbus::Connection::session(error);
  if (!connection) return unavailable("Screenshots need the desktop portal: " + error);
  const auto token = fresh_token("openxmb_shot_");
  auto call = dbus::Message::method_call(portal_name, portal_path, "org.freedesktop.portal.Screenshot", "Screenshot");
  if (!call || !call.append_string("") || !call.append_options({{"handle_token", token}, {"interactive", false}, {"modal", false}}))
    return unavailable("The desktop portal request could not be built.");
  const auto response = invoke(*connection, call, wl::portal_request_path(connection->unique_name(), token), cancellation, 30s, error);
  if (!response) return unavailable(cancellation.stop_requested() ? "Screenshot capture cancelled." : "The desktop portal could not take the screenshot: " + error);
  if (!response->ok) return unavailable(response->message);
  const auto* uri = response->find("uri");
  const auto source = uri ? wl::decode_file_uri(*uri) : std::nullopt;
  if (!source) return unavailable("The desktop portal did not return a screenshot file.");
  if (cancellation.stop_requested()) return unavailable("Screenshot capture cancelled.");
  const std::filesystem::path from(*source);
  std::filesystem::create_directories(destination.parent_path(), ec);
  // link() refuses to replace an existing destination, even if another process
  // created it after the check above. A cross-device portal file is copied.
  if (::link(from.c_str(), destination.c_str()) != 0) {
    std::filesystem::copy_file(from, destination, std::filesystem::copy_options::none, ec);
    if (ec) return unavailable("Could not store the portal screenshot: " + ec.message());
  }
  // The portal's own file was created for this request and is now stored.
  std::filesystem::remove(from, ec);
  return {CaptureState::saved, "Desktop screenshot captured through the desktop portal."};
}

namespace portal {
void GlobalShortcut::fail(std::string message) {
  std::lock_guard lock(mutex_);
  if (error_.empty()) error_ = std::move(message);
}
std::string GlobalShortcut::take_error() {
  std::lock_guard lock(mutex_);
  return std::exchange(error_, {});
}
Result GlobalShortcut::start(std::string id, std::string description, std::string trigger) {
  stop();
  if (!dbus::available()) return {false, "Global shortcuts need libdbus-1 and the desktop portal."};
  bound_ = false;
  activations_ = 0;
  { std::lock_guard lock(mutex_); error_.clear(); }
  worker_ = std::jthread([this, id = std::move(id), description = std::move(description), trigger = std::move(trigger)](std::stop_token stop) {
    run(stop, id, description, trigger);
  });
  return {true, "Requested a global shortcut from the desktop portal."};
}
void GlobalShortcut::stop() noexcept {
  if (worker_.joinable()) { worker_.request_stop(); worker_.join(); }
  bound_ = false;
}
void GlobalShortcut::run(std::stop_token stop, std::string id, std::string description, std::string trigger) {
  constexpr const char* shortcuts_interface = "org.freedesktop.portal.GlobalShortcuts";
  std::string error;
  auto connection = dbus::Connection::session(error);
  if (!connection) { fail("Global shortcuts are unavailable: " + error); return; }
  if (!connection->add_match(std::string("type='signal',sender='") + portal_name + "',interface='" + shortcuts_interface + "'", error)) {
    fail("Global shortcuts are unavailable: " + error);
    return;
  }
  const auto request_token = fresh_token("openxmb_gs_");
  const auto session_token = fresh_token("openxmb_session_");
  auto create = dbus::Message::method_call(portal_name, portal_path, shortcuts_interface, "CreateSession");
  if (!create || !create.append_options({{"handle_token", request_token}, {"session_handle_token", session_token}})) {
    fail("The desktop portal request could not be built.");
    return;
  }
  const auto created = invoke(*connection, create, wl::portal_request_path(connection->unique_name(), request_token), stop, 20s, error);
  if (!created) { if (!stop.stop_requested()) fail("The desktop portal has no global shortcut support: " + error); return; }
  const auto* session_handle = created->find("session_handle");
  if (!created->ok || !session_handle) { fail("The desktop portal refused a shortcut session."); return; }
  const std::string session = *session_handle;

  unsigned pending = 0;  // Activated signals seen while binding wait for `bound_`.
  const auto on_signal = [&](const dbus::Message& message) {
    if (!message.is_signal(shortcuts_interface, "Activated")) return;
    dbus::Reader body(message);
    if (!body.valid() || body.string() != session || !body.next() || body.string() != id) return;
    if (bound_) ++activations_;
    else ++pending;
  };
  const auto bind_token = fresh_token("openxmb_bind_");
  auto bind = dbus::Message::method_call(portal_name, portal_path, shortcuts_interface, "BindShortcuts");
  const std::vector<dbus::Message::Shortcut> shortcuts{{id, description, trigger}};
  if (!bind || !bind.append_object_path(session) ||
      !bind.append_shortcuts(shortcuts) || !bind.append_string("") ||
      !bind.append_options({{"handle_token", bind_token}})) {
    fail("The desktop portal request could not be built.");
    return;
  }
  // Binding may wait on the user's consent dialog, so allow a long time.
  const auto bound = invoke(*connection, bind, wl::portal_request_path(connection->unique_name(), bind_token), stop, 10min, error, on_signal);
  if (!bound) { if (!stop.stop_requested()) fail("The global shortcut could not be registered: " + error); return; }
  if (!bound->ok) { fail("The global shortcut was not granted. " + bound->message); return; }
  bound_ = true;
  activations_ += pending;
  while (!stop.stop_requested()) {
    if (!connection->pump(100)) { bound_ = false; fail("The global shortcut service disconnected."); return; }
    while (auto message = connection->pop()) on_signal(message);
  }
  auto close = dbus::Message::method_call(portal_name, session.c_str(), "org.freedesktop.portal.Session", "Close");
  if (close) connection->send(close);
}
} // namespace portal
} // namespace openxmb::integrations
#endif
