module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <string_view>
#include <string>
#include <ctime>

#include "openxmb/xmb/status_bar.hpp"
#include "../../localization/shell_locale.hpp"

export module openxmb.xmb.status_bar_renderer;

import auroreengine;
import glm;
import openxmb.config;

export namespace openxmb::xmb {

class StatusBarRenderer {
public:
  void render(auroreengine::gui_renderer &renderer, const StatusBarTime &time,
              float opacity = 1.0F, std::string_view label = {},
              bool transparent_frame = false,
              const StatusBarCompanion &companion = {}) const;

  // Convenience path for production. Deterministic tests and captures should
  // resolve their fixed civil time once and use the overload above.
  [[nodiscard]] bool
  render_local(auroreengine::gui_renderer &renderer,
               std::chrono::system_clock::time_point time,
               float opacity = 1.0F) const;
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

struct ContainedLayout {
  float scale{};
  float offset_x{};
  float offset_y{};
  float framebuffer_width{};
  float framebuffer_height{};
  // Logical width from the canvas's right edge to the screen's: the frame is
  // open on the right and runs off the screen, so on screens wider than
  // 16:9 it reaches past the centred canvas to the real edge.
  float right_bleed{};

  [[nodiscard]] float x(float logical_x) const noexcept {
    return (offset_x + logical_x * scale) / framebuffer_width;
  }
  [[nodiscard]] float y(float logical_y) const noexcept {
    return (offset_y + logical_y * scale) / framebuffer_height;
  }
  [[nodiscard]] float width(float logical_width) const noexcept {
    return logical_width * scale / framebuffer_width;
  }
  [[nodiscard]] float height(float logical_height) const noexcept {
    return logical_height * scale / framebuffer_height;
  }
};

[[nodiscard]] ContainedLayout
make_layout(const auroreengine::gui_renderer &renderer) noexcept {
  const auto width = static_cast<float>(renderer.frame_size.width);
  const auto height = static_cast<float>(renderer.frame_size.height);
  const auto scale =
      std::min(width / StatusBarMetrics::logical_width,
               height / StatusBarMetrics::logical_height);
  return {
      .scale = scale,
      .offset_x =
          (width - StatusBarMetrics::logical_width * scale) * 0.5F,
      .offset_y =
          (height - StatusBarMetrics::logical_height * scale) * 0.5F,
      .framebuffer_width = width,
      .framebuffer_height = height,
      .right_bleed = std::max(0.0F, (width - (width - StatusBarMetrics::logical_width * scale) * 0.5F) / scale -
                                        StatusBarMetrics::logical_width),
  };
}

void draw_logical_rect(auroreengine::gui_renderer &renderer,
                       const ContainedLayout &layout, float x, float y,
                       float width, float height, glm::vec4 color,
                       auroreengine::simple_params parameters = {}) {
  renderer.draw_rect({layout.x(x), layout.y(y)},
                     {layout.width(width), layout.height(height)}, color,
                     parameters);
}

void draw_unified_glass_box(auroreengine::gui_renderer &renderer,
                            const ContainedLayout &layout, float x, float y,
                            float width, float height, float opacity,
                            bool open_right) {
  if (opacity <= 0.001F) return;
  const float draw_w = open_right ? (width + 28.0F) : width;
  const float radius_px =
      std::max(1.0F, 4.0F * (height / 58.0F) * layout.scale);
  const float px_w = draw_w * layout.scale;
  const float px_h = height * layout.scale;

  // Translucent dark glass backing (keeps white clock & icons crisp over games
  // and wallpapers without drawing an opaque black slab on transparent overlays).
  {
    auroreengine::simple_params fill{};
    fill.size_px = {px_w, px_h};
    fill.radius_px = radius_px;
    fill.edge_falloff_px = 0.0F;
    fill.edge_fill = 1.0F;
    draw_logical_rect(renderer, layout, x, y, draw_w, height,
                      {0.0F, 0.0F, 0.0F, 0.28F * opacity}, fill);
  }
  // Soft inward glass glow matching image_renderer.glass.frag frame().
  {
    auroreengine::simple_params glow{};
    glow.size_px = {px_w, px_h};
    glow.radius_px = radius_px;
    glow.edge_falloff_px = std::max(1.0F, 2.2F * (height / 58.0F) * layout.scale);
    glow.edge_fill = 0.0F;
    draw_logical_rect(renderer, layout, x, y, draw_w, height,
                      {1.0F, 1.0F, 1.0F, 0.16F * opacity}, glow);
  }
  // Crisp 1 px rounded rim with continuous top-left and bottom-left corners.
  {
    auroreengine::simple_params rim{};
    rim.size_px = {px_w, px_h};
    rim.radius_px = radius_px;
    rim.edge_falloff_px = std::max(0.65F, 0.85F * layout.scale);
    rim.edge_fill = 0.0F;
    draw_logical_rect(renderer, layout, x, y, draw_w, height,
                      {1.0F, 1.0F, 1.0F, 0.34F * opacity}, rim);
  }
}

void draw_battery_icon(auroreengine::gui_renderer &renderer,
                       const ContainedLayout &layout, float x, float y,
                       int percent, bool charging, float opacity) {
  // Authentic PSP/PS3-style 3-segment battery silhouette (28 x 16 logical px + 3 px nub).
  constexpr float bw = 28.0F;
  constexpr float bh = 16.0F;
  const glm::vec4 body_col =
      (percent >= 0 && percent <= 15 && !charging)
          ? glm::vec4{0.96F, 0.28F, 0.22F, 0.95F * opacity}
          : glm::vec4{1.0F, 1.0F, 1.0F, 0.94F * opacity};
  const glm::vec4 shadow_col{0.0F, 0.0F, 0.0F, 0.45F * opacity};

  // Drop shadow
  draw_logical_rect(renderer, layout, x, y + 1.5F, bw, bh, shadow_col);
  // Outer casing border (2 px stroke)
  draw_logical_rect(renderer, layout, x, y, bw, 2.0F, body_col);
  draw_logical_rect(renderer, layout, x, y + bh - 2.0F, bw, 2.0F, body_col);
  draw_logical_rect(renderer, layout, x, y, 2.0F, bh, body_col);
  draw_logical_rect(renderer, layout, x + bw - 2.0F, y, 2.0F, bh, body_col);
  // Positive terminal nub on right
  draw_logical_rect(renderer, layout, x + bw, y + 4.5F, 3.0F, 7.0F, body_col);

  // Three internal charge bars (PSP/PS3 style)
  const int segments = percent < 0 ? 0 : (percent >= 75 ? 3 : percent >= 40 ? 2 : percent >= 12 ? 1 : 0);
  const glm::vec4 seg_col = charging
      ? glm::vec4{0.46F, 0.96F, 0.56F, 0.96F * opacity}
      : body_col;
  for (int i = 0; i < 3; ++i) {
    const float sx = x + 4.0F + static_cast<float>(i) * 7.0F;
    const glm::vec4 col = (i < segments) ? seg_col : glm::vec4{1.0F, 1.0F, 1.0F, 0.16F * opacity};
    draw_logical_rect(renderer, layout, sx, y + 4.0F, 5.2F, bh - 8.0F, col);
  }
}

void draw_gamepad_glyph(auroreengine::gui_renderer &renderer,
                        const ContainedLayout &layout, float x, float y,
                        float opacity) {
  // Compact crisp PS3 controller silhouette matching the top-right Guide pill (26 x 16 logical px).
  const glm::vec4 col{1.0F, 1.0F, 1.0F, 0.92F * opacity};
  const glm::vec4 dark{0.0F, 0.0F, 0.0F, 0.45F * opacity};
  auroreengine::simple_params pill{};
  pill.size_px = {26.0F * layout.scale, 11.0F * layout.scale};
  pill.radius_px = 5.0F * layout.scale;
  pill.edge_fill = 1.0F;
  draw_logical_rect(renderer, layout, x, y + 1.5F, 26.0F, 11.0F, dark, pill);
  draw_logical_rect(renderer, layout, x, y, 26.0F, 11.0F, col, pill);
  // Left & right grips
  auroreengine::simple_params grip{};
  grip.size_px = {7.0F * layout.scale, 10.0F * layout.scale};
  grip.radius_px = 3.0F * layout.scale;
  grip.edge_fill = 1.0F;
  draw_logical_rect(renderer, layout, x + 1.0F, y + 7.0F, 7.0F, 10.0F, col, grip);
  draw_logical_rect(renderer, layout, x + 18.0F, y + 7.0F, 7.0F, 10.0F, col, grip);
  // Small dark analog/dpad detail cutouts
  draw_logical_rect(renderer, layout, x + 5.0F, y + 4.0F, 4.0F, 2.0F, dark);
  draw_logical_rect(renderer, layout, x + 6.0F, y + 3.0F, 2.0F, 4.0F, dark);
  draw_logical_rect(renderer, layout, x + 17.5F, y + 4.0F, 3.0F, 3.0F, dark);
}

void draw_companion_pills(auroreengine::gui_renderer &renderer,
                          const ContainedLayout &layout, float opacity,
                          const StatusBarCompanion &companion) {
  float right_cursor = StatusBarMetrics::frame_x - StatusBarMetrics::companion_gap;
  const float frame_y = StatusBarMetrics::frame_y;
  const float frame_h = StatusBarMetrics::frame_height;
  const auto text_scale = layout.height(22.0F * 2.5F);

  if (companion.show_battery && companion.battery_percent >= 0) {
    const std::string pct_text =
        std::to_string(std::clamp(companion.battery_percent, 0, 100)) + "%";
    const auto measured = renderer.measure_text(pct_text, text_scale * 0.5F);
    const float pct_w = measured.x * layout.framebuffer_width / layout.scale;
    const float pill_w = 18.0F + 31.0F + 10.0F + pct_w + 18.0F;
    const float pill_x = right_cursor - pill_w;
    draw_unified_glass_box(renderer, layout, pill_x, frame_y, pill_w, frame_h, opacity, false);
    draw_battery_icon(renderer, layout, pill_x + 18.0F, frame_y + (frame_h - 16.0F) * 0.5F,
                      companion.battery_percent, companion.battery_charging, opacity);
    const float tx = layout.x(pill_x + 18.0F + 31.0F + 10.0F);
    const float ty = layout.y(frame_y + 16.0F);
    renderer.draw_text(pct_text, tx, ty + layout.height(1.0F), text_scale,
                       {0.0F, 0.0F, 0.0F, 0.5F * opacity});
    renderer.draw_text(pct_text, tx, ty, text_scale,
                       {1.0F, 1.0F, 1.0F, 0.92F * opacity});
    right_cursor = pill_x - StatusBarMetrics::companion_gap;
  }

  if (companion.show_controller && companion.controller_opacity > 0.001F) {
    const float cop = opacity * std::clamp(companion.controller_opacity, 0.0F, 1.0F);
    // Matches PS3 Guide-tap pill (Image 13): [gamepad icon] [port #] [charge bars or "-"]
    const float pill_w = 138.0F;
    const float pill_x = right_cursor - pill_w;
    draw_unified_glass_box(renderer, layout, pill_x, frame_y, pill_w, frame_h, cop, false);
    draw_gamepad_glyph(renderer, layout, pill_x + 18.0F, frame_y + (frame_h - 17.0F) * 0.5F, cop);

    const std::string port_str = std::to_string(std::clamp(companion.controller_port, 1, 4));
    const float port_x = layout.x(pill_x + 52.0F);
    const float text_y = layout.y(frame_y + 15.0F);
    renderer.draw_text(port_str, port_x, text_y + layout.height(1.0F), text_scale,
                       {0.0F, 0.0F, 0.0F, 0.5F * cop});
    renderer.draw_text(port_str, port_x, text_y, text_scale,
                       {1.0F, 1.0F, 1.0F, 0.95F * cop});

    if (companion.controller_bars >= 0) {
      const int pct = companion.controller_bars >= 3 ? 100
                    : companion.controller_bars == 2 ? 66
                    : companion.controller_bars == 1 ? 33 : 5;
      draw_battery_icon(renderer, layout, pill_x + 84.0F, frame_y + (frame_h - 16.0F) * 0.5F,
                        pct, companion.controller_charging, cop);
    } else {
      // Wired / unknown charge level shows crisp "-" bar matching real PS3 XMB capture.
      draw_logical_rect(renderer, layout, pill_x + 92.0F, frame_y + frame_h * 0.5F - 1.0F,
                        14.0F, 2.5F, {1.0F, 1.0F, 1.0F, 0.85F * cop});
    }
  }
}

constexpr std::size_t kRingSegments = 32;

void draw_ring(auroreengine::gui_renderer &renderer,
               const ContainedLayout &layout, float center_x, float center_y,
               float radius, float width, glm::vec4 color) {
  std::array<auroreengine::simple_renderer::vertex_data, kRingSegments * 6>
      vertices{};
  constexpr auto pi = 3.14159265358979323846F;
  constexpr auto full_turn = 2.0F * pi;
  const auto inner = std::max(0.0F, radius - width * 0.5F);
  const auto outer = radius + width * 0.5F;

  const auto vertex = [&](float x, float y) {
    return auroreengine::simple_renderer::vertex_data{
        .position = {layout.x(x), layout.y(y)},
        .color = color,
        .tex_coords = {},
    };
  };
  for (std::size_t segment = 0; segment < kRingSegments; ++segment) {
    const auto angle0 = full_turn * static_cast<float>(segment) /
                        static_cast<float>(kRingSegments);
    const auto angle1 = full_turn * static_cast<float>(segment + 1) /
                        static_cast<float>(kRingSegments);
    const auto cos0 = std::cos(angle0);
    const auto sin0 = std::sin(angle0);
    const auto cos1 = std::cos(angle1);
    const auto sin1 = std::sin(angle1);
    const auto inner0 = vertex(center_x + cos0 * inner,
                               center_y + sin0 * inner);
    const auto outer0 = vertex(center_x + cos0 * outer,
                               center_y + sin0 * outer);
    const auto inner1 = vertex(center_x + cos1 * inner,
                               center_y + sin1 * inner);
    const auto outer1 = vertex(center_x + cos1 * outer,
                               center_y + sin1 * outer);
    const auto base = segment * 6;
    vertices[base + 0] = inner0;
    vertices[base + 1] = outer0;
    vertices[base + 2] = inner1;
    vertices[base + 3] = outer0;
    vertices[base + 4] = outer1;
    vertices[base + 5] = inner1;
  }
  renderer.draw_generic(std::span{vertices});
}

void draw_hand(auroreengine::gui_renderer &renderer,
               const ContainedLayout &layout, float center_x, float center_y,
               float angle, float length, float width, glm::vec4 color) {
  const auto dx = std::cos(angle);
  const auto dy = std::sin(angle);
  const auto px = -dy * width * 0.5F;
  const auto py = dx * width * 0.5F;
  const auto end_x = center_x + dx * length;
  const auto end_y = center_y + dy * length;
  const auto vertex = [&](float x, float y) {
    return auroreengine::simple_renderer::vertex_data{
        .position = {layout.x(x), layout.y(y)},
        .color = color,
        .tex_coords = {},
    };
  };
  const std::array vertices{
      vertex(center_x + px, center_y + py),
      vertex(center_x - px, center_y - py),
      vertex(end_x + px, end_y + py),
      vertex(center_x - px, center_y - py),
      vertex(end_x - px, end_y - py),
      vertex(end_x + px, end_y + py),
  };
  renderer.draw_generic(vertices);
}

void draw_clock_face(auroreengine::gui_renderer &renderer,
                     const ContainedLayout &layout,
                     const ClockHandAngles &angles, float x_offset,
                     float y_offset, float ring_width, float hand_width,
                     glm::vec4 color) {
  const auto center_x = StatusBarMetrics::icon_center_x + x_offset;
  const auto center_y = StatusBarMetrics::icon_center_y + y_offset;
  draw_ring(renderer, layout, center_x, center_y,
            StatusBarMetrics::icon_radius - ring_width * 0.5F - 0.6F,
            ring_width, color);
  draw_hand(renderer, layout, center_x, center_y, angles.hour_radians,
            StatusBarMetrics::icon_radius * 0.47F, hand_width, color);
  draw_hand(renderer, layout, center_x, center_y, angles.minute_radians,
            StatusBarMetrics::icon_radius * 0.69F, hand_width, color);
}

} // namespace

void StatusBarRenderer::render(auroreengine::gui_renderer &renderer,
                               const StatusBarTime &time,
                               float opacity, std::string_view label,
                               bool transparent_frame,
                               const StatusBarCompanion &companion) const {
  opacity = std::clamp(opacity, 0.0F, 1.0F);
  if (opacity <= 0.001F || !valid_status_bar_time(time)) {
    return;
  }

  // Date and Time Settings choose the order and clock style; the year is
  // never part of the status-bar clock.
  const auto am_text = ::openxmb::localization::shell_locale::translate("AM");
  const auto pm_text = ::openxmb::localization::shell_locale::translate("PM");
  const StatusBarFormat format{
      .order = status_bar_date_order(
          config::CONFIG.preference("date.format", "DD/MM/YYYY")),
      .twelve_hour =
          config::CONFIG.preference("time.format", "24-hour") == "12-hour",
      .seconds = config::CONFIG.enabled("time.seconds", false),
      .am = am_text,
      .pm = pm_text,
  };
  std::array<char, 64> text_buffer{};
  const auto text_size = format_status_bar_time(time, text_buffer, format);
  if (text_size == 0) {
    return;
  }
  const std::string_view time_text=label.empty()?std::string_view(text_buffer.data(), text_size):label;
  const auto layout = make_layout(renderer);

  if (companion.show_battery || companion.show_controller) {
    draw_companion_pills(renderer, layout, opacity, companion);
  }
  if (transparent_frame) {
    draw_unified_glass_box(renderer, layout, StatusBarMetrics::frame_x,
                           StatusBarMetrics::frame_y,
                           StatusBarMetrics::frame_width + 4.0F + layout.right_bleed,
                           StatusBarMetrics::frame_height, opacity, true);
  } else {
    renderer.draw_glass_frame(
        layout.x(StatusBarMetrics::frame_x), layout.y(StatusBarMetrics::frame_y),
        layout.height(StatusBarMetrics::frame_width + 4.0F + layout.right_bleed),
        layout.height(StatusBarMetrics::frame_height), opacity);
  }

  const auto text_scale =
      layout.height(StatusBarMetrics::text_size * 2.5F);
  // Aurore's text measurement API consumes the pre-geometry half scale (the
  // draw path expands it in the font geometry stage). Measuring at the draw
  // scale double-counts width and shifted right-aligned text far to the left.
  const auto measured = renderer.measure_text(time_text, text_scale * 0.5F);
  const auto text_x = layout.x(StatusBarMetrics::text_right_x) - measured.x;
  const auto text_y = layout.y(StatusBarMetrics::text_top_y);
  renderer.draw_text(time_text, text_x, text_y + layout.height(1.0F),
                     text_scale, {0.0F, 0.0F, 0.0F, 0.5F * opacity});
  renderer.draw_text(time_text, text_x, text_y, text_scale,
                     {1.0F, 1.0F, 1.0F, 0.92F * opacity});

  const auto angles = resolve_clock_hand_angles(time);
  draw_clock_face(renderer, layout, angles, 0.0F, 2.0F, 2.6F, 4.0F,
                  {0.0F, 0.0F, 0.0F, 0.55F * opacity});
  draw_clock_face(renderer, layout, angles, 0.0F, 0.0F, 5.2F, 6.2F,
                  {1.0F, 1.0F, 1.0F, 0.14F * opacity});
  draw_clock_face(renderer, layout, angles, 0.0F, 0.0F, 2.6F, 4.0F,
                  {1.0F, 1.0F, 1.0F, 0.96F * opacity});
}

bool StatusBarRenderer::render_local(
    auroreengine::gui_renderer &renderer,
    std::chrono::system_clock::time_point time, float opacity) const {
  const auto local = resolve_local_status_bar_time(time);
  if (!local.has_value()) {
    return false;
  }
  render(renderer, *local, opacity);
  return true;
}

} // namespace openxmb::xmb
