// In-game XMB overlay for Wayland compositors that implement wlr-layer-shell
// (KDE Plasma, Sway/wlroots, Hyprland, niri, COSMIC). The surface lives on the
// OVERLAY layer covering the whole output; it takes the keyboard exclusively
// only while interactive and is input-transparent when passive. GNOME's Mutter
// has no layer-shell, so creation fails there and the shell keeps its XMB window
// fallback.
#ifdef __linux__
#include "overlay_backend.hpp"
#include "openxmb/integrations/wayland_session.hpp"
#include "wayland_logic.hpp"
#include <chrono>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#ifdef OPENXMB_HAVE_WAYLAND
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#include <wayland-client.h>
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
#include "fractional-scale-v1-client-protocol.h"
#endif
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#ifdef OPENXMB_HAVE_XKBCOMMON
#include <xkbcommon/xkbcommon.h>
#endif
#endif

namespace openxmb::integrations {
namespace detail {
bool wayland_session() {
  const auto* display = std::getenv("WAYLAND_DISPLAY");
  if (display && *display) return true;
  const auto* type = std::getenv("XDG_SESSION_TYPE");
  return type && std::string_view(type) == "wayland";
}
} // namespace detail

#ifndef OPENXMB_HAVE_WAYLAND
bool wayland_overlay_available() { return false; }
namespace detail {
std::unique_ptr<OverlayBackend> make_wayland_overlay(OverlayBounds, OverlayCallback, bool, Result& error) {
  error = {false, "This OpenXMB build has no Wayland overlay support (wayland-client, wayland-scanner and wayland-protocols were not found at build time)."};
  return nullptr;
}
} // namespace detail
#else
namespace detail {
namespace {
namespace wl = wayland_logic;
using Clock = std::chrono::steady_clock;
constexpr unsigned dimension_limit = 16384;
constexpr std::size_t buffer_limit = 256u * 1024u * 1024u;

struct Output {
  wl_output* output{};
  std::uint32_t name{};
  int scale{1};
};
struct Globals {
  wl_registry* registry{};
  wl_compositor* compositor{};
  std::uint32_t compositor_version{};
  wl_shm* shm{};
  zwlr_layer_shell_v1* layer_shell{};
  wp_viewporter* viewporter{};
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
  wp_fractional_scale_manager_v1* fractional{};
#endif
  wl_seat* seat{};
  std::vector<Output> outputs;
};

class WaylandOverlay final : public OverlayBackend {
public:
  WaylandOverlay(OverlayBounds bounds, OverlayCallback callback, bool passive)
      : bounds_(bounds), callback_(std::move(callback)), passive_(passive) {
    buffer_contexts_[0] = {this, 0};
    buffer_contexts_[1] = {this, 1};
  }
  ~WaylandOverlay() override { release(); }
  WaylandOverlay(const WaylandOverlay&) = delete;
  WaylandOverlay& operator=(const WaylandOverlay&) = delete;

  Result init() {
    display_ = wl_display_connect(nullptr);
    if (!display_) return {false, "Could not connect to the Wayland compositor (WAYLAND_DISPLAY=" + env("WAYLAND_DISPLAY") + ")."};
#ifdef OPENXMB_HAVE_XKBCOMMON
    if (!passive_) xkb_context_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
#endif
    globals_.registry = wl_display_get_registry(display_);
    static const wl_registry_listener listener{&WaylandOverlay::registry_global, &WaylandOverlay::registry_remove};
    wl_registry_add_listener(globals_.registry, &listener, this);
    if (!sync(2000)) return {false, "The Wayland compositor did not answer the registry request."};
    if (!globals_.compositor || !globals_.shm) return {false, "The Wayland compositor lacks wl_compositor or wl_shm."};
    if (!globals_.layer_shell)
      return {false, "This compositor does not implement wlr-layer-shell (GNOME's Mutter does not); use the normal XMB window."};
    // Seat capabilities and output scales follow the binds; the keymap follows get_keyboard.
    sync(2000);
    sync(2000);
    if (auto allocated = allocate(bounds_.width, bounds_.height); !allocated) return allocated;
    return {true, {}};
  }

  Result resize(OverlayBounds bounds) override {
    if (!display_) return {false, "The overlay is not prepared on this UI thread."};
    if (auto allocated = allocate(bounds.width, bounds.height); !allocated) return allocated;
    bounds_ = bounds;
    // Content of the previous size stays on screen until the next present.
    ready_ = attached_ = -1;
    display_dirty_ = false;
    return {true, {}};
  }

