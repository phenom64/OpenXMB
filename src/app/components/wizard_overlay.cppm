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
import :xmb_presentation;

export namespace app {

// Reusable PS3 multi-step settings wizard overlay matching 024633..024914
// (Internet Connection Settings), 025215..025309 (Audio Output Settings), and
// 025516..025522 (Memory Card creation).
class wizard_overlay final : public component, public action_receiver {
public:
  enum class StepKind { choice, checklist, summary };

  struct ChoiceOption {
    std::string label;
    std::string hint;
    std::string artwork; // optional "hdmi" | "optical" | "analog"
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
    // Optional callback invoked when advancing past this step; returns false to stop advancing.
    std::function<bool(std::size_t step_idx, Step& step, std::vector<Step>& all_steps)> on_advance;
  };

  wizard_overlay(std::string header_title, std::vector<Step> steps,
                 std::function<void(const std::vector<Step>&)> on_finish = {})
      : header_title_(std::move(header_title)),
        steps_(std::move(steps)),
        on_finish_(std::move(on_finish)) {}

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  bool staged_entrance() const override { return true; }
  float typography_scale() const override { return 2.5F; }

  result on_action(action a) override {
    if (steps_.empty()) return result::close | result::back_sound;
    auto& st = steps_[current_];
    switch (a) {
      case action::cancel:
        return result::close | result::back_sound;
      case action::left:
        if (current_ == 0) return result::success | result::error_rumble;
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
    const float age = dialog_chrome::seconds_since(opened_);
    const float footer_alpha = dialog_chrome::smooth01(age / 0.12F);
    const float content_alpha = dialog_chrome::smooth01((age - 0.03F) / 0.15F);
    const float divider_alpha = dialog_chrome::smooth01((age - 0.10F) / 0.14F);

    xmb_canvas c(renderer);
    const float shade = dialog_chrome::shade_alpha(dialog_chrome::message_shade);
    c.rect(0, 0, 1920, 1080, {0, 0, 0, shade * footer_alpha});
    dialog_chrome::divider_frame(c, divider_alpha);
    if (!header_title_.empty()) dialog_chrome::header_bar(c, header_title_, content_alpha);

    if (steps_.empty()) return;
    const auto& st = steps_[current_];
    const bool has_left = current_ > 0;
    const bool has_right = (current_ + 1 < steps_.size()) || st.kind == StepKind::checklist;
    dialog_chrome::wizard_arrows(c, has_left, has_right, content_alpha);

    const float ui = config::CONFIG.textScale;
    if (!st.prompt.empty()) {
      dialog_chrome::dialog_shadowed_text(c, st.prompt, 960.0F, 318.0F, 26.0F, content_alpha, 0.0F, true);
    }

    std::string active_hint = st.bottom_hint;
    if (st.kind == StepKind::choice) {
      const float pitch = 44.0F * ui;
      const float start_y = 510.0F;
      const float pixels = 25.0F * c.scale * ui;
      const float cap = 25.0F * dialog_chrome::choice_cap_height * ui;
      for (std::size_t i = 0; i < st.choices.size(); ++i) {
        const float y = start_y + static_cast<float>(i) * pitch;
        const bool focused = (i == st.selected);
        const float left_x = 850.0F;
        if (focused) {
          const float w = renderer.text_width_pixels(st.choices[i].label, pixels) / c.scale;
          const float focus = 0.65F + 0.35F * dialog_chrome::focus_breath();
          dialog_chrome::choice_focus_halo(c, left_x, y - cap, w, cap, focus, content_alpha);
          dialog_chrome::dialog_shadowed_text(c, st.choices[i].label, left_x, y, 25.0F, content_alpha, focus, false);
          if (!st.choices[i].hint.empty()) active_hint = st.choices[i].hint;
          if (!st.choices[i].artwork.empty()) {
            draw_connector_artwork(c, st.choices[i].artwork, 960.0F, 680.0F, content_alpha);
          }
        } else {
          dialog_chrome::dialog_shadowed_text(c, st.choices[i].label, left_x, y, 25.0F, content_alpha * 0.85F, 0.0F, false);
        }
      }
    } else if (st.kind == StepKind::checklist) {
      const float pitch = 40.0F * ui;
      const float list_top = 412.0F;
      const float pixels = 23.0F * c.scale * ui;
      const float cap = 23.0F * dialog_chrome::choice_cap_height * ui;
      const std::size_t total = st.checks.size();
      const std::size_t max_off = total > kChecklistVisible ? (total - kChecklistVisible) : 0;
      const std::size_t scroll = std::min(st.scroll, max_off);
      if (total > kChecklistVisible) {
        dialog_chrome::vertical_scrollbar(
            c, 720.0F, list_top - 22.0F, static_cast<float>(kChecklistVisible) * pitch - 10.0F,
            max_off > 0 ? static_cast<float>(scroll) / static_cast<float>(max_off) : 0.0F,
            static_cast<float>(kChecklistVisible) / static_cast<float>(total),
            scroll > 0, scroll + kChecklistVisible < total, content_alpha);
      }
      for (std::size_t i = 0; i < kChecklistVisible && scroll + i < total; ++i) {
        const std::size_t idx = scroll + i;
        const auto& item = st.checks[idx];
        const float y = list_top + static_cast<float>(i) * pitch;
        const bool focused = (idx == st.selected);
        dialog_chrome::checkbox(c, 764.0F, y - 20.0F, 22.0F, item.checked, !item.mandatory, content_alpha);
        const float alpha = content_alpha * (item.mandatory ? 0.52F : 0.94F);
        if (focused) {
          const float w = renderer.text_width_pixels(item.label, pixels) / c.scale;
          const float focus = 0.60F + 0.40F * dialog_chrome::focus_breath();
          dialog_chrome::choice_focus_halo(c, 800.0F, y - cap, w, cap, focus, content_alpha);
          dialog_chrome::dialog_shadowed_text(c, item.label, 800.0F, y, 23.0F, alpha, focus, false);
        } else {
          dialog_chrome::dialog_shadowed_text(c, item.label, 800.0F, y, 23.0F, alpha, 0.0F, false);
        }
      }
    } else if (st.kind == StepKind::summary) {
      dialog_chrome::dialog_shadowed_text(c, ::openxmb::localization::shell_locale::translate("Settings List"),
                                          960.0F, 356.0F, 22.0F, content_alpha * 0.90F, 0.0F, true);
      const float pitch = 38.0F * ui;
      const float list_top = 408.0F;
      const float pixels = 23.0F * c.scale * ui;
      const std::size_t total = st.summary_rows.size();
      const std::size_t max_off = total > kSummaryVisible ? (total - kSummaryVisible) : 0;
      const std::size_t scroll = std::min(st.scroll, max_off);
      if (total > kSummaryVisible) {
        dialog_chrome::vertical_scrollbar(
            c, 340.0F, list_top - 20.0F, static_cast<float>(kSummaryVisible) * pitch - 10.0F,
            max_off > 0 ? static_cast<float>(scroll) / static_cast<float>(max_off) : 0.0F,
            static_cast<float>(kSummaryVisible) / static_cast<float>(total),
            scroll > 0, scroll + kSummaryVisible < total, content_alpha);
      }
      for (std::size_t i = 0; i < kSummaryVisible && scroll + i < total; ++i) {
        const auto& [k, v] = st.summary_rows[scroll + i];
        const float y = list_top + static_cast<float>(i) * pitch;
        if (!k.empty()) {
          const float kw = renderer.text_width_pixels(k, pixels) / c.scale;
          dialog_chrome::dialog_shadowed_text(c, k, 938.0F - kw, y, 23.0F, content_alpha * 0.92F, 0.0F, false);
        }
        dialog_chrome::dialog_shadowed_text(c, v, 974.0F, y, 23.0F, content_alpha * 0.95F, 0.0F, false);
      }
    }

    if (!active_hint.empty()) dialog_chrome::bottom_hint(c, active_hint, content_alpha);
    if (host) {
      const char* ok_label = st.kind == StepKind::checklist ? "Toggle" : "Enter";
      host->render_message_footer(
          renderer,
          std::array{std::pair{action::ok, ok_label}, std::pair{action::cancel, "Cancel"}},
          footer_alpha);
    }
  }

private:
  static constexpr std::size_t kChecklistVisible = 10;
  static constexpr std::size_t kSummaryVisible = 10;

  result advance() {
    auto& st = steps_[current_];
    if (st.on_advance && !st.on_advance(current_, st, steps_)) {
      return result::success | result::ok_sound;
    }
    if (current_ + 1 < steps_.size()) {
      ++current_;
      return result::success | result::ok_sound;
    }
    if (on_finish_) on_finish_(steps_);
    return result::close | result::confirm_sound;
  }

  static void draw_connector_artwork(const xmb_canvas& c, std::string_view kind, float cx, float y, float alpha) {
    // Minimal crisp PS3-style connector silhouette (matching 025215 HDMI diagram).
    if (kind == "hdmi") {
      // Port outline above
      c.shape(cx - 22.0F, y - 34.0F, 44.0F, 14.0F, {0.82F, 0.84F, 0.88F, 0.85F * alpha}, 3.0F, 1.5F, 0.25F);
      // Gold plug tip + dark cable hood + stem
      c.rect(cx - 18.0F, y + 6.0F, 36.0F, 18.0F, {0.86F, 0.72F, 0.34F, 0.95F * alpha});
      c.shape(cx - 26.0F, y + 24.0F, 52.0F, 54.0F, {0.26F, 0.27F, 0.30F, 0.95F * alpha}, 4.0F, 0.0F, 1.0F);
      c.rect(cx - 8.0F, y + 78.0F, 16.0F, 26.0F, {0.20F, 0.21F, 0.24F, 0.95F * alpha});
    } else if (kind == "optical") {
      c.shape(cx - 14.0F, y - 34.0F, 28.0F, 22.0F, {0.82F, 0.84F, 0.88F, 0.85F * alpha}, 3.0F, 1.5F, 0.25F);
      c.rect(cx - 6.0F, y + 6.0F, 12.0F, 18.0F, {0.92F, 0.24F, 0.18F, 0.90F * alpha});
      c.shape(cx - 18.0F, y + 24.0F, 36.0F, 52.0F, {0.26F, 0.27F, 0.30F, 0.95F * alpha}, 4.0F, 0.0F, 1.0F);
      c.rect(cx - 6.0F, y + 76.0F, 12.0F, 28.0F, {0.20F, 0.21F, 0.24F, 0.95F * alpha});
    } else {
      // Analog / Stereo jack / RCA trio
      const std::array<glm::vec4, 2> cols{{{0.92F, 0.92F, 0.94F, 0.95F * alpha}, {0.90F, 0.22F, 0.20F, 0.95F * alpha}}};
      for (int i = 0; i < 2; ++i) {
        const float px = cx + (i == 0 ? -28.0F : 12.0F);
        c.rect(px + 4.0F, y + 4.0F, 8.0F, 18.0F, {0.86F, 0.72F, 0.34F, 0.95F * alpha});
        c.shape(px, y + 22.0F, 16.0F, 48.0F, cols[static_cast<std::size_t>(i)], 4.0F, 0.0F, 1.0F);
        c.rect(px + 5.0F, y + 70.0F, 6.0F, 26.0F, {0.22F, 0.23F, 0.26F, 0.95F * alpha});
      }
    }
  }

  std::string header_title_;
  std::vector<Step> steps_;
  std::function<void(const std::vector<Step>&)> on_finish_;
  std::size_t current_{0};
  std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()};
};

} // namespace app
