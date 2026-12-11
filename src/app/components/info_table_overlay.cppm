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
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:info_table_overlay;

import auroreengine;
import glm;
import openxmb.config;
import :component;
import :dialog_chrome;
import :main;
import :text_entry;
import :xmb_presentation;

export namespace app {

// Reusable PS3 2-column information / status / test-result table overlay
// matching 024606 (Connection Status List), 025003 (Connection Test),
// 025614 (Memory Card Info), and 025711-025717 (Game Information).
class info_table_overlay final : public component, public action_receiver {
public:
  struct Row {
    std::string key;
    std::string value;
    bool editable{};
    std::string edit_title;
    std::function<void(std::string)> on_edit;
  };

  explicit info_table_overlay(std::string header_title, std::vector<Row> rows = {})
      : header_title_(std::move(header_title)), rows_(std::move(rows)) {}

  ~info_table_overlay() override {
    if (icon_ready_.valid()) {
      try { icon_ready_.wait(); } catch (...) {}
    }
    if (async_job_.valid()) {
      try { async_job_.wait(); } catch (...) {}
    }
  }

  void set_preview_icon(std::filesystem::path path, int slot_badge = 0) {
    icon_path_ = std::move(path);
    slot_badge_ = slot_badge;
  }
  void set_marquee_note(std::string note) { marquee_note_ = std::move(note); }
  void set_subtitle(std::string subtitle) { subtitle_ = std::move(subtitle); }

  // Runs a background task while displaying the PS3 "Please wait..." + radar
  // spinner screen; worker calls `publish(rows, done)` to update rows live.
  void start_async(std::string waiting_text,
                   std::function<void(std::function<void(std::vector<Row>, bool)>)> task) {
    waiting_text_ = std::move(waiting_text);
    loading_.store(true, std::memory_order_release);
    auto shared_state = state_;
    async_job_ = std::async(std::launch::async, [shared_state, task = std::move(task)]() {
      task([shared_state](std::vector<Row> updated, bool done) {
        std::scoped_lock lk(shared_state->mtx);
        shared_state->pending_rows = std::move(updated);
        shared_state->has_update = true;
        shared_state->done = done;
      });
      std::scoped_lock lk(shared_state->mtx);
      shared_state->done = true;
    });
  }

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  bool staged_entrance() const override { return true; }
  float typography_scale() const override { return 2.5F; }