  Result present(std::span<const std::uint8_t> bgra, unsigned width, unsigned height, std::size_t stride) override {
    if (!display_) return {false, "The overlay is not prepared on this UI thread."};
    pump();
    if (lost_) return {false, "The Wayland connection was lost."};
    if (width != bounds_.width || height != bounds_.height)
      return {false, "The overlay frame is " + std::to_string(width) + "x" + std::to_string(height) + " but the host is prepared for " +
                         std::to_string(bounds_.width) + "x" + std::to_string(bounds_.height) + "."};
    const auto begin = Clock::now();
    int index = free_buffer();
    for (int waits = 0; index < 0 && waits < 25; ++waits) { pump(2); index = free_buffer(); }
    // Both buffers still belong to the compositor: skip this frame rather than tear.
    if (index < 0) return {true, {}};
    const auto row = static_cast<std::size_t>(width) * 4;
    const std::span<std::uint8_t> target{pixels_ + static_cast<std::size_t>(index) * buffer_size_, buffer_size_};
    const auto converted = convert_overlay_bgra(bgra, width, height, stride, target, row);
    if (!converted) return converted;
    const auto ready = Clock::now();
    ready_ = index;
    if (mapped_) commit(index);
    const auto end = Clock::now();
    ++stats_.frames;
    stats_.conversion_ns += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(ready - begin).count());
    stats_.present_ns += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(end - ready).count());
    return {true, {}};
  }

  Result show(bool activate) override {
    if (!display_) return {false, "The overlay is not prepared on this UI thread."};
    if (ready_ < 0) return {false, "The overlay needs a rendered frame before it can be shown."};
    if (activate && passive_) return {false, "A passive notification host cannot take focus."};
    pump();
    if (lost_) return {false, "The Wayland connection was lost."};
    if (mapped_) return {true, {}};
    if (!create_surface(activate)) return {false, "The compositor refused the layer-shell surface."};
    if (!wait_for([&] { return configured_ || layer_closed_ || lost_; }, 750) || !configured_) {
      hide();
      return {false, "The compositor did not configure the layer-shell surface within 750 ms."};
    }
    mapped_ = true;
    commit(ready_);
    sync(500);
    if (activate && seat_has_keyboard()) {
      if (!wait_for([&] { return keyboard_focus_ || lost_; }, 400)) {
        hide();
        return {false, "The compositor did not give the overlay keyboard focus within 400 ms."};
      }
    }
    std::string detail_text = "Wayland layer-shell overlay mapped at " + std::to_string(logical_width_) + "x" + std::to_string(logical_height_);
    detail_text += viewport_ ? " (viewporter" : " (buffer scale " + std::to_string(mapping().buffer_scale);
    if (scale_120_) detail_text += ", fractional scale " + std::to_string(scale_120_ / 120.0);
    return {true, detail_text + ")."};
  }

  void hide() override {
    if (!display_) return;
    destroy_surface();
    // The compositor drops its use of every buffer with the surface.
    for (auto& buffer : buffers_) buffer.busy = false;
    attached_ = -1;
    sync(200);
  }
  [[nodiscard]] bool visible() const override { const_cast<WaylandOverlay*>(this)->pump(); return mapped_; }
  [[nodiscard]] bool focused() const override { const_cast<WaylandOverlay*>(this)->pump(); return mapped_ && keyboard_focus_; }
  [[nodiscard]] bool display_changed() const override { const_cast<WaylandOverlay*>(this)->pump(); return display_dirty_; }
  [[nodiscard]] std::uintptr_t native_handle() const override { return reinterpret_cast<std::uintptr_t>(surface_); }
  [[nodiscard]] OverlayStats stats() const override { return stats_; }

private:
  struct Buffer { wl_buffer* buffer{}; bool busy{}; };
  struct BufferContext { WaylandOverlay* self{}; int index{}; };

  static std::string env(const char* name) { const auto* value = std::getenv(name); return value ? value : ""; }
  void emit(OverlayInput input) noexcept {
    if (callback_ && !passive_) try { callback_(input); } catch (...) {}
  }

