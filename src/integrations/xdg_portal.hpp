#pragma once
// xdg-desktop-portal clients over portal_dbus (libdbus-1 loaded at run time).
#ifdef __linux__
#include "openxmb/integrations/session_window.hpp"
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

namespace openxmb::integrations::portal {
// org.freedesktop.portal.GlobalShortcuts. A worker thread owns the D-Bus
// connection: it creates a session, binds one shortcut and counts Activated
// signals, so the UI thread never blocks on the portal (which may show a
// consent dialog or activate the portal service).
class GlobalShortcut {
public:
  GlobalShortcut() = default;
  ~GlobalShortcut() { stop(); }
  GlobalShortcut(const GlobalShortcut&) = delete;
  GlobalShortcut& operator=(const GlobalShortcut&) = delete;
  // `trigger` uses the XDG shortcuts syntax, e.g. "CTRL+SHIFT+F1".
  Result start(std::string id, std::string description, std::string trigger);
  void stop() noexcept;
  // Activations since the last call.
  [[nodiscard]] unsigned take_activations() { return activations_.exchange(0); }
  // A failure message, once, after the portal rejected the shortcut or vanished.
  [[nodiscard]] std::string take_error();
  [[nodiscard]] bool bound() const { return bound_.load(); }
private:
  void run(std::stop_token stop, std::string id, std::string description, std::string trigger);
  void fail(std::string message);
  std::jthread worker_;
  std::atomic<unsigned> activations_{};
  std::atomic<bool> bound_{};
  std::mutex mutex_;
  std::string error_;
};
} // namespace openxmb::integrations::portal
#endif
