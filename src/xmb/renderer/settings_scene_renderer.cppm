module;

#include "openxmb/xmb/settings_scene.hpp"
#include "openxmb/xmb/background.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <chrono>
#include <cmath>
#include <span>
#include <string_view>

export module openxmb.xmb.settings_scene_renderer;

import auroreengine;
import openxmb.utils;
import openxmb.xmb.firmware_glass_icon_renderer;
import glm;

export namespace openxmb::xmb {

struct SettingsSceneIcon {
  std::string_view semantic_id;
  const auroreengine::texture *texture{};
  const auroreengine::texture *glass_texture{};
  bool preserve_colour{};
  const auroreengine::texture *badge_texture{};
};

struct SettingsSceneRenderOptions {
  bool glass_icons{};
  bool suppress_value_labels{};
};

class SettingsSceneRenderer {
public:
  void render(auroreengine::gui_renderer &renderer,
              const SettingsSceneSnapshot &snapshot,
              std::span<const SettingsSceneIcon> icons,
              SettingsSceneRenderOptions options = {}) const;
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

inline constexpr double settings_focused_glass_alpha = 0.90;
inline constexpr double settings_inactive_glass_alpha = 0.90;

struct ContainedLayout {
  float scale{};
  float offset_x{};
  float offset_y{};
  float framebuffer_width{};
  float framebuffer_height{};

