#pragma once
#include "openxmb/integrations/desktop.hpp"
#include <memory>
#include <string>

namespace openxmb::integrations {
// UI-thread-owned passive shortcut listener. It reports input only and never
// requests focus. Windows retains its shell RegisterHotKey implementation.
class SessionHotkey {
public:
  SessionHotkey();
  ~SessionHotkey();
  SessionHotkey(const SessionHotkey&)=delete;
  SessionHotkey& operator=(const SessionHotkey&)=delete;
  // Ctrl+Shift+F1..F4; lock modifiers are accepted. Reconfiguration releases
  // the prior shortcut. Conflicts/unsupported session policies fail closed.
  [[nodiscard]] Result configure(unsigned function_key_1_to_4);
  // Single-key Home shortcut (with lock modifiers tolerated).
  [[nodiscard]] Result configure_home();
  void stop() noexcept;
  // Consumes at most 256 native events per call. Held/autorepeat presses do
  // not repeat; genuine rapid press/release pairs retain their separate edges.
  [[nodiscard]] unsigned take_presses();
  // Wayland binds the shortcut asynchronously through xdg-desktop-portal
  // GlobalShortcuts. Returns, once, why that binding failed or was refused.
  [[nodiscard]] std::string take_error();
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
