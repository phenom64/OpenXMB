#pragma once
// Pure, platform-independent logic shared by the Wayland overlay backend and
// the xdg-desktop-portal clients. Nothing here touches libwayland or D-Bus, so
// the headless unit tests can run on every host.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace openxmb::integrations::wayland_logic {

// ---------------------------------------------------------------- scaling --
// How one rendered frame is presented on a layer surface covering an output.
struct SurfaceMapping {
  // wp_viewport destination (surface-local logical size); meaningful when use_viewport.
  int dest_width{}, dest_height{};
  // wl_surface.set_buffer_scale when no viewport is available.
  int buffer_scale{1};
  bool use_viewport{};
};
// `logical_*` is the size the compositor configured the layer surface to (0 =
// unspecified). `scale_120` is wp_fractional_scale's preferred scale in 1/120
// units (0 = unknown); `output_scale` is the wl_output integer scale.
// With wp_viewporter the buffer is scaled exactly onto the logical surface, so
// fractional and integer scales both come out right. Without it only an
// integer buffer scale can be expressed, rounded up so the frame never
// downsamples more than the compositor would have.
[[nodiscard]] inline SurfaceMapping map_surface(unsigned frame_width, unsigned frame_height, unsigned logical_width,
                                                unsigned logical_height, bool viewporter, unsigned scale_120, int output_scale) {
  SurfaceMapping out;
  const int integer = scale_120 ? static_cast<int>((scale_120 + 119) / 120) : std::max(output_scale, 1);
  out.buffer_scale = std::clamp(integer, 1, 16);
  if (viewporter) {
    out.use_viewport = true;
    out.buffer_scale = 1;
    if (logical_width && logical_height) {
      out.dest_width = static_cast<int>(logical_width);
      out.dest_height = static_cast<int>(logical_height);
    } else {
      // Unconfigured size: derive it from the scale the compositor announced.
      const double factor = scale_120 ? scale_120 / 120.0 : static_cast<double>(std::max(output_scale, 1));
      out.dest_width = std::max(1, static_cast<int>(std::lround(frame_width / factor)));
      out.dest_height = std::max(1, static_cast<int>(std::lround(frame_height / factor)));
    }
  } else {
    out.dest_width = static_cast<int>(frame_width);
    out.dest_height = static_cast<int>(frame_height);
  }
  return out;
}
// Surface-local (logical) pointer coordinate to a frame pixel coordinate.
[[nodiscard]] inline int to_frame_pixel(double logical, unsigned logical_extent, unsigned frame_extent) {
  if (!logical_extent || !frame_extent) return 0;
  const double pixel = logical * static_cast<double>(frame_extent) / static_cast<double>(logical_extent);
  return std::clamp(static_cast<int>(std::floor(pixel)), 0, static_cast<int>(frame_extent) - 1);
}
// wl_fixed_t (24.8) to double.
[[nodiscard]] inline double from_fixed(std::int32_t value) { return value / 256.0; }

