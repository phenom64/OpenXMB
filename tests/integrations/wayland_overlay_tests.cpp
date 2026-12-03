// Drives the public XmbOverlay on a real Wayland compositor. Run through
// run_wayland_overlay_tests.sh, which starts a headless wlroots compositor.
//   wayland_overlay_tests present   the compositor implements wlr-layer-shell
//   wayland_overlay_tests absent    it does not (GNOME-like): prepare must fail cleanly
#include "openxmb/integrations/wayland_session.hpp"
#include "openxmb/integrations/xmb_overlay.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace openxmb::integrations;
static void require(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }

static std::vector<std::uint8_t> frame(unsigned width, unsigned height, std::uint8_t alpha) {
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(width) * height * 4);
  for (std::size_t i = 0; i < bytes.size(); i += 4) {
    // Premultiplied: colour channels never exceed alpha.
    bytes[i] = alpha; bytes[i + 1] = alpha / 2; bytes[i + 2] = 0; bytes[i + 3] = alpha;
  }
  return bytes;
}

int main(int argc, char** argv) try {
  if (!std::getenv("WAYLAND_DISPLAY")) { std::cout << "wayland overlay tests skipped: no WAYLAND_DISPLAY\n"; return 0; }
  const std::string mode = argc > 1 ? argv[1] : "present";
  if (mode == "absent") {
    require(!wayland_overlay_available(), "overlay must be unavailable without layer-shell");
    XmbOverlay overlay;
    const auto prepared = overlay.prepare({0, 0, 640, 360}, {});
    require(!prepared, "prepare must fail without layer-shell");
    require(prepared.message.find("layer-shell") != std::string::npos, "failure must name layer-shell: " + prepared.message);
    std::cout << "absent: " << prepared.message << "\nwayland overlay (no layer-shell) tests passed\n";
    return 0;
  }
  require(wayland_overlay_available(), "layer-shell was not detected");
  std::vector<OverlayInput> inputs;
  XmbOverlay overlay;
  require(bool(overlay.prepare({0, 0, 1280, 720}, [&](const OverlayInput& input) { inputs.push_back(input); })), "prepare failed");
  require(!overlay.visible() && !overlay.focused(), "prepare must not map or focus");
  require(!overlay.show(), "showing without a frame must fail");
  auto big = frame(1280, 720, 128);
  require(!overlay.present(big, 1281, 720, 1281 * 4), "mismatched frame accepted");
  require(bool(overlay.present(big, 1280, 720, 1280 * 4)), "first present failed");
  const auto shown = overlay.show(true);
  require(bool(shown), "show failed: " + shown.message);
  std::cout << "show: " << shown.message << '\n';
  require(overlay.visible(), "overlay not visible after show");
  require(overlay.native_handle() != 0, "no native handle");
  for (int i = 0; i < 8; ++i) require(bool(overlay.present(big, 1280, 720, 1280 * 4)), "present while mapped failed");
  require(overlay.stats().frames == 9, "frame statistics");
  require(!overlay.display_changed(), "display must be stable");
  // Resize keeps the surface and takes frames of the new size.
  require(bool(overlay.resize({0, 0, 640, 360})), "resize failed");
  require(!overlay.present(big, 1280, 720, 1280 * 4), "old size accepted after resize");
  auto small = frame(640, 360, 200);
  for (int i = 0; i < 4; ++i) require(bool(overlay.present(small, 640, 360, 640 * 4)), "present after resize failed");
  require(overlay.visible(), "overlay vanished on resize");
  overlay.hide();
  require(!overlay.visible() && !overlay.focused(), "hide must unmap");
  const auto again = overlay.show(false);
  require(!again || overlay.visible(), "second show");
  require(bool(overlay.present(small, 640, 360, 640 * 4)), "present after re-show failed");
  overlay.hide();

  // Passive host: no focus, no callbacks, activation refused.
  XmbOverlay passive;
  require(bool(passive.prepare({0, 0, 640, 360}, [&](const OverlayInput& input) { inputs.push_back(input); }, OverlayInteraction::passive)), "passive prepare failed");
  require(bool(passive.present(small, 640, 360, 640 * 4)), "passive present failed");
  require(!passive.show(true), "passive host accepted activation");
  const auto passive_shown = passive.show(false);
  require(bool(passive_shown), "passive show failed: " + passive_shown.message);
  require(passive.visible() && !passive.focused(), "passive host must be visible but unfocused");
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  require(inputs.empty() || inputs.back().kind != OverlayInputKind::key_down, "passive host reported input");
  passive.hide();
  require(!passive.visible(), "passive hide");
  std::cout << "wayland overlay tests passed\n";
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