  // ------------------------------------------------------------ dispatch --
  void pump(int timeout_ms = 0) {
    if (!display_ || lost_) return;
    while (wl_display_prepare_read(display_) != 0) wl_display_dispatch_pending(display_);
    wl_display_flush(display_);
    pollfd descriptor{wl_display_get_fd(display_), POLLIN, 0};
    if (poll(&descriptor, 1, timeout_ms) > 0 && (descriptor.revents & POLLIN)) wl_display_read_events(display_);
    else wl_display_cancel_read(display_);
    wl_display_dispatch_pending(display_);
    if (wl_display_get_error(display_) != 0 && !lost_) {
      lost_ = true;
      mapped_ = keyboard_focus_ = false;
      emit({OverlayInputKind::close});
    }
  }
  template <class Predicate>
  bool wait_for(Predicate done, int timeout_ms) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
    for (;;) {
      pump();
      if (done()) return true;
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
      if (left <= 0 || lost_) return done();
      pump(static_cast<int>(std::min<long long>(left, 20)));
      if (done()) return true;
    }
  }
  // A wl_display.sync round trip that cannot block forever.
  bool sync(int timeout_ms) {
    bool done = false;
    static const wl_callback_listener listener{[](void* data, wl_callback* callback, std::uint32_t) {
      *static_cast<bool*>(data) = true;
      wl_callback_destroy(callback);
    }};
    wl_callback* callback = wl_display_sync(display_);
    if (!callback) return false;
    wl_callback_add_listener(callback, &listener, &done);
    const bool ok = wait_for([&] { return done; }, timeout_ms);
    if (!ok) { /* the callback is destroyed with the display */ }
    return ok;
  }

