// xdg-desktop-portal clients (Screenshot, GlobalShortcuts) against an in-process
// portal test double on a private session bus. Run under `dbus-run-session`.
#include "openxmb/integrations/session_hotkey.hpp"
#include "openxmb/integrations/wayland_session.hpp"
#include "portal_dbus.hpp"
#include "wayland_logic.hpp"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unistd.h>

using namespace std::chrono_literals;
using namespace openxmb::integrations;
namespace fs = std::filesystem;

static void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

constexpr const char* portal_name = "org.freedesktop.portal.Desktop";
constexpr const char* shortcuts_interface = "org.freedesktop.portal.GlobalShortcuts";

struct Mock {
  std::atomic<bool> stop{}, ready{}, bound{}, session_closed{}, deny_bind{}, cancel_screenshot{};
  std::atomic<unsigned> fire{};
  std::mutex mutex;
  std::string bound_id, bound_trigger, screenshot_file, session_path;
  bool interactive_flag_seen{}, interactive_value{true};
  std::jthread worker;

  static std::string handle_token(dbus::Reader options, bool* interactive = nullptr, bool* saw_interactive = nullptr) {
    std::string token;
    while (options.valid() && options.type() == 'e') {
      dbus::Reader entry = options.recurse();
      const auto key = entry.string();
      if (entry.next()) {
        const auto value = entry.recurse();
        if (key == "handle_token") token = value.string();
        if (key == "interactive" && interactive) { *interactive = value.boolean(); if (saw_interactive) *saw_interactive = true; }
      }
      if (!options.next()) break;
    }
    return token;
  }
  static void respond(dbus::Connection& bus, const dbus::Message& call, const std::string& token, unsigned code,
                      const std::vector<dbus::Message::Option>& results) {
    const auto request = openxmb::integrations::wayland_logic::portal_request_path(call.sender(), token);
    auto reply = dbus::Message::method_return(call);
    reply.append_object_path(request);
    bus.send(reply);
    auto signal = dbus::Message::signal(request.c_str(), "org.freedesktop.portal.Request", "Response");
    signal.append_uint32(code);
    signal.append_options(results);
    bus.send(signal);
  }
  void start() {
    worker = std::jthread([this] {
      std::string error;
      auto bus = dbus::Connection::session(error);
      if (!bus || !bus->request_name(portal_name, error)) { std::cerr << "mock: " << error << '\n'; return; }
      ready = true;
      while (!stop) {
        bus->pump(20);
        while (auto message = bus->pop()) {
          if (message.is_call("org.freedesktop.portal.Screenshot", "Screenshot")) {
            dbus::Reader body(message);
            body.next();  // parent window
            bool interactive = true, saw = false;
            const auto token = handle_token(body.recurse(), &interactive, &saw);
            { std::lock_guard lock(mutex); interactive_flag_seen = saw; interactive_value = interactive; }
            if (cancel_screenshot) { respond(*bus, message, token, 1, {}); continue; }
            std::string path;
            { std::lock_guard lock(mutex); path = screenshot_file; }
            std::ofstream(path, std::ios::binary) << "\x89PNG-test";
            respond(*bus, message, token, 0, {{"uri", "file://" + path}});
          } else if (message.is_call(shortcuts_interface, "CreateSession")) {
            dbus::Reader body(message);
            std::string session_token;
            for (auto options = body.recurse(); options.valid() && options.type() == 'e'; ) {
              auto entry = options.recurse();
              const auto key = entry.string();
              if (entry.next() && key == "session_handle_token") session_token = entry.recurse().string();
              if (!options.next()) break;
            }
            const auto token = handle_token(body.recurse());
            const auto sender = message.sender().substr(1);
            std::string mangled = sender;
            for (auto& c : mangled) if (c == '.') c = '_';
            const auto handle = "/org/freedesktop/portal/desktop/session/" + mangled + "/" + session_token;
            { std::lock_guard lock(mutex); session_path = handle; }
            respond(*bus, message, token, 0, {{"session_handle", handle}});
          } else if (message.is_call(shortcuts_interface, "BindShortcuts")) {
            dbus::Reader body(message);
            body.next();  // session
            auto shortcuts = body.recurse();  // a(sa{sv})
            auto structure = shortcuts.recurse();
            const auto id = structure.string();
            structure.next();
            std::string trigger;
            for (auto dict = structure.recurse(); dict.valid() && dict.type() == 'e'; ) {
              auto entry = dict.recurse();
              const auto key = entry.string();
              if (entry.next() && key == "preferred_trigger") trigger = entry.recurse().string();
              if (!dict.next()) break;
            }
            dbus::Reader again(message);
            again.next(); again.next(); again.next();
            const auto token = handle_token(again.recurse());
            { std::lock_guard lock(mutex); bound_id = id; bound_trigger = trigger; }
            respond(*bus, message, token, deny_bind ? 2 : 0, {});
            if (!deny_bind) bound = true;
          } else if (message.is_call("org.freedesktop.portal.Session", "Close")) {
            session_closed = true;
          }
        }
        while (fire > 0 && bound) {
          --fire;
          std::string id, session;
          { std::lock_guard lock(mutex); id = bound_id; session = session_path; }
          auto signal = dbus::Message::signal("/org/freedesktop/portal/desktop", shortcuts_interface, "Activated");
          signal.append_object_path(session);
          signal.append_string(id);
          signal.append_uint64(1);
          signal.append_options({});
          bus->send(signal);
        }
      }
    });
    for (int i = 0; i < 200 && !ready; ++i) std::this_thread::sleep_for(10ms);
    require(ready, "portal test double did not start");
  }
  ~Mock() { stop = true; }
};

