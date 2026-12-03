#pragma once
#include "openxmb/integrations/session_window.hpp"
#include <filesystem>
#include <stop_token>

namespace openxmb::integrations {
// Wayland sessions have no window the shell can find, focus or capture. These
// entry points replace that machinery there; elsewhere they report "unavailable".
//
// True when this process runs under a Wayland compositor that offers the
// wlr-layer-shell protocol (KDE Plasma, Sway/wlroots, Hyprland, niri, COSMIC)
// and OpenXMB was built with Wayland support. GNOME's Mutter lacks layer-shell,
// so this is false there and the shell keeps switching to the XMB window.
// The first call probes the compositor once; the answer is cached.
#ifdef __linux__
[[nodiscard]] bool wayland_overlay_available();
// org.freedesktop.portal.Screenshot (non-interactive): captures the desktop
// as it currently appears, which is the game once the overlay is gone, and
// moves the PNG to `destination` (which must not exist). Blocking; run it on a
// worker thread. Cancellation is honoured while waiting for the portal.
[[nodiscard]] SessionCaptureResult capture_portal_screenshot(const std::filesystem::path& destination, std::stop_token cancellation = {});
#else
[[nodiscard]] inline bool wayland_overlay_available() { return false; }
[[nodiscard]] inline SessionCaptureResult capture_portal_screenshot(const std::filesystem::path&, std::stop_token = {}) {
  return {CaptureState::unavailable, "Portal screenshots exist only on Linux."};
}
#endif
} // namespace openxmb::integrations
