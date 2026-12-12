/* This file is a part of the OpenXMB desktop experience project.
 * Copyright (C) 2025-2026 Syndromatic Ltd. All rights reserved
 * Designed by Kavish Krishnakumar in Manchester.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

module;

#include "../../localization/shell_locale.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:wizard_overlay;

import auroreengine;
import glm;
import openxmb.config;
import :component;
import :dialog_chrome;
import :main;
import :setup_controls;
import :xmb_presentation;

export namespace app {

// Reusable PS3 multi-step settings wizard overlay matching 024633..024914
// (Internet Connection Settings), 025215..025309 (Audio Output Settings), and
// 025516..025522 (Memory Card creation). Built directly on setup_controls and
// the extracted PS3 assets in assets/shell/setup/.
class wizard_overlay final : public component, public action_receiver {
public:
  enum class StepKind { choice, checklist, summary };

  struct ChoiceOption {
    std::string label;
    std::string hint;
    // Extracted PS3 setup artwork stem: "cable_hdmi" | "cable_spdif" | "cable_avmulti" | "lan_cable"
    // (also accepts legacy short aliases "hdmi" | "optical" | "analog").
    std::string artwork;
  };

  struct ChecklistOption {
    std::string label;
    bool checked{false};
    bool mandatory{false};
  };

  struct Step {
    StepKind kind{StepKind::choice};
    std::string prompt;
    std::string bottom_hint;
    std::vector<ChoiceOption> choices;
    std::vector<ChecklistOption> checks;
    std::vector<std::pair<std::string, std::string>> summary_rows;
    std::size_t selected{0};
    std::size_t scroll{0};
    float visual_scroll{0.0F};
    std::function<bool(std::size_t step_idx, Step& step, std::vector<Step>& all_steps)> on_advance;
  };

  wizard_overlay(std::string header_title, std::vector<Step> steps,
                 std::function<void(const std::vector<Step>&)> on_finish = {},
                 std::string header_icon = {})
      : header_title_(std::move(header_title)),
        header_icon_(std::move(header_icon)),
        steps_(std::move(steps)),
        on_finish_(std::move(on_finish)) {}

  void set_header_icon(std::string bar_name) { header_icon_ = std::move(bar_name); }

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  bool staged_entrance() const override { return true; }
  float typography_scale() const override { return 2.5F; }

  result tick(shell* host) override {
    if (!assets_loaded_ && host != nullptr) {
      assets_loaded_ = true;
      if (auto* loader = host->resource_loader_ptr()) {
        if (!header_icon_.empty()) {
          icons_.load(*loader, std::string("../setup/") + header_icon_);
        }
        for (const auto& step : steps_) {
          for (const auto& opt : step.choices) {
            const auto asset = resolve_artwork_asset(opt.artwork);
            if (!asset.empty()) icons_.load(*loader, std::string("../setup/") + asset);
          }
        }
      }
    }
    return result::success;
  }

  result on_action(action a) override {
    if (steps_.empty()) return result::close | result::back_sound;
    auto& st = steps_[current_];
    switch (a) {
      case action::cancel:
        return result::close | result::back_sound;
      case action::left:
        if (current_ == 0) return result::success | result::error_rumble;
        previous_ = current_;
        direction_ = -1.0F;
        step_changed_ = std::chrono::steady_clock::now();
        --current_;
        return result::success | result::back_sound;
      case action::up:
        if (st.kind == StepKind::choice && !st.choices.empty()) {
          if (st.selected == 0) return result::success | result::error_rumble;
          --st.selected;
          return result::success | result::ok_sound;
        }
        if (st.kind == StepKind::checklist && !st.checks.empty()) {
          if (st.selected == 0) return result::success | result::error_rumble;
          --st.selected;
          if (st.selected < st.scroll) st.scroll = st.selected;
          return result::success | result::ok_sound;
        }
        if (st.kind == StepKind::summary && st.scroll > 0) {
          --st.scroll;
          return result::success | result::ok_sound;
        }
        return result::success | result::error_rumble;
      case action::down:
        if (st.kind == StepKind::choice && !st.choices.empty()) {
          if (st.selected + 1 >= st.choices.size()) return result::success | result::error_rumble;
          ++st.selected;
          return result::success | result::ok_sound;
        }
        if (st.kind == StepKind::checklist && !st.checks.empty()) {
          if (st.selected + 1 >= st.checks.size()) return result::success | result::error_rumble;
          ++st.selected;
          if (st.selected >= st.scroll + kChecklistVisible) st.scroll = st.selected - kChecklistVisible + 1;
          return result::success | result::ok_sound;
        }
        if (st.kind == StepKind::summary && st.scroll + kSummaryVisible < st.summary_rows.size()) {
          ++st.scroll;
          return result::success | result::ok_sound;
        }
        return result::success | result::error_rumble;
      case action::right:
        return advance();
      case action::ok:
        if (st.kind == StepKind::checklist && st.selected < st.checks.size()) {
          if (st.checks[st.selected].mandatory) return result::success | result::error_rumble;
          st.checks[st.selected].checked = !st.checks[st.selected].checked;
          return result::success | result::confirm_sound;
        }
        return advance();
      default:
        return result::success;
    }
  }

  void render(auroreengine::gui_renderer& renderer, shell* host) override {
    const auto now = std::chrono::steady_clock::now();
    const float dt = last_render_.time_since_epoch().count() > 0
        ? std::clamp(std::chrono::duration<float>(now - last_render_).count(), 0.0F, 0.05F)
        : 0.016F;
    last_render_ = now;

    const float age = dialog_chrome::seconds_since(opened_);
    const float footer_alpha = dialog_chrome::smooth01(age / 0.12F);
    const float content_alpha = dialog_chrome::smooth01((age - 0.03F) / 0.15F);
    const float divider_alpha = dialog_chrome::smooth01((age - 0.10F) / 0.14F);

    xmb_canvas c(renderer);
    const float shade = dialog_chrome::shade_alpha(dialog_chrome::message_shade);
    c.rect(0, 0, 1920, 1080, {0, 0, 0, shade * footer_alpha});
    dialog_chrome::divider_frame(c, divider_alpha);
    if (!header_title_.empty()) {
      const float tx = !header_icon_.empty() ? 168.0F : 110.0F;
      if (!header_icon_.empty()) {
        icons_.box(c, std::string("../setup/") + header_icon_, 110.0F, 150.0F, 46.0F, 46.0F, content_alpha);
      }
      dialog_chrome::dialog_shadowed_text(c, header_title_, tx, 188.0F, 26.0F, content_alpha * 0.96F, 0.0F, false);
    }

    if (steps_.empty()) return;

    // Smooth horizontal page-slide transition matching initial_setup.cppm (530 px, 0.25 s)
    const float slide_p = std::clamp(dialog_chrome::seconds_since(step_changed_) / 0.25F, 0.0F, 1.0F);
    const float eased = dialog_chrome::smooth01(slide_p);
    if (previous_ != current_ && previous_ < steps_.size() && slide_p < 1.0F) {
      render_step(renderer, c, steps_[previous_], -direction_ * 530.0F * eased, content_alpha * (1.0F - eased), dt);
    }
    const float cur_dx = (previous_ == current_) ? 0.0F : direction_ * 530.0F * (1.0F - eased);
    const float cur_alpha = content_alpha * ((previous_ == current_) ? 1.0F : eased);
    render_step(renderer, c, steps_[current_], cur_dx, cur_alpha, dt);

    // Authentic 25-fps traced outward-drifting PS3 page arrows from setup_controls!
    const auto& st = steps_[current_];
    if (current_ > 0) setup_controls::page_arrow(c, true, content_alpha);
    if (current_ + 1 < steps_.size() || st.kind == StepKind::checklist) {
      setup_controls::page_arrow(c, false, content_alpha);
    }

    if (host) {
      const char* ok_label = st.kind == StepKind::checklist ? "Enter" : "Enter";
      host->render_message_footer(
          renderer,
          std::array{std::pair{action::ok, ok_label}, std::pair{action::cancel, "Cancel"}},
          footer_alpha);
    }
  }

private:
  static constexpr std::size_t kChecklistVisible = 10;
  static constexpr std::size_t kSummaryVisible = 10;

  static std::string resolve_artwork_asset(std::string_view kind) {
    if (kind == "hdmi" || kind == "cable_hdmi") return "cable_hdmi";
    if (kind == "optical" || kind == "cable_spdif") return "cable_spdif";
    if (kind == "analog" || kind == "cable_avmulti") return "cable_avmulti";
    if (kind == "lan" || kind == "lan_cable") return "lan_cable";
    if (kind == "component" || kind == "cable_component") return "cable_component";
    return std::string(kind);
  }

  void render_step(auroreengine::gui_renderer& renderer, const xmb_canvas& c,
                   Step& st, float dx, float alpha, float dt) const {
    if (alpha <= 0.001F) return;
    const float ui = config::CONFIG.textScale;
    if (!st.prompt.empty()) {
      dialog_chrome::dialog_shadowed_text(c, st.prompt, 960.0F + dx, 318.0F, 26.0F, alpha, 0.0F, true);
    }

    std::string active_hint = st.bottom_hint;
    if (st.kind == StepKind::choice) {
      const float pitch = 44.0F * ui;
      const float start_y = 440.0F;
      for (std::size_t i = 0; i < st.choices.size(); ++i) {
        const float y = start_y + static_cast<float>(i) * pitch;
        const bool focused = (i == st.selected);
        const float left_x = 740.0F + dx;
        setup_controls::selectable_text(c, st.choices[i].label, left_x, y, 25.0F, focused, alpha, false, true, false);
        if (focused) {
          if (!st.choices[i].hint.empty()) active_hint = st.choices[i].hint;
          const auto asset = resolve_artwork_asset(st.choices[i].artwork);
          if (!asset.empty()) {
            // Render the REAL extracted PS3 cable PNG (156x250 or 302x34 for lan_cable)
            // matching 025215 Audio Output Settings!
            if (asset == "lan_cable") {
              icons_.box(c, "../setup/lan_cable", 960.0F - 151.0F + dx, 670.0F, 302.0F, 34.0F, alpha);
            } else {
              icons_.box(c, std::string("../setup/") + asset, 960.0F - 78.0F + dx, 586.0F, 156.0F, 250.0F, alpha);
            }
          }
        }
      }
    } else if (st.kind == StepKind::checklist) {
      const float pitch = 40.0F * ui;
      const float list_top = 412.0F;
      const std::size_t total = st.checks.size();
      const std::size_t max_off = total > kChecklistVisible ? (total - kChecklistVisible) : 0;
      st.scroll = std::min(st.scroll, max_off);

      // Smooth exponential gliding scroll
      const float target = static_cast<float>(st.scroll);
      const float blend = 1.0F - std::exp(-16.0F * dt);
      st.visual_scroll += (target - st.visual_scroll) * blend;
      if (std::abs(target - st.visual_scroll) < 0.002F) st.visual_scroll = target;

      const float list_h = static_cast<float>(kChecklistVisible) * pitch;
      if (total > kChecklistVisible) {
        setup_controls::scrollbar_smooth(
            c, 728.0F + dx, list_top - 22.0F, list_h - 10.0F,
            total, kChecklistVisible, st.visual_scroll, alpha);
      }

      const float clip_top = list_top - 30.0F * ui;
      const float clip_h = list_h + 16.0F * ui;
      renderer.set_clip(
          (c.ox + (748.0F + dx) * c.scale) / static_cast<float>(renderer.frame_size.width),
          (c.oy + clip_top * c.scale) / static_cast<float>(renderer.frame_size.height),
          (900.0F * c.scale) / static_cast<float>(renderer.frame_size.width),
          (clip_h * c.scale) / static_cast<float>(renderer.frame_size.height));

      for (std::size_t idx = 0; idx < total; ++idx) {
        const float rel = static_cast<float>(idx) - st.visual_scroll;
        if (rel < -1.1F || rel > static_cast<float>(kChecklistVisible) + 0.3F) continue;
        float edge_fade = 1.0F;
        if (rel < 0.0F) edge_fade = std::clamp(1.0F + rel, 0.0F, 1.0F);
        else if (rel > static_cast<float>(kChecklistVisible) - 1.0F) {
          edge_fade = std::clamp(static_cast<float>(kChecklistVisible) - rel, 0.0F, 1.0F);
        }
        const auto& item = st.checks[idx];
        const float y = list_top + rel * pitch;
        const bool focused = (idx == st.selected);
        setup_controls::checkbox(
            c, 764.0F + dx, y - 19.0F, item.label, item.checked,
            focused, alpha * edge_fade, item.mandatory, false, 23.0F);
      }
      renderer.reset_clip();
    } else if (st.kind == StepKind::summary) {
      dialog_chrome::dialog_shadowed_text(c, ::openxmb::localization::shell_locale::translate("Settings List"),
                                          960.0F + dx, 356.0F, 22.0F, alpha * 0.90F, 0.0F, true);
      const float pitch = 38.0F * ui;
      const float list_top = 408.0F;
      const float pixels = 23.0F * c.scale * ui;
      const std::size_t total = st.summary_rows.size();
      const std::size_t max_off = total > kSummaryVisible ? (total - kSummaryVisible) : 0;
      st.scroll = std::min(st.scroll, max_off);

      const float target = static_cast<float>(st.scroll);
      const float blend = 1.0F - std::exp(-16.0F * dt);
      st.visual_scroll += (target - st.visual_scroll) * blend;
      if (std::abs(target - st.visual_scroll) < 0.002F) st.visual_scroll = target;

      const float list_h = static_cast<float>(kSummaryVisible) * pitch;
      if (total > kSummaryVisible) {
        setup_controls::scrollbar_smooth(
            c, 340.0F + dx, list_top - 20.0F, list_h - 10.0F,
            total, kSummaryVisible, st.visual_scroll, alpha);
      }

      const float clip_top = list_top - 28.0F * ui;
      const float clip_h = list_h + 14.0F * ui;
      renderer.set_clip(
          (c.ox + (360.0F + dx) * c.scale) / static_cast<float>(renderer.frame_size.width),
          (c.oy + clip_top * c.scale) / static_cast<float>(renderer.frame_size.height),
          (1400.0F * c.scale) / static_cast<float>(renderer.frame_size.width),
          (clip_h * c.scale) / static_cast<float>(renderer.frame_size.height));

      for (std::size_t idx = 0; idx < total; ++idx) {
        const float rel = static_cast<float>(idx) - st.visual_scroll;
        if (rel < -1.1F || rel > static_cast<float>(kSummaryVisible) + 0.3F) continue;
        const auto& [k, v] = st.summary_rows[idx];
        const float y = list_top + rel * pitch;
        if (!k.empty()) {
          const float kw = renderer.text_width_pixels(k, pixels) / c.scale;
          dialog_chrome::dialog_shadowed_text(c, k, 938.0F + dx - kw, y, 23.0F, alpha * 0.92F, 0.0F, false);
        }
        dialog_chrome::dialog_shadowed_text(c, v, 974.0F + dx, y, 23.0F, alpha * 0.95F, 0.0F, false);
      }
      renderer.reset_clip();
    }

    if (!active_hint.empty()) dialog_chrome::bottom_hint(c, active_hint, alpha);
  }

  result advance() {
    auto& st = steps_[current_];
    if (st.on_advance && !st.on_advance(current_, st, steps_)) {
      return result::success | result::ok_sound;
    }
    if (current_ + 1 < steps_.size()) {
      previous_ = current_;
      direction_ = 1.0F;
      step_changed_ = std::chrono::steady_clock::now();
      ++current_;
      return result::success | result::ok_sound;
    }
    if (on_finish_) on_finish_(steps_);
    return result::close | result::confirm_sound;
  }

  std::string header_title_;
  std::string header_icon_;
  bool assets_loaded_{false};
  media_icons icons_;
  std::vector<Step> steps_;
  std::function<void(const std::vector<Step>&)> on_finish_;
  std::size_t current_{0};
  std::size_t previous_{0};
  float direction_{1.0F};
  std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()};
  std::chrono::steady_clock::time_point step_changed_{std::chrono::steady_clock::now()};
  std::chrono::steady_clock::time_point last_render_{};
};

} // namespace app