  result tick(shell* host) override {
    host_ = host;
    if (!icon_path_.empty() && !icon_requested_ && host != nullptr) {
      icon_requested_ = true;
      if (auto* loader = host->resource_loader_ptr()) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(icon_path_, ec) && !ec) {
          try {
            icon_texture_ = std::make_unique<auroreengine::texture>(loader->make_texture());
            icon_ready_ = loader->loadTexture(icon_texture_.get(), icon_path_);
          } catch (...) {
            icon_texture_.reset();
          }
        }
      }
    }
    if (loading_.load(std::memory_order_acquire)) {
      std::scoped_lock lk(state_->mtx);
      if (state_->has_update) {
        rows_ = state_->pending_rows;
        state_->has_update = false;
      }
      if (state_->done) {
        loading_.store(false, std::memory_order_release);
      }
    }
    return result::success;
  }

  result on_action(action a) override {
    switch (a) {
      case action::cancel:
        return result::close | result::back_sound;
      case action::up:
        if (has_editable_rows()) {
          if (focus_index_ == 0) return result::success | result::error_rumble;
          --focus_index_;
          ensure_visible(focus_index_);
          return result::success | result::ok_sound;
        }
        if (scroll_offset_ == 0) return result::success | result::error_rumble;
        --scroll_offset_;
        return result::success | result::ok_sound;
      case action::down: {
        if (rows_.empty()) return result::success;
        if (has_editable_rows()) {
          if (focus_index_ + 1 >= rows_.size()) return result::success | result::error_rumble;
          ++focus_index_;
          ensure_visible(focus_index_);
          return result::success | result::ok_sound;
        }
        const std::size_t cap = visible_capacity();
        if (scroll_offset_ + cap >= rows_.size()) return result::success | result::error_rumble;
        ++scroll_offset_;
        return result::success | result::ok_sound;
      }
      case action::ok:
        if (!loading_.load(std::memory_order_acquire) && host_ && focus_index_ < rows_.size() && rows_[focus_index_].editable) {
          auto idx = focus_index_;
          const std::string title = rows_[idx].edit_title.empty() ? rows_[idx].key : rows_[idx].edit_title;
          host_->emplace_overlay<text_entry_overlay>(
              title, rows_[idx].value,
              [this, idx](std::string new_val) {
                if (idx < rows_.size()) {
                  rows_[idx].value = new_val;
                  if (rows_[idx].on_edit) rows_[idx].on_edit(std::move(new_val));
                }
              },
              std::function<void()>{}, keyboard_context::message);
          return result::success | result::confirm_sound;
        }
        return result::success;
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
    if (!header_title_.empty()) {
      dialog_chrome::header_bar(c, header_title_, content_alpha);
    }

    const bool is_loading = loading_.load(std::memory_order_acquire);
    if (is_loading) {
      dialog_chrome::radar_spinner(c, 1796.0F, 118.0F, 18.0F, xmb_canvas::animation_seconds(), content_alpha);
    }

    if (is_loading && rows_.empty()) {
      dialog_chrome::dialog_shadowed_text(
          c, waiting_text_.empty() ? ::openxmb::localization::shell_locale::translate("Please wait...") : waiting_text_,
          960.0F, 548.0F, 26.0F, content_alpha, 0.0F, true);
    } else {
      const bool has_preview = !icon_path_.empty();
      if (has_preview) {
        const float box_cx = 826.0F;
        const float box_cy = 342.0F;
        const float box_w = 290.0F;
        const float box_h = 166.0F;
        if (icon_texture_ && icon_texture_->loaded.load(std::memory_order_acquire) &&
            icon_texture_->width > 0 && icon_texture_->height > 0) {
          const float iw = static_cast<float>(icon_texture_->width);
          const float ih = static_cast<float>(icon_texture_->height);
          const float fit = std::min(box_w / iw, box_h / ih);
          const float dw = iw * fit;
          const float dh = ih * fit;
          c.image(*icon_texture_, box_cx - dw * 0.5F, box_cy - dh * 0.5F, dw, dh, {1, 1, 1, content_alpha});
        } else {
          // Framed card icon fallback (025614)
          dialog_chrome::edge_glow(c, box_cx - 86.0F, box_cy - 86.0F, 172.0F, 172.0F,
                                   0.40F, 0.08F, 2.0F, 1.0F, content_alpha);
        }
        if (slot_badge_ > 0) {
          c.shape(box_cx - 64.0F, box_cy - 34.0F, 34.0F, 34.0F, {0.92F, 0.92F, 0.94F, content_alpha}, 17.0F, 0.0F, 1.0F);
          dialog_chrome::dialog_shadowed_text(c, std::to_string(slot_badge_), box_cx - 47.0F, box_cy - 9.0F,
                                              20.0F, content_alpha, 0.0F, true);
        }
      }

      if (!subtitle_.empty()) {
        dialog_chrome::dialog_shadowed_text(c, subtitle_, 960.0F, 260.0F, 24.0F, content_alpha * 0.92F, 0.0F, true);
      }

      const float ui = config::CONFIG.textScale;
      const float row_size = 24.0F;
      const float row_pitch = 42.0F * ui;
      const std::size_t cap = visible_capacity();
      const std::size_t max_off = rows_.size() > cap ? (rows_.size() - cap) : 0;
      scroll_offset_ = std::min(scroll_offset_, max_off);

      const float list_top = has_preview ? 496.0F : (!subtitle_.empty() ? 320.0F : 300.0F);
      const float key_right_x = has_preview ? 802.0F : 934.0F;
      const float val_left_x = key_right_x + 36.0F;
      const float pixels = row_size * c.scale * ui;

      // Left-side PS3 vertical scrollbar when rows overflow (025711-025717)
      if (rows_.size() > cap) {
        const float sb_h = static_cast<float>(cap) * row_pitch - 12.0F;
        const float off_frac = max_off > 0 ? static_cast<float>(scroll_offset_) / static_cast<float>(max_off) : 0.0F;
        const float thumb_frac = static_cast<float>(cap) / static_cast<float>(rows_.size());
        dialog_chrome::vertical_scrollbar(
            c, 206.0F, list_top - 22.0F, sb_h, off_frac, thumb_frac,
            scroll_offset_ > 0, scroll_offset_ + cap < rows_.size(), content_alpha);
      }

      for (std::size_t i = 0; i < cap && scroll_offset_ + i < rows_.size(); ++i) {
        const std::size_t idx = scroll_offset_ + i;
        const auto& row = rows_[idx];
        const float y = list_top + static_cast<float>(i) * row_pitch;
        const float kw = renderer.text_width_pixels(row.key, pixels) / c.scale;
        dialog_chrome::dialog_shadowed_text(c, row.key, key_right_x - kw, y, row_size, content_alpha * 0.92F, 0.0F, false);

        const bool is_edit_focused = row.editable && idx == focus_index_;
        if (row.editable) {
          const float vw = std::max(26.0F, renderer.text_width_pixels(row.value.empty() ? "-" : row.value, pixels) / c.scale + 16.0F);
          dialog_chrome::text_box(c, val_left_x - 8.0F, y - 24.0F * ui, vw, 32.0F * ui,
                                  {.focus = is_edit_focused ? 1.0F : 0.15F, .pressed = 0.0F, .alpha = content_alpha});
        }
        dialog_chrome::dialog_shadowed_text(
            c, row.value.empty() ? "-" : row.value, val_left_x, y, row_size,
            content_alpha * (is_edit_focused ? 1.0F : 0.94F),
            is_edit_focused ? (0.4F + 0.4F * dialog_chrome::focus_breath()) : 0.0F, false);
      }

      if (!marquee_note_.empty()) {
        dialog_chrome::marquee_line(c, renderer, marquee_note_, dialog_chrome::divider_bottom_y - 16.0F,
                                    xmb_canvas::animation_seconds(), content_alpha);
      }
    }

    if (host) {
      const bool can_edit = !is_loading && focus_index_ < rows_.size() && rows_[focus_index_].editable;
      host->render_message_footer(
          renderer,
          std::array{std::pair{can_edit ? action::ok : action::none, "Edit"},
                     std::pair{action::cancel, "Back"}},
          footer_alpha);
    }
  }

private:
  struct AsyncState {
    std::mutex mtx;
    std::vector<Row> pending_rows;
    bool has_update{};
    bool done{};
  };

  [[nodiscard]] bool has_editable_rows() const {
    return std::any_of(rows_.begin(), rows_.end(), [](const Row& r) { return r.editable; });
  }

  [[nodiscard]] std::size_t visible_capacity() const {
    return !icon_path_.empty() ? 8U : 13U;
  }

  void ensure_visible(std::size_t idx) {
    const std::size_t cap = visible_capacity();
    if (idx < scroll_offset_) scroll_offset_ = idx;
    else if (idx >= scroll_offset_ + cap) scroll_offset_ = idx - cap + 1;
  }

  std::string header_title_;
  std::string subtitle_;
  std::string marquee_note_;
  std::string waiting_text_;
  std::vector<Row> rows_;
  std::filesystem::path icon_path_;
  int slot_badge_{0};
  std::unique_ptr<auroreengine::texture> icon_texture_;
  std::future<void> icon_ready_;
  bool icon_requested_{false};

  std::shared_ptr<AsyncState> state_{std::make_shared<AsyncState>()};
  std::atomic<bool> loading_{false};
  std::future<void> async_job_;

  std::size_t scroll_offset_{0};
  std::size_t focus_index_{0};
  shell* host_{nullptr};
  std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()};
};

} // namespace app