template <class Predicate>
static bool eventually(Predicate done, std::chrono::milliseconds limit = 5s) {
  const auto deadline = std::chrono::steady_clock::now() + limit;
  while (std::chrono::steady_clock::now() < deadline) {
    if (done()) return true;
    std::this_thread::sleep_for(10ms);
  }
  return done();
}

int main() try {
  if (!std::getenv("DBUS_SESSION_BUS_ADDRESS") || !dbus::available()) {
    std::cout << "portal tests skipped: no private D-Bus session or libdbus-1\n";
    return 0;
  }
  // Wayland session: SessionHotkey must take the portal path.
  setenv("WAYLAND_DISPLAY", "openxmb-test-wayland", 1);
  unsetenv("DISPLAY");
  const auto root = fs::temp_directory_path() / ("openxmb-portal-test-" + std::to_string(getpid()));
  fs::create_directories(root);
  Mock mock;
  mock.screenshot_file = (root / "portal-output.png").string();
  mock.start();

  // --- Screenshot ---------------------------------------------------------
  const auto destination = root / "Screenshots" / "shot.png";
  auto saved = capture_portal_screenshot(destination);
  require(saved.state == CaptureState::saved, ("screenshot not saved: " + saved.message).c_str());
  require(fs::exists(destination) && fs::file_size(destination) > 0, "screenshot file missing");
  require(!fs::exists(mock.screenshot_file), "portal original must be moved, not duplicated");
  { std::lock_guard lock(mock.mutex); require(mock.interactive_flag_seen && !mock.interactive_value, "screenshot must be non-interactive"); }
  auto again = capture_portal_screenshot(destination);
  require(again.state == CaptureState::unavailable, "existing destination must not be overwritten");
  mock.cancel_screenshot = true;
  auto cancelled = capture_portal_screenshot(root / "Screenshots" / "cancelled.png");
  require(cancelled.state == CaptureState::unavailable && !fs::exists(root / "Screenshots" / "cancelled.png"), "user-cancelled portal request");
  mock.cancel_screenshot = false;
  std::stop_source stop;
  stop.request_stop();
  require(capture_portal_screenshot(root / "Screenshots" / "stopped.png", stop.get_token()).state == CaptureState::unavailable, "stop token before start");

  // --- GlobalShortcuts ------------------------------------------------------
  {
    SessionHotkey hotkey;
    auto configured = hotkey.configure(1);
    require(bool(configured), ("hotkey configure failed: " + configured.message).c_str());
    require(eventually([&] { return mock.bound.load(); }), "shortcut was never bound");
    { std::lock_guard lock(mock.mutex); require(mock.bound_trigger == "CTRL+SHIFT+F1" && !mock.bound_id.empty(), "bound trigger or id wrong"); }
    mock.fire = 3;
    unsigned presses{};
    require(eventually([&] { presses += hotkey.take_presses(); return presses >= 3; }), "Activated signals not delivered");
    require(presses == 3, "unexpected activation count");
    require(hotkey.take_error().empty(), "unexpected shortcut error");
    hotkey.stop();
    require(eventually([&] { return mock.session_closed.load(); }), "session was not closed on stop");
  }
  mock.bound = false;
  mock.deny_bind = true;
  {
    SessionHotkey denied;
    require(bool(denied.configure(2)), "configure only starts the portal request");
    std::string error;
    require(eventually([&] { error = denied.take_error(); return !error.empty(); }), "refused binding not reported");
    require(denied.take_presses() == 0, "refused shortcut produced presses");
  }
  fs::remove_all(root);
  std::cout << "portal tests passed\n";
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