  [[nodiscard]] float x(double logical_x) const noexcept {
    return static_cast<float>((offset_x + logical_x * scale) /
                              framebuffer_width);
  }
  [[nodiscard]] float y(double logical_y) const noexcept {
    return static_cast<float>((offset_y + logical_y * scale) /
                              framebuffer_height);
  }
  [[nodiscard]] float image_extent(double logical_extent) const noexcept {
    // Aurore images use framebuffer-height units on both axes and perform
    // aspect correction internally.
    return static_cast<float>(logical_extent * scale / framebuffer_height);
  }
  [[nodiscard]] float text_size(double logical_size) const noexcept {
    return image_extent(logical_size * 2.5);
  }
};

[[nodiscard]] ContainedLayout
make_layout(const auroreengine::gui_renderer &renderer) noexcept {
  const auto width = static_cast<float>(renderer.frame_size.width);
  const auto height = static_cast<float>(renderer.frame_size.height);
  const auto scale = static_cast<float>(std::min(
      static_cast<double>(width) / SettingsSceneMetrics::logical_width,
      static_cast<double>(height) / SettingsSceneMetrics::logical_height));
  return {
      .scale = scale,
      .offset_x = static_cast<float>(
          (width - SettingsSceneMetrics::logical_width * scale) * 0.5),
      .offset_y = static_cast<float>(
          (height - SettingsSceneMetrics::logical_height * scale) * 0.5),
      .framebuffer_width = width,
      .framebuffer_height = height,
  };
}

[[nodiscard]] const SettingsSceneIcon *
find_icon(std::span<const SettingsSceneIcon> icons,
          std::string_view semantic_id) noexcept {
  for (const auto &icon : icons) {
    if (icon.semantic_id == semantic_id)
      return &icon;
  }
  return nullptr;
}

void draw_icon(auroreengine::gui_renderer &renderer,
               const ContainedLayout &layout, const SettingsRowVisual &row,
               const SettingsSceneIcon &icon, bool glass) {
  const auto extent = layout.image_extent(row.icon_extent);
  const auto x = layout.x(row.icon_center_x - row.icon_extent * 0.5);
  const auto y = layout.y(row.center_y - row.icon_extent * 0.5);
  const auto glass_alpha = row.focused
                               ? std::min(settings_focused_glass_alpha,
                                          row.alpha * settings_focused_glass_alpha)
                               : row.alpha * settings_inactive_glass_alpha;
  const auto tint =
      glm::vec4(utils::xmb_icon_colour(openxmb::xmb::wall_clock_now()), static_cast<float>(glass ? glass_alpha : row.alpha));
  if (!icon.preserve_colour && glass && icon.glass_texture != nullptr && icon.glass_texture->loaded)
    draw_firmware_glass_icon(renderer, *icon.glass_texture, x, y, extent, extent, tint);
  else if (icon.texture != nullptr) {
    const auto col = icon.preserve_colour
                         ? glm::vec4(1.0F, 1.0F, 1.0F, static_cast<float>(row.alpha))
                         : tint;
    renderer.draw_image_a(*icon.texture, x, y, extent, extent, col);
  }
  if (icon.badge_texture != nullptr && icon.badge_texture->loaded && icon.badge_texture->height > 0) {
    const float bh = 26.0F;
    const float bw = bh * static_cast<float>(icon.badge_texture->width) / static_cast<float>(icon.badge_texture->height);
    const float bx = layout.x(1215.0);
    const float by = layout.y(row.center_y + (row.focused ? 4.0 : 0.0) - bh * 0.5F);
    renderer.draw_image(*icon.badge_texture, bx, by, layout.image_extent(bw), layout.image_extent(bh),
                        {1.0F, 1.0F, 1.0F, static_cast<float>(row.alpha * (row.focused ? 0.96 : 0.72))});
  }
}

void draw_focused_label(auroreengine::gui_renderer &renderer,
                        const ContainedLayout &layout,
                        const SettingsRowVisual &row) {
  const float pulse = 0.62F + 0.94F * (0.5F + 0.5F * std::sin(static_cast<float>(openxmb::xmb::animation_clock_seconds()) * 3.65F));
  renderer.draw_text_pixels(row.label,layout.offset_x+row.label_x*layout.scale,
      layout.offset_y+(row.center_y+3.0)*layout.scale,row.label_size*layout.scale,
      {1,1,1,static_cast<float>(row.alpha)},0.98F,1.08F*pulse);

}

// Left edge of the option list's panel (choice_overlay.cpp), in canvas units.
constexpr double kChoicePanelLeft = 1322.0;
constexpr double kChoicePanelGap = 32.0;

void draw_wrapped_description(auroreengine::gui_renderer &renderer,
                              const ContainedLayout &layout,
                              const SettingsRowVisual &row,
                              bool choice_panel_open) {
  if (!row.has_description || row.description_alpha <= 0.001 ||
      row.description_max_width <= 0.0)
    return;

  // Measured at the size it is drawn, in pixels; with the option list open
  // the description stops short of its panel instead of running under it.
  const auto pixels = 22.0F * layout.scale;
  auto logical_width = row.description_max_width;
  if (choice_panel_open)
    logical_width = std::min(logical_width, kChoicePanelLeft - kChoicePanelGap - row.description_x);
  if (logical_width <= 0.0)
    return;
  const auto max_width = static_cast<float>(logical_width * layout.scale);
  auto cursor = std::size_t{};
  auto line = std::size_t{};
  while (cursor < row.description.size() &&
         line < SettingsSceneMetrics::max_description_lines) {
    while (cursor < row.description.size() &&
           (row.description[cursor] == ' ' || row.description[cursor] == '\n'))
      ++cursor;
    if (cursor >= row.description.size())
      break;

    const auto line_start = cursor;
    auto accepted_end = cursor;
    while (cursor < row.description.size()) {
      const auto word_start = cursor;
      while (cursor < row.description.size() &&
             row.description[cursor] != ' ' && row.description[cursor] != '\n')
        ++cursor;
      const auto candidate_end = cursor;
      const auto candidate =
          row.description.substr(line_start, candidate_end - line_start);
      // Aurore's measurement consumes the pre-geometry half scale.
      if (accepted_end != line_start &&
          renderer.text_width_pixels(candidate, pixels) > max_width) {
        cursor = word_start;
        break;
      }
      accepted_end = candidate_end;
      if (cursor < row.description.size() && row.description[cursor] == '\n') {
        ++cursor;
        break;
      }
      while (cursor < row.description.size() && row.description[cursor] == ' ')
        ++cursor;
    }
    if (accepted_end == line_start)
      accepted_end = cursor;
    const auto text =
        row.description.substr(line_start, accepted_end - line_start);
    renderer.draw_text_pixels(text,layout.offset_x+row.description_x*layout.scale,
        layout.offset_y+(row.description_y+static_cast<double>(line)*row.description_line_height)*layout.scale,
        pixels,{0.92F,0.92F,0.92F,static_cast<float>(row.description_alpha)},0.95F);
    ++line;
  }
}

} // namespace

void SettingsSceneRenderer::render(auroreengine::gui_renderer &renderer,
                                   const SettingsSceneSnapshot &snapshot,
                                   std::span<const SettingsSceneIcon> icons,
                                   SettingsSceneRenderOptions options) const {
  const auto layout = make_layout(renderer);
  for (std::size_t index = 0; index < snapshot.row_count; ++index) {
    const auto &row = snapshot.rows[index];
    if (row.alpha <= 0.001)
      continue;

    if (const auto *icon = find_icon(icons, row.icon_ref))
      draw_icon(renderer, layout, row, *icon, options.glass_icons);

    if (row.focused) {
      draw_focused_label(renderer, layout, row);
      draw_wrapped_description(renderer, layout, row, options.suppress_value_labels);
    } else {
      const auto value = 235.0F / 255.0F;
      renderer.draw_text_pixels(row.label,layout.offset_x+row.label_x*layout.scale,
          layout.offset_y+(row.center_y+11.0)*layout.scale,row.label_size*layout.scale,
          {value,value,value,static_cast<float>(row.alpha)},0.96F);
    }

    if (!options.suppress_value_labels && row.has_value &&
        row.value_alpha > 0.001) {
      const auto size = static_cast<float>(row.value_size)*layout.scale;
      const auto label_size = static_cast<float>(row.label_size)*layout.scale;
      const auto label_right =
          layout.offset_x + row.label_x * layout.scale +
          renderer.text_width_pixels(row.label, label_size) + 36.0F * layout.scale;
      const auto right_edge = layout.offset_x + row.value_right_x * layout.scale;
      const auto max_width = std::max(120.0F * layout.scale, static_cast<float>(right_edge - label_right));
      std::string shown(row.value);
      auto measured = renderer.text_width_pixels(shown, size);
      if (measured > max_width && shown.size() > 6) {
        const bool is_path = shown.find('\\') != std::string::npos || shown.find('/') != std::string::npos;
        if (is_path) {
          // Left-elide long filesystem paths ("...\OpenXMB\Games") so the leaf folder stays visible
          std::size_t cut = 1;
          while (cut + 4 < shown.size()) {
            const std::string candidate = "..." + shown.substr(cut);
            const auto w = renderer.text_width_pixels(candidate, size);
            if (w <= max_width) { shown = candidate; measured = w; break; }
            ++cut;
          }
        } else {
          while (shown.size() > 4) {
            shown.pop_back();
            while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xc0u) == 0x80u) shown.pop_back();
            const std::string candidate = shown + "...";
            const auto w = renderer.text_width_pixels(candidate, size);
            if (w <= max_width) { shown = candidate; measured = w; break; }
          }
        }
      }
      const auto color =
          row.focused
              ? glm::vec3(245.0F / 255.0F, 240.0F / 255.0F, 250.0F / 255.0F)
              : glm::vec3(235.0F / 255.0F);
      renderer.draw_text_pixels(shown,
          right_edge - measured,
          layout.offset_y+(row.center_y+(row.focused?3.0:11.0))*layout.scale,size,
          glm::vec4(color, static_cast<float>(row.value_alpha)),0.96F);
    }
  }
}

} // namespace openxmb::xmb