  // ------------------------------------------------------------- globals --
  static void registry_global(void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t version) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    auto& g = self.globals_;
    const std::string_view type = interface;
    if (type == wl_compositor_interface.name) {
      g.compositor_version = std::min(version, 4u);
      g.compositor = static_cast<wl_compositor*>(wl_registry_bind(registry, name, &wl_compositor_interface, g.compositor_version));
    } else if (type == wl_shm_interface.name) {
      g.shm = static_cast<wl_shm*>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (type == zwlr_layer_shell_v1_interface.name) {
      g.layer_shell = static_cast<zwlr_layer_shell_v1*>(wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, std::min(version, 4u)));
    } else if (type == wp_viewporter_interface.name) {
      g.viewporter = static_cast<wp_viewporter*>(wl_registry_bind(registry, name, &wp_viewporter_interface, 1));
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
    } else if (type == wp_fractional_scale_manager_v1_interface.name) {
      g.fractional = static_cast<wp_fractional_scale_manager_v1*>(wl_registry_bind(registry, name, &wp_fractional_scale_manager_v1_interface, 1));
#endif
    } else if (type == wl_seat_interface.name && !self.passive_ && !g.seat) {
      g.seat = static_cast<wl_seat*>(wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, 5u)));
      static const wl_seat_listener listener{&WaylandOverlay::seat_capabilities, [](void*, wl_seat*, const char*) {}};
      wl_seat_add_listener(g.seat, &listener, &self);
    } else if (type == wl_output_interface.name) {
      Output output;
      output.name = name;
      output.output = static_cast<wl_output*>(wl_registry_bind(registry, name, &wl_output_interface, std::min(version, 2u)));
      static const wl_output_listener listener = [] {
        wl_output_listener value{};
        value.geometry = [](void*, wl_output*, int, int, int, int, int, const char*, const char*, int) {};
        value.mode = [](void*, wl_output*, std::uint32_t, int, int, int) {};
        value.done = [](void*, wl_output*) {};
        value.scale = &WaylandOverlay::output_scale;
        return value;
      }();
      wl_output_add_listener(output.output, &listener, &self);
      g.outputs.push_back(output);
    }
  }
  static void registry_remove(void* data, wl_registry*, std::uint32_t name) {
    auto& outputs = static_cast<WaylandOverlay*>(data)->globals_.outputs;
    for (auto it = outputs.begin(); it != outputs.end(); ++it)
      if (it->name == name) { wl_output_destroy(it->output); outputs.erase(it); return; }
  }
  static void output_scale(void* data, wl_output* output, int factor) {
    for (auto& entry : static_cast<WaylandOverlay*>(data)->globals_.outputs)
      if (entry.output == output) entry.scale = std::max(factor, 1);
  }

  // ---------------------------------------------------------------- seat --
  [[nodiscard]] bool seat_has_keyboard() const { return keyboard_ != nullptr; }
  static void seat_capabilities(void* data, wl_seat* seat, std::uint32_t capabilities) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    const bool keyboard = capabilities & WL_SEAT_CAPABILITY_KEYBOARD, pointer = capabilities & WL_SEAT_CAPABILITY_POINTER;
    if (keyboard && !self.keyboard_) {
      self.keyboard_ = wl_seat_get_keyboard(seat);
      static const wl_keyboard_listener listener{
          &WaylandOverlay::keyboard_keymap, &WaylandOverlay::keyboard_enter, &WaylandOverlay::keyboard_leave,
          &WaylandOverlay::keyboard_key, &WaylandOverlay::keyboard_modifiers, [](void*, wl_keyboard*, std::int32_t, std::int32_t) {}};
      wl_keyboard_add_listener(self.keyboard_, &listener, &self);
    } else if (!keyboard && self.keyboard_) {
      self.drop_keyboard();
    }
    if (pointer && !self.pointer_) {
      self.pointer_ = wl_seat_get_pointer(seat);
      static wl_pointer_listener listener = [] {
        wl_pointer_listener value{};
        value.enter = &WaylandOverlay::pointer_enter;
        value.leave = &WaylandOverlay::pointer_leave;
        value.motion = &WaylandOverlay::pointer_motion;
        value.button = &WaylandOverlay::pointer_button;
        value.axis = [](void*, wl_pointer*, std::uint32_t, std::uint32_t, wl_fixed_t) {};
        value.frame = [](void*, wl_pointer*) {};
        value.axis_source = [](void*, wl_pointer*, std::uint32_t) {};
        value.axis_stop = [](void*, wl_pointer*, std::uint32_t, std::uint32_t) {};
        value.axis_discrete = [](void*, wl_pointer*, std::uint32_t, std::int32_t) {};
        return value;
      }();
      wl_pointer_add_listener(self.pointer_, &listener, &self);
    } else if (!pointer && self.pointer_) {
      self.drop_pointer();
    }
  }
  void drop_keyboard() {
    if (!keyboard_) return;
    if (wl_keyboard_get_version(keyboard_) >= WL_KEYBOARD_RELEASE_SINCE_VERSION) wl_keyboard_release(keyboard_);
    else wl_keyboard_destroy(keyboard_);
    keyboard_ = nullptr;
    const bool had_focus = std::exchange(keyboard_focus_, false);
    modifiers_.reset();
    if (had_focus) emit({OverlayInputKind::focus_lost});
  }
  void drop_pointer() {
    if (!pointer_) return;
    if (wl_pointer_get_version(pointer_) >= WL_POINTER_RELEASE_SINCE_VERSION) wl_pointer_release(pointer_);
    else wl_pointer_destroy(pointer_);
    pointer_ = nullptr;
  }
  static void keyboard_keymap(void* data, wl_keyboard*, std::uint32_t format, int fd, std::uint32_t size) {
    auto& self = *static_cast<WaylandOverlay*>(data);
#ifdef OPENXMB_HAVE_XKBCOMMON
    if (self.xkb_context_ && format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 && size) {
      void* map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
      if (map != MAP_FAILED) {
        auto* keymap = xkb_keymap_new_from_buffer(self.xkb_context_, static_cast<const char*>(map), size - 1 /* trailing NUL */,
                                                  XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
        munmap(map, size);
        if (keymap) {
          self.drop_keymap();
          self.keymap_ = keymap;
          self.xkb_state_ = xkb_state_new(keymap);
          self.shift_index_ = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_SHIFT);
          self.lock_index_ = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CAPS);
          self.control_index_ = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CTRL);
          self.alt_index_ = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_ALT);
        }
      }
    }
#else
    (void)self; (void)format; (void)size;
