#include "wayland_logic.hpp"
#include <iostream>
#include <stdexcept>

using namespace openxmb::integrations::wayland_logic;
static void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

int main() try {
  // Viewporter: the buffer is stretched onto the configured logical size.
  auto m = map_surface(3840, 2160, 1920, 1080, true, 240, 2);
  require(m.use_viewport && m.dest_width == 1920 && m.dest_height == 1080 && m.buffer_scale == 1, "viewport destination");
  m = map_surface(2880, 1620, 1920, 1080, true, 180, 1);  // 150% fractional
  require(m.use_viewport && m.dest_width == 1920 && m.dest_height == 1080, "fractional destination");
  m = map_surface(2880, 1620, 0, 0, true, 180, 1);          // unconfigured: derived from the scale
  require(m.dest_width == 1920 && m.dest_height == 1080, "derived destination");
  // No viewporter: integer scale only, fractional rounds up.
  m = map_surface(2880, 1620, 1920, 1080, false, 180, 1);
  require(!m.use_viewport && m.buffer_scale == 2, "fractional rounds up without viewporter");
  m = map_surface(1920, 1080, 1920, 1080, false, 0, 1);
  require(m.buffer_scale == 1, "unscaled output");
  m = map_surface(3840, 2160, 1920, 1080, false, 0, 2);
  require(m.buffer_scale == 2, "integer output scale");
  m = map_surface(1920, 1080, 1920, 1080, false, 0, 0);
  require(m.buffer_scale == 1, "invalid output scale clamps");

  require(to_frame_pixel(0, 1920, 3840) == 0, "pointer origin");
  require(to_frame_pixel(960, 1920, 3840) == 1920, "pointer scales to frame pixels");
  require(to_frame_pixel(1919.9, 1920, 3840) == 3839, "pointer clamps to the last pixel");
  require(to_frame_pixel(-5, 1920, 3840) == 0, "negative pointer clamps");
  require(to_frame_pixel(10, 0, 3840) == 0, "unconfigured surface is safe");
  require(from_fixed(256 * 5 + 128) == 5.5, "wl_fixed conversion");

  require(evdev_button_to_x11(0x110) == 1 && evdev_button_to_x11(0x111) == 3 && evdev_button_to_x11(0x112) == 2, "buttons");
  require(evdev_button_to_x11(0x113) == 0, "unknown button ignored");
  require(evdev_to_x11_keycode(1) == 9, "evdev to X11 keycode");

  require(evdev_to_keysym(16) == 'q' && evdev_to_keysym(25) == 'p' && evdev_to_keysym(27) == ']', "top row");
  require(evdev_to_keysym(30) == 'a' && evdev_to_keysym(38) == 'l' && evdev_to_keysym(41) == '`', "home row");
  require(evdev_to_keysym(44) == 'z' && evdev_to_keysym(50) == 'm' && evdev_to_keysym(53) == '/', "bottom row");
  require(evdev_to_keysym(2) == '1' && evdev_to_keysym(11) == '0' && evdev_to_keysym(13) == '=', "digit row");
  require(evdev_to_keysym(59) == 0xffbe && evdev_to_keysym(68) == 0xffc7 && evdev_to_keysym(88) == 0xffc9, "function keys");
  require(evdev_to_keysym(28) == 0xff0d && evdev_to_keysym(96) == 0xff8d && evdev_to_keysym(1) == 0xff1b, "enter/escape");
  require(evdev_to_keysym(103) == 0xff52 && evdev_to_keysym(108) == 0xff54 && evdev_to_keysym(105) == 0xff51 && evdev_to_keysym(106) == 0xff53, "arrows");
  require(evdev_to_keysym(57) == ' ', "space");
  require(evdev_to_keysym(0) == 0 && evdev_to_keysym(500) == 0, "unmapped keys");

  ModifierTracker mods;
  require(mods.mask() == 0, "clean modifiers");
  mods.update(29, true);
  mods.update(42, true);
  require(mods.mask() == (x11_control | x11_shift), "ctrl+shift");
  mods.update(54, true);
  mods.update(42, false);
  require(mods.mask() == (x11_control | x11_shift), "two shift keys: one still held");
  mods.update(54, false);
  mods.update(29, false);
  require(mods.mask() == 0, "released");
  mods.update(58, true);
  mods.update(58, false);
  require(mods.mask() == x11_lock, "caps lock toggles");
  mods.update(58, true);
  require(mods.mask() == 0, "caps lock toggles off");
  mods.update(56, true);
  require(mods.mask() == x11_mod1, "alt");
  mods.reset();
  require(mods.mask() == 0, "reset");

  require(portal_request_path(":1.42", "oxtoken") == "/org/freedesktop/portal/desktop/request/1_42/oxtoken", "request path");
  require(portal_request_path(":1.7.3", "t") == "/org/freedesktop/portal/desktop/request/1_7_3/t", "request path dots");
  require(portal_trigger("Ctrl+Shift+F1") == "CTRL+SHIFT+F1", "portal trigger");

  require(decode_file_uri("file:///home/u/Pictures/shot.png").value() == "/home/u/Pictures/shot.png", "plain uri");
  require(decode_file_uri("file:///home/u/My%20Pictures/a%2Bb.png").value() == "/home/u/My Pictures/a+b.png", "escapes");
  require(decode_file_uri("file://localhost/tmp/x.png").value() == "/tmp/x.png", "localhost authority");
  require(!decode_file_uri("https://example.com/x.png"), "non-file scheme");
  require(!decode_file_uri("file://remote/x.png"), "remote authority");
  require(!decode_file_uri("file:///bad%2"), "truncated escape");
  require(!decode_file_uri("file:///bad%zz"), "invalid escape");
  require(!decode_file_uri("file:///nul%00l"), "embedded NUL");
  require(decode_file_uri("file:///a%41").value() == "/aA", "escape at end");
  require(portal_response_message(0).empty() && !portal_response_message(1).empty() && !portal_response_message(2).empty(), "responses");
  std::cout << "wayland logic tests passed\n";
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
