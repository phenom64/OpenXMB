// Injects keyboard and pointer events with the wlroots virtual-input protocols
// and checks what the overlay reports (X11-style keysyms, modifiers, frame
// coordinates). Run through run_wayland_overlay_tests.sh against sway.
#include "openxmb/integrations/xmb_overlay.hpp"
#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

using namespace openxmb::integrations;
static void require(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }

struct Injector {
  wl_display* display{};
  wl_seat* seat{};
  zwp_virtual_keyboard_manager_v1* keyboard_manager{};
  zwlr_virtual_pointer_manager_v1* pointer_manager{};
  zwp_virtual_keyboard_v1* keyboard{};
  zwlr_virtual_pointer_v1* pointer{};
  static std::uint32_t now() {
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  }
  void init() {
    display = wl_display_connect(nullptr);
    require(display, "injector could not connect");
    auto* registry = wl_display_get_registry(display);
    static const wl_registry_listener listener{
        [](void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t) {
          auto& self = *static_cast<Injector*>(data);
          const std::string type = interface;
          if (type == "wl_seat" && !self.seat) self.seat = static_cast<wl_seat*>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
          else if (type == zwp_virtual_keyboard_manager_v1_interface.name)
            self.keyboard_manager = static_cast<zwp_virtual_keyboard_manager_v1*>(wl_registry_bind(registry, name, &zwp_virtual_keyboard_manager_v1_interface, 1));
          else if (type == zwlr_virtual_pointer_manager_v1_interface.name)
            self.pointer_manager = static_cast<zwlr_virtual_pointer_manager_v1*>(wl_registry_bind(registry, name, &zwlr_virtual_pointer_manager_v1_interface, 1));
        },
        [](void*, wl_registry*, std::uint32_t) {}};
    wl_registry_add_listener(registry, &listener, this);
    wl_display_roundtrip(display);
    require(seat && keyboard_manager && pointer_manager, "compositor lacks virtual input protocols");
    keyboard = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(keyboard_manager, seat);
    pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(pointer_manager, seat);
    xkb_context* context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    xkb_rule_names names{};
    names.layout = "us";
    xkb_keymap* keymap = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    require(keymap, "no us keymap");
    char* text = xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
    const std::size_t size = std::strlen(text) + 1;
    const int fd = memfd_create("injector-keymap", MFD_CLOEXEC);
    require(fd >= 0 && ftruncate(fd, static_cast<off_t>(size)) == 0, "keymap memfd");
    void* map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    std::memcpy(map, text, size);
    munmap(map, size);
    zwp_virtual_keyboard_v1_keymap(keyboard, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, static_cast<std::uint32_t>(size));
    close(fd);
    free(text);
    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
    wl_display_roundtrip(display);
  }
  void key(std::uint32_t code, bool down) { zwp_virtual_keyboard_v1_key(keyboard, now(), code, down ? 1 : 0); wl_display_roundtrip(display); }
  void modifiers(std::uint32_t mask) { zwp_virtual_keyboard_v1_modifiers(keyboard, mask, 0, 0, 0); wl_display_roundtrip(display); }
  void move(unsigned x, unsigned y) {
    zwlr_virtual_pointer_v1_motion_absolute(pointer, now(), x, y, 1280, 720);
    zwlr_virtual_pointer_v1_frame(pointer);
    wl_display_roundtrip(display);
  }
  void button(std::uint32_t code, bool down) {
    zwlr_virtual_pointer_v1_button(pointer, now(), code, down ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(pointer);
    wl_display_roundtrip(display);
  }
};

int main() try {
  Injector injector;
  injector.init();
  std::vector<OverlayInput> inputs;
  XmbOverlay overlay;
  require(bool(overlay.prepare({0, 0, 1280, 720}, [&](const OverlayInput& input) { inputs.push_back(input); })), "prepare failed");
  std::vector<std::uint8_t> frame(1280 * 720 * 4, 0);
  require(bool(overlay.present(frame, 1280, 720, 1280 * 4)), "present failed");
  const auto shown = overlay.show(true);
  require(bool(shown), "show failed: " + shown.message);
  require(overlay.focused(), "overlay did not receive keyboard focus");
  const auto settle = [&](auto done) {
    for (int i = 0; i < 100 && !done(); ++i) { (void)overlay.focused(); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    return done();
  };
  const auto count = [&](OverlayInputKind kind) { std::size_t n = 0; for (const auto& i : inputs) n += i.kind == kind; return n; };

  injector.key(16, true);  injector.key(16, false);  // q
  require(settle([&] { return count(OverlayInputKind::key_up) >= 1; }), "no key events reached the overlay");
  require(inputs[0].kind == OverlayInputKind::key_down && inputs[0].virtual_key == 'q' && inputs[0].scan_code == 24 && inputs[0].modifiers == 0,
          "plain key translation wrong");
  inputs.clear();
  injector.modifiers(1 | 4);  // Shift + Control in the us keymap
  injector.key(59, true);  injector.key(59, false);  // F1
  require(settle([&] { return count(OverlayInputKind::key_up) >= 1; }), "F1 not delivered");
  require(inputs[0].virtual_key == 0xffbe && (inputs[0].modifiers & 5) == 5, "Ctrl+Shift+F1 translation wrong");
  injector.modifiers(0);
  inputs.clear();
  injector.key(106, true);  injector.key(106, false);  // Right
  require(settle([&] { return count(OverlayInputKind::key_up) >= 1; }), "arrow not delivered");
  require(inputs[0].virtual_key == 0xff53 && inputs[0].modifiers == 0, "arrow translation wrong");
  inputs.clear();

  injector.move(100, 100);
  injector.move(640, 360);
  require(settle([&] { return count(OverlayInputKind::mouse_move) >= 1; }), "pointer motion not delivered");
  require(inputs.back().x == 640 && inputs.back().y == 360, "pointer position wrong: " + std::to_string(inputs.back().x) + "," + std::to_string(inputs.back().y));
  injector.button(0x110, true);  injector.button(0x110, false);
  require(settle([&] { return count(OverlayInputKind::mouse_up) >= 1; }), "button not delivered");
  bool down = false;
  for (const auto& i : inputs) down |= i.kind == OverlayInputKind::mouse_down && i.virtual_key == 1;
  require(down, "left button not translated to X11 button 1");

  // A smaller frame on the same output: coordinates scale to frame pixels.
  require(bool(overlay.resize({0, 0, 640, 360})), "resize failed");
  std::vector<std::uint8_t> small(640 * 360 * 4, 0);
  require(bool(overlay.present(small, 640, 360, 640 * 4)), "present after resize failed");
  inputs.clear();
  injector.move(900, 500);
  injector.move(960, 540);
  require(settle([&] { return count(OverlayInputKind::mouse_move) >= 1; }), "pointer motion after resize not delivered");
  require(inputs.back().x == 480 && inputs.back().y == 270, "scaled pointer position wrong: " + std::to_string(inputs.back().x) + "," + std::to_string(inputs.back().y));
  std::cout << "wayland input tests passed\n";
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