#endif
    close(fd);
  }
  static void keyboard_enter(void* data, wl_keyboard*, std::uint32_t, wl_surface* surface, wl_array*) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    if (surface == self.surface_) self.keyboard_focus_ = true;
  }
  static void keyboard_leave(void* data, wl_keyboard*, std::uint32_t, wl_surface* surface) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    if (surface != self.surface_) return;
    const bool had_focus = std::exchange(self.keyboard_focus_, false);
    self.modifiers_.reset();
    if (had_focus && self.mapped_) self.emit({OverlayInputKind::focus_lost});
  }
  static void keyboard_modifiers(void* data, wl_keyboard*, std::uint32_t, std::uint32_t depressed, std::uint32_t latched,
                                 std::uint32_t locked, std::uint32_t group) {
    auto& self = *static_cast<WaylandOverlay*>(data);
#ifdef OPENXMB_HAVE_XKBCOMMON
    if (self.xkb_state_) xkb_state_update_mask(self.xkb_state_, depressed, latched, locked, 0, 0, group);
#else
    (void)self; (void)depressed; (void)latched; (void)locked; (void)group;
#endif
  }
  static void keyboard_key(void* data, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t key, std::uint32_t state) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    if (!self.keyboard_focus_) return;
    const bool down = state == WL_KEYBOARD_KEY_STATE_PRESSED;
    unsigned symbol{}, modifiers{};
#ifdef OPENXMB_HAVE_XKBCOMMON
    if (self.xkb_state_) {
      // The first (unshifted) keysym of the key in the active layout, like the
      // X11 backend's first keymap column; the shell reads shift from `modifiers`.
      const xkb_keycode_t code = key + 8;
      const xkb_layout_index_t layout = xkb_state_key_get_layout(self.xkb_state_, code);
      const xkb_keysym_t* symbols = nullptr;
      if (xkb_keymap_key_get_syms_by_level(self.keymap_, code, layout, 0, &symbols) > 0) symbol = symbols[0];
      const auto mask = xkb_state_serialize_mods(self.xkb_state_, XKB_STATE_MODS_EFFECTIVE);
      const auto has = [&](xkb_mod_index_t index) { return index != XKB_MOD_INVALID && (mask & (1u << index)); };
      modifiers = (has(self.shift_index_) ? wl::x11_shift : 0u) | (has(self.lock_index_) ? wl::x11_lock : 0u) |
                  (has(self.control_index_) ? wl::x11_control : 0u) | (has(self.alt_index_) ? wl::x11_mod1 : 0u);
    } else
#endif
    {
      self.modifiers_.update(key, down);
      symbol = wl::evdev_to_keysym(key);
      modifiers = self.modifiers_.mask();
    }
    self.emit({down ? OverlayInputKind::key_down : OverlayInputKind::key_up, symbol, wl::evdev_to_x11_keycode(key), modifiers,
               self.pointer_x_, self.pointer_y_, false});
  }
  static void pointer_enter(void* data, wl_pointer* pointer, std::uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    if (surface != self.surface_) return;
    self.pointer_inside_ = true;
    // The XMB draws its own cursor into the frame.
    wl_pointer_set_cursor(pointer, serial, nullptr, 0, 0);
    self.track_pointer(x, y);
  }
  static void pointer_leave(void* data, wl_pointer*, std::uint32_t, wl_surface*) { static_cast<WaylandOverlay*>(data)->pointer_inside_ = false; }
  static void pointer_motion(void* data, wl_pointer*, std::uint32_t, wl_fixed_t x, wl_fixed_t y) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    if (!self.pointer_inside_) return;
    self.track_pointer(x, y);
    self.emit({OverlayInputKind::mouse_move, 0, 0, self.current_modifiers(), self.pointer_x_, self.pointer_y_, false});
  }
  static void pointer_button(void* data, wl_pointer*, std::uint32_t, std::uint32_t, std::uint32_t button, std::uint32_t state) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    const auto x11 = wl::evdev_button_to_x11(button);
    if (!self.pointer_inside_ || !x11) return;
    self.emit({state == WL_POINTER_BUTTON_STATE_PRESSED ? OverlayInputKind::mouse_down : OverlayInputKind::mouse_up, x11, 0,
               self.current_modifiers(), self.pointer_x_, self.pointer_y_, false});
  }
  void track_pointer(wl_fixed_t x, wl_fixed_t y) {
    pointer_x_ = wl::to_frame_pixel(wl::from_fixed(x), logical_width_, bounds_.width);
    pointer_y_ = wl::to_frame_pixel(wl::from_fixed(y), logical_height_, bounds_.height);
  }
  [[nodiscard]] unsigned current_modifiers() const {
#ifdef OPENXMB_HAVE_XKBCOMMON
    if (xkb_state_) {
      const auto mask = xkb_state_serialize_mods(xkb_state_, XKB_STATE_MODS_EFFECTIVE);
      const auto has = [&](xkb_mod_index_t index) { return index != XKB_MOD_INVALID && (mask & (1u << index)); };
      return (has(shift_index_) ? wl::x11_shift : 0u) | (has(lock_index_) ? wl::x11_lock : 0u) |
             (has(control_index_) ? wl::x11_control : 0u) | (has(alt_index_) ? wl::x11_mod1 : 0u);
    }
#endif
    return modifiers_.mask();
  }