// ------------------------------------------------------------------ input --
// The overlay reports keys exactly like the X11 backend: virtual_key is an X11
// keysym (xkbcommon keysyms are X11 keysyms), scan_code the X11 keycode
// (evdev + 8) and modifiers the X11 core state mask.
constexpr unsigned x11_shift = 1, x11_lock = 2, x11_control = 4, x11_mod1 = 8;
constexpr unsigned evdev_to_x11_keycode(unsigned evdev) { return evdev + 8; }
// Linux input-event-codes button to the X11 button number the shell expects.
[[nodiscard]] constexpr unsigned evdev_button_to_x11(unsigned button) {
  switch (button) {
  case 0x110: return 1;  // BTN_LEFT
  case 0x112: return 2;  // BTN_MIDDLE
  case 0x111: return 3;  // BTN_RIGHT
  default: return 0;
  }
}
// Unshifted keysym of a key on a US layout; used when xkbcommon is not built in
// or the compositor sent no keymap. Mirrors the X11 backend's first-column lookup.
[[nodiscard]] constexpr unsigned evdev_to_keysym(unsigned key) {
  // KEY_1..KEY_0, KEY_MINUS, KEY_EQUAL.
  constexpr std::string_view digits = "1234567890-=";
  constexpr std::string_view top = "qwertyuiop[]";   // KEY_Q (16) .. KEY_RIGHTBRACE (27)
  constexpr std::string_view home = "asdfghjkl;'`";  // KEY_A (30) .. KEY_GRAVE (41)
  constexpr std::string_view bottom = "\\zxcvbnm,./"; // KEY_BACKSLASH (43) .. KEY_SLASH (53)
  if (key >= 2 && key < 2 + digits.size()) return static_cast<unsigned char>(digits[key - 2]);
  if (key >= 16 && key < 16 + top.size()) return static_cast<unsigned char>(top[key - 16]);
  if (key >= 30 && key < 30 + home.size()) return static_cast<unsigned char>(home[key - 30]);
  if (key >= 43 && key < 43 + bottom.size()) return static_cast<unsigned char>(bottom[key - 43]);
  if (key >= 59 && key <= 68) return 0xffbeu + (key - 59);  // KEY_F1..KEY_F10
  switch (key) {
  case 1: return 0xff1b;    // KEY_ESC
  case 14: return 0xff08;   // KEY_BACKSPACE
  case 15: return 0xff09;   // KEY_TAB
  case 28: return 0xff0d;   // KEY_ENTER
  case 29: return 0xffe3;   // KEY_LEFTCTRL
  case 42: return 0xffe1;   // KEY_LEFTSHIFT
  case 54: return 0xffe2;   // KEY_RIGHTSHIFT
  case 56: return 0xffe9;   // KEY_LEFTALT
  case 57: return 0x20;     // KEY_SPACE
  case 58: return 0xffe5;   // KEY_CAPSLOCK
  case 87: return 0xffc8;   // KEY_F11
  case 88: return 0xffc9;   // KEY_F12
  case 96: return 0xff8d;   // KEY_KPENTER
  case 97: return 0xffe4;   // KEY_RIGHTCTRL
  case 100: return 0xffea;  // KEY_RIGHTALT
  case 102: return 0xff50;  // KEY_HOME
  case 103: return 0xff52;  // KEY_UP
  case 104: return 0xff55;  // KEY_PAGEUP
  case 105: return 0xff51;  // KEY_LEFT
  case 106: return 0xff53;  // KEY_RIGHT
  case 107: return 0xff57;  // KEY_END
  case 108: return 0xff54;  // KEY_DOWN
  case 109: return 0xff56;  // KEY_PAGEDOWN
  case 110: return 0xff63;  // KEY_INSERT
  case 111: return 0xffff;  // KEY_DELETE
  default: return 0;
  }
}
// Modifier state without xkbcommon: tracks the physical modifier keys.
class ModifierTracker {
public:
  // Returns true when `key` is a modifier (so callers can skip nothing; it is
  // still reported as a key).
  bool update(unsigned key, bool down) {
    unsigned bit{};
    switch (key) {
    case 42: case 54: bit = x11_shift; break;
    case 29: case 97: bit = x11_control; break;
    case 56: case 100: bit = x11_mod1; break;
    case 58:
      if (down) caps_ = !caps_;
      return true;
    default: return false;
    }
    auto& count = counts_[bit == x11_shift ? 0 : bit == x11_control ? 1 : 2];
    count = down ? count + 1 : std::max(0, count - 1);
    return true;
  }
  [[nodiscard]] unsigned mask() const {
    return (counts_[0] > 0 ? x11_shift : 0u) | (counts_[1] > 0 ? x11_control : 0u) | (counts_[2] > 0 ? x11_mod1 : 0u) |
           (caps_ ? x11_lock : 0u);
  }
  void reset() { counts_ = {}; caps_ = false; }
private:
  std::array<int, 3> counts_{};
  bool caps_{};
};

// ----------------------------------------------------------------- portal --
// xdg-desktop-portal Request object path for a unique bus name and handle token
// (https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Request.html).
// Subscribing before the call avoids losing a fast Response signal.
[[nodiscard]] inline std::string portal_request_path(std::string_view unique_name, std::string_view token) {
  if (!unique_name.empty() && unique_name.front() == ':') unique_name.remove_prefix(1);
  std::string sender(unique_name);
  for (auto& c : sender) if (c == '.') c = '_';
  return "/org/freedesktop/portal/desktop/request/" + sender + "/" + std::string(token);
}
// "Ctrl+Shift+F1" to the XDG shortcuts trigger syntax "CTRL+SHIFT+F1".
[[nodiscard]] inline std::string portal_trigger(std::string_view chord) {
  std::string out;
  for (const char c : chord) out += static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
  return out;
}
// file:///path/with%20escapes to a filesystem path; nullopt for anything else.
[[nodiscard]] inline std::optional<std::string> decode_file_uri(std::string_view uri) {
  constexpr std::string_view scheme = "file://";
  if (uri.substr(0, scheme.size()) != scheme) return std::nullopt;
  uri.remove_prefix(scheme.size());
  // Optional authority: empty or "localhost".
  if (uri.substr(0, 9) == "localhost") uri.remove_prefix(9);
  if (uri.empty() || uri.front() != '/') return std::nullopt;
  std::string out;
  out.reserve(uri.size());
  const auto hex = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (std::size_t i = 0; i < uri.size(); ++i) {
    if (uri[i] == '%') {
      if (i + 2 >= uri.size()) return std::nullopt;
      const int high = hex(uri[i + 1]), low = hex(uri[i + 2]);
      if (high < 0 || low < 0) return std::nullopt;
      const char decoded = static_cast<char>(high * 16 + low);
      if (decoded == '\0') return std::nullopt;
      out += decoded;
      i += 2;
    } else if (uri[i] == '?' || uri[i] == '#') {
      break;
    } else {
      out += uri[i];
    }
  }
  return out;
}
// A portal Response code: 0 success, 1 user cancelled, 2 other failure.
[[nodiscard]] inline std::string portal_response_message(unsigned code) {
  switch (code) {
  case 0: return {};
  case 1: return "The desktop portal request was cancelled.";
  default: return "The desktop portal request failed.";
  }
}

} // namespace openxmb::integrations::wayland_logic
