#pragma once
#ifdef __APPLE__
// C++-visible helpers implemented in the Objective-C++ macOS adapters.
#include "openxmb/integrations/desktop.hpp"
#include "openxmb/integrations/session_window.hpp"
#include <cstdint>
#include <memory>
#include <optional>

namespace openxmb::integrations::macos_detail {
// Process start time in microseconds since the epoch, from proc_pidinfo. An
// identity token for live processes owned by this user; never a wall clock.
[[nodiscard]] std::optional<std::uint64_t> process_creation(std::int64_t pid);

// Sends the standard quit Apple Event to the application owning a validated
// session window. Cooperative: the application may prompt or decline.
[[nodiscard]] Result request_application_quit(const SessionWindowTarget& target);

// Carbon RegisterEventHotKey: delivered by the application event loop SDL
// already pumps; needs no Accessibility permission and never takes focus.
class Hotkey {
public:
  virtual ~Hotkey() = default;
  [[nodiscard]] virtual unsigned take_presses() = 0;
};
[[nodiscard]] std::unique_ptr<Hotkey> make_hotkey(unsigned function_key_1_to_4, Result& error);
[[nodiscard]] std::unique_ptr<Hotkey> make_home_hotkey(Result& error);
} // namespace openxmb::integrations::macos_detail
#endif