#ifdef OPENXMB_HAVE_XKBCOMMON
  void drop_keymap() {
    if (xkb_state_) xkb_state_unref(xkb_state_);
    if (keymap_) xkb_keymap_unref(keymap_);
    xkb_state_ = nullptr;
    keymap_ = nullptr;
  }
#endif

  // ------------------------------------------------------------- surface --
  bool create_surface(bool activate) {
    layer_closed_ = false;
    configured_ = false;
    surface_ = wl_compositor_create_surface(globals_.compositor);
    if (!surface_) return false;
    static const wl_surface_listener surface_listener = [] {
      wl_surface_listener value{};
      value.enter = &WaylandOverlay::surface_enter;
      value.leave = [](void*, wl_surface*, wl_output*) {};
      return value;
    }();
    wl_surface_add_listener(surface_, &surface_listener, this);
    if (globals_.viewporter) viewport_ = wp_viewporter_get_viewport(globals_.viewporter, surface_);
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
    if (globals_.fractional) {
      fractional_ = wp_fractional_scale_manager_v1_get_fractional_scale(globals_.fractional, surface_);
      static const wp_fractional_scale_v1_listener listener{&WaylandOverlay::fractional_preferred};
      wp_fractional_scale_v1_add_listener(fractional_, &listener, this);
    }
#endif
    layer_ = zwlr_layer_shell_v1_get_layer_surface(globals_.layer_shell, surface_, nullptr, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "openxmb");
    if (!layer_) { destroy_surface(); return false; }
    static const zwlr_layer_surface_v1_listener layer_listener{&WaylandOverlay::layer_configure, &WaylandOverlay::layer_closed};
    zwlr_layer_surface_v1_add_listener(layer_, &layer_listener, this);
    zwlr_layer_surface_v1_set_anchor(layer_, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    // -1: cover the whole output regardless of panels and their exclusive zones.
    zwlr_layer_surface_v1_set_exclusive_zone(layer_, -1);
    zwlr_layer_surface_v1_set_size(layer_, 0, 0);
    zwlr_layer_surface_v1_set_keyboard_interactivity(layer_, activate && !passive_ ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE
                                                                                   : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    if (passive_) {
      // An empty input region lets every click and touch reach the game.
      wl_region* empty = wl_compositor_create_region(globals_.compositor);
      wl_surface_set_input_region(surface_, empty);
      wl_region_destroy(empty);
    }
    wl_surface_commit(surface_);  // Role-assigning commit without a buffer; the compositor answers with configure.
    wl_display_flush(display_);
    return true;
  }
  void destroy_surface() {
    mapped_ = configured_ = keyboard_focus_ = pointer_inside_ = false;
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
    if (fractional_) wp_fractional_scale_v1_destroy(fractional_);
#endif
    if (viewport_) wp_viewport_destroy(viewport_);
    if (layer_) zwlr_layer_surface_v1_destroy(layer_);
    if (surface_) wl_surface_destroy(surface_);
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
    fractional_ = nullptr;
#endif
    viewport_ = nullptr; layer_ = nullptr; surface_ = nullptr;
  }
  static void layer_configure(void* data, zwlr_layer_surface_v1* layer, std::uint32_t serial, std::uint32_t width, std::uint32_t height) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    zwlr_layer_surface_v1_ack_configure(layer, serial);
    if (self.configured_ && (width != self.logical_width_ || height != self.logical_height_)) self.display_dirty_ = true;
    self.logical_width_ = width;
    self.logical_height_ = height;
    self.configured_ = true;
    // A later configure (output mode or scale change) re-applies the mapping.
    if (self.mapped_ && self.attached_ >= 0) self.commit(self.attached_);
  }
  static void layer_closed(void* data, zwlr_layer_surface_v1*) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    // The output went away or the compositor revoked the surface.
    self.layer_closed_ = true;
    self.mapped_ = self.keyboard_focus_ = false;
    self.emit({OverlayInputKind::close});
  }
  static void surface_enter(void* data, wl_surface*, wl_output* output) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    for (const auto& entry : self.globals_.outputs)
      if (entry.output == output && entry.scale != self.output_scale_) {
        self.output_scale_ = entry.scale;
        if (self.mapped_) self.display_dirty_ = true;
      }
  }
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
  static void fractional_preferred(void* data, wp_fractional_scale_v1*, std::uint32_t scale) {
    auto& self = *static_cast<WaylandOverlay*>(data);
    if (scale == self.scale_120_) return;
    if (self.scale_120_ && self.mapped_) self.display_dirty_ = true;
    self.scale_120_ = scale;
    if (self.mapped_ && self.attached_ >= 0) self.commit(self.attached_);
  }
