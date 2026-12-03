#pragma once
// Platform overlay hosts behind XmbOverlay that are implemented outside
// xmb_overlay.cpp: the macOS NSPanel host and the Wayland layer-shell host.
// Every method belongs to the creating UI thread. present() receives the
// renderer's sRGB-encoded linear-premultiplied BGRA (see convert_overlay_bgra).
#include "openxmb/integrations/xmb_overlay.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace openxmb::integrations::detail {
class OverlayBackend {
public:
  virtual ~OverlayBackend() = default;
  [[nodiscard]] virtual Result resize(OverlayBounds bounds) = 0;
  [[nodiscard]] virtual Result present(std::span<const std::uint8_t> bgra, unsigned width, unsigned height, std::size_t stride) = 0;
  [[nodiscard]] virtual Result show(bool activate) = 0;
  virtual void hide() = 0;
  [[nodiscard]] virtual bool visible() const = 0;
  [[nodiscard]] virtual bool focused() const = 0;
  [[nodiscard]] virtual bool display_changed() const = 0;
  [[nodiscard]] virtual std::uintptr_t native_handle() const = 0;
  [[nodiscard]] virtual OverlayStats stats() const = 0;
};
#ifdef __APPLE__
// Borderless non-activating NSPanel above full-screen Spaces. Bounds are
// global top-left points, as reported by CGWindowList and SDL display bounds.
[[nodiscard]] std::unique_ptr<OverlayBackend> make_macos_overlay(OverlayBounds bounds, OverlayCallback callback, bool passive, Result& error);
#endif
#ifdef __linux__
// wlr-layer-shell surface on the compositor's overlay layer (KDE Plasma,
// wlroots compositors, Hyprland, niri, COSMIC). Returns null with a message
// when no Wayland session or no layer-shell global is available. Bounds give
// the frame size; the compositor chooses the output (normally the focused one).
[[nodiscard]] bool wayland_session();
[[nodiscard]] std::unique_ptr<OverlayBackend> make_wayland_overlay(OverlayBounds bounds, OverlayCallback callback, bool passive, Result& error);
#endif
} // namespace openxmb::integrations::detail