#endif
  [[nodiscard]] wl::SurfaceMapping mapping() const {
    return wl::map_surface(bounds_.width, bounds_.height, logical_width_, logical_height_, viewport_ != nullptr, scale_120_, output_scale_);
  }
  void commit(int index) {
    if (!surface_ || index < 0) return;
    const auto map = mapping();
    if (map.use_viewport) wp_viewport_set_destination(viewport_, map.dest_width, map.dest_height);
    else wl_surface_set_buffer_scale(surface_, map.buffer_scale);
    wl_surface_attach(surface_, buffers_[index].buffer, 0, 0);
    if (globals_.compositor_version >= 4) wl_surface_damage_buffer(surface_, 0, 0, static_cast<int>(bounds_.width), static_cast<int>(bounds_.height));
    else wl_surface_damage(surface_, 0, 0, std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max());
    buffers_[index].busy = true;
    attached_ = index;
    wl_surface_commit(surface_);
    wl_display_flush(display_);
  }

  // ------------------------------------------------------------- buffers --
  Result allocate(unsigned width, unsigned height) {
    if (!width || !height || width > dimension_limit || height > dimension_limit ||
        static_cast<std::size_t>(width) * height * 4 * 2 > buffer_limit)
      return {false, "The overlay size is invalid or exceeds the supported memory limit."};
    const std::size_t size = static_cast<std::size_t>(width) * height * 4;
    int fd = memfd_create("openxmb-overlay", MFD_CLOEXEC);
    if (fd < 0) return {false, std::string("Could not allocate shared memory for the overlay: ") + std::strerror(errno)};
    if (ftruncate(fd, static_cast<off_t>(size * 2)) != 0) {
      const auto message = std::string("Could not size the overlay shared memory: ") + std::strerror(errno);
      close(fd);
      return {false, message};
    }
    void* map = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
      const auto message = std::string("Could not map the overlay shared memory: ") + std::strerror(errno);
      close(fd);
      return {false, message};
    }
    free_buffers();
    wl_shm_pool* pool = wl_shm_create_pool(globals_.shm, fd, static_cast<int>(size * 2));
    close(fd);
    pixels_ = static_cast<std::uint8_t*>(map);
    mapped_size_ = size * 2;
    buffer_size_ = size;
    static const wl_buffer_listener listener{[](void* data, wl_buffer*) {
      auto* context = static_cast<BufferContext*>(data);
      context->self->buffers_[context->index].busy = false;
    }};
    for (int i = 0; i < 2; ++i) {
      buffers_[i].buffer = wl_shm_pool_create_buffer(pool, static_cast<std::int32_t>(i * size), static_cast<int>(width), static_cast<int>(height),
                                                     static_cast<int>(width * 4), WL_SHM_FORMAT_ARGB8888);
      buffers_[i].busy = false;
      wl_buffer_add_listener(buffers_[i].buffer, &listener, &buffer_contexts_[i]);
    }
    wl_shm_pool_destroy(pool);
    return {true, {}};
  }
  void free_buffers() {
    for (auto& buffer : buffers_) {
      if (buffer.buffer) wl_buffer_destroy(buffer.buffer);
      buffer = {};
    }
    if (pixels_) munmap(pixels_, mapped_size_);
    pixels_ = nullptr;
    mapped_size_ = buffer_size_ = 0;
  }
  // The buffer not currently held by the compositor, preferring the one that is not on screen.
  [[nodiscard]] int free_buffer() const {
    const int other = attached_ == 0 ? 1 : 0;
    if (!buffers_[other].busy) return other;
    if (attached_ >= 0 && !buffers_[attached_].busy) return attached_;
    return -1;
  }

  void release() {
    if (display_) {
      destroy_surface();
      free_buffers();
      drop_keyboard();
      drop_pointer();
#ifdef OPENXMB_HAVE_XKBCOMMON
      drop_keymap();
      if (xkb_context_) xkb_context_unref(xkb_context_);
      xkb_context_ = nullptr;
#endif
      if (globals_.seat) { if (wl_seat_get_version(globals_.seat) >= WL_SEAT_RELEASE_SINCE_VERSION) wl_seat_release(globals_.seat); else wl_seat_destroy(globals_.seat); }
      for (auto& output : globals_.outputs) wl_output_destroy(output.output);
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
      if (globals_.fractional) wp_fractional_scale_manager_v1_destroy(globals_.fractional);
#endif
      if (globals_.viewporter) wp_viewporter_destroy(globals_.viewporter);
      if (globals_.layer_shell) zwlr_layer_shell_v1_destroy(globals_.layer_shell);
      if (globals_.shm) wl_shm_destroy(globals_.shm);
      if (globals_.compositor) wl_compositor_destroy(globals_.compositor);
      if (globals_.registry) wl_registry_destroy(globals_.registry);
      wl_display_flush(display_);
      wl_display_disconnect(display_);
    }
    display_ = nullptr;
    globals_ = {};
    callback_ = {};
  }

  wl_display* display_{};
  Globals globals_;
  OverlayBounds bounds_{};
  OverlayCallback callback_;
  bool passive_{};
  OverlayStats stats_{};
  wl_surface* surface_{};
  zwlr_layer_surface_v1* layer_{};
  wp_viewport* viewport_{};
#ifdef OPENXMB_HAVE_WAYLAND_FRACTIONAL_SCALE
  wp_fractional_scale_v1* fractional_{};
#endif
  wl_keyboard* keyboard_{};
  wl_pointer* pointer_{};
  std::array<Buffer, 2> buffers_{};
  std::array<BufferContext, 2> buffer_contexts_{};
  std::uint8_t* pixels_{};
  std::size_t mapped_size_{}, buffer_size_{};
  int ready_{-1}, attached_{-1};
  unsigned logical_width_{}, logical_height_{}, scale_120_{};
  int output_scale_{1}, pointer_x_{}, pointer_y_{};
  bool configured_{}, mapped_{}, layer_closed_{}, keyboard_focus_{}, pointer_inside_{}, display_dirty_{}, lost_{};
  wl::ModifierTracker modifiers_;
#ifdef OPENXMB_HAVE_XKBCOMMON
  xkb_context* xkb_context_{};
  xkb_keymap* keymap_{};
  xkb_state* xkb_state_{};
  xkb_mod_index_t shift_index_{XKB_MOD_INVALID}, lock_index_{XKB_MOD_INVALID}, control_index_{XKB_MOD_INVALID}, alt_index_{XKB_MOD_INVALID};
#endif
};
} // namespace

std::unique_ptr<OverlayBackend> make_wayland_overlay(OverlayBounds bounds, OverlayCallback callback, bool passive, Result& error) {
  if (!wayland_session()) {
    error = {false, "No Wayland session was found."};
    return nullptr;
  }
  if (!bounds.width || !bounds.height || bounds.width > dimension_limit || bounds.height > dimension_limit) {
    error = {false, "The overlay size is invalid or exceeds the supported memory limit."};
    return nullptr;
  }
  auto overlay = std::make_unique<WaylandOverlay>(bounds, std::move(callback), passive);
  if (auto ready = overlay->init(); !ready) {
    error = ready;
    return nullptr;
  }
  error = {true, {}};
  return overlay;
}
} // namespace detail

bool wayland_overlay_available() {
  static const bool available = [] {
    if (!detail::wayland_session()) return false;
    wl_display* display = wl_display_connect(nullptr);
    if (!display) return false;
    bool found = false;
    wl_registry* registry = wl_display_get_registry(display);
    static const wl_registry_listener listener{
        [](void* data, wl_registry*, std::uint32_t, const char* interface, std::uint32_t) {
          if (std::string_view(interface) == zwlr_layer_shell_v1_interface.name) *static_cast<bool*>(data) = true;
        },
        [](void*, wl_registry*, std::uint32_t) {}};
    wl_registry_add_listener(registry, &listener, &found);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return found;
  }();
  return available;
}
#endif
} // namespace openxmb::integrations
#endif
