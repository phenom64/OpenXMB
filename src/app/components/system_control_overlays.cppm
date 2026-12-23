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
#include "openxmb/integrations/system_controls.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:system_control_overlays;

import auroreengine;
import glm;
import openxmb.config;
import :choice_overlay;
import :component;
import :dialog_chrome;
import :info_table_overlay;
import :main;
import :message_overlay;
import :setup_controls;
import :text_entry;
import :wizard_overlay;
import :xmb_presentation;

export namespace app {

// ---------------------------------------------------------------------------
// 1. Audio Device Settings (025143)
//    31-segment live input VU meter + Microphone Level + Input Device +
//    Output Device (incl. BT headsets) + Master Volume + beveled OK button.
// ---------------------------------------------------------------------------
class audio_device_overlay final : public component, public action_receiver {
public:
  audio_device_overlay() {
    state_ = openxmb::integrations::query_system_audio();
    mic_level_ = std::clamp(static_cast<int>(std::lround(state_.mic_volume * 4.0F)) + 1, 1, 5);
    master_pct_ = std::clamp(static_cast<int>(std::lround(state_.master_volume * 100.0F)), 0, 100);
    muted_ = state_.muted;
    input_idx_ = 0; // 0 = Do Not Use
    for (std::size_t i = 0; i < state_.inputs.size(); ++i) {
      if (state_.inputs[i].is_default) { input_idx_ = i + 1; break; }
    }
    output_idx_ = 0; // 0 = System Default Device
    for (std::size_t i = 0; i < state_.outputs.size(); ++i) {
      if (state_.outputs[i].is_default) { output_idx_ = i + 1; break; }
    }
  }

  ~audio_device_overlay() override {
    if (peak_job_.valid()) {
      try { peak_job_.wait(); } catch (...) {}
    }
  }

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  bool staged_entrance() const override { return true; }
  float typography_scale() const override { return 2.5F; }

  result tick(shell* host) override {
    host_ = host;
    if (!icons_loaded_ && host != nullptr) {
      icons_loaded_ = true;
      if (auto* loader = host->resource_loader_ptr()) icons_.load(*loader, "../setup/bar_device");
    }
    const auto now = std::chrono::steady_clock::now();
    if (peak_job_.valid() && peak_job_.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
      try { target_peak_ = peak_job_.get(); } catch (...) { target_peak_ = 0.0F; }
    }
    if (!peak_job_.valid() && input_idx_ > 0 && now - last_peak_poll_ > std::chrono::milliseconds(60)) {
      last_peak_poll_ = now;
      peak_job_ = std::async(std::launch::async, [] { return openxmb::integrations::sample_audio_input_peak(); });
    }
    if (input_idx_ == 0) target_peak_ = 0.0F;
    smoothed_peak_ = smoothed_peak_ * 0.72F + target_peak_ * 0.28F;
    return result::success;
  }

  result on_action(action a) override {
    switch (a) {
      case action::cancel:
        return result::close | result::back_sound;
      case action::up:
        if (focus_ == 0) return result::success | result::error_rumble;
        --focus_;
        return result::success | result::ok_sound;
      case action::down:
        if (focus_ >= 4) return result::success | result::error_rumble;
        ++focus_;
        return result::success | result::ok_sound;
      case action::left:
      case action::right: {
        const int delta = (a == action::right) ? 1 : -1;
        if (focus_ == 0) {
          mic_level_ = std::clamp(mic_level_ + delta, 1, 5);
          static_cast<void>(openxmb::integrations::set_system_mic_volume(static_cast<float>(mic_level_ - 1) / 4.0F));
          return result::success | result::ok_sound;
        }
        if (focus_ == 1) {
          const std::size_t n = state_.inputs.size() + 1;
          input_idx_ = (input_idx_ + n + static_cast<std::size_t>(delta > 0 ? 1 : -1)) % n;
          if (input_idx_ > 0) static_cast<void>(openxmb::integrations::set_system_audio_input(state_.inputs[input_idx_ - 1].id));
          return result::success | result::ok_sound;
        }
        if (focus_ == 2) {
          const std::size_t n = state_.outputs.size() + 1;
          output_idx_ = (output_idx_ + n + static_cast<std::size_t>(delta > 0 ? 1 : -1)) % n;
          if (output_idx_ > 0) {
            const auto& ep = state_.outputs[output_idx_ - 1];
            static_cast<void>(openxmb::integrations::set_system_audio_output(ep.id));
            if (host_) host_->set_audio_device(ep.name);
          } else if (host_) {
            host_->set_audio_device("");
          }
          return result::success | result::ok_sound;
        }
        if (focus_ == 3) {
          master_pct_ = std::clamp(master_pct_ + delta * 5, 0, 100);
          muted_ = (master_pct_ == 0);
          static_cast<void>(openxmb::integrations::set_system_master_volume(static_cast<float>(master_pct_) / 100.0F));
          static_cast<void>(openxmb::integrations::set_system_master_mute(muted_));
          return result::success | result::ok_sound;
        }
        return result::success;
      }
      case action::ok:
        if (focus_ == 3) {
          muted_ = !muted_;
          static_cast<void>(openxmb::integrations::set_system_master_mute(muted_));
          return result::success | result::confirm_sound;
        }
        if (focus_ == 4) {
          return result::close | result::confirm_sound;
        }
        // Pressing OK on Input/Output opens a choice list for quick selection
        if (focus_ == 1 && host_) {
          std::vector<std::string> opts{"Do Not Use"};
          for (const auto& ep : state_.inputs) opts.push_back(ep.name);
          host_->emplace_overlay<choice_overlay>(std::move(opts), static_cast<unsigned>(input_idx_),
              [this](unsigned idx) {
                input_idx_ = idx;
                if (idx > 0 && idx - 1 < state_.inputs.size()) {
                  static_cast<void>(openxmb::integrations::set_system_audio_input(state_.inputs[idx - 1].id));
                }
              });
          return result::success | result::ok_sound;
        }
        if (focus_ == 2 && host_) {
          std::vector<std::string> opts{"System Default Device"};
          for (const auto& ep : state_.outputs) {
            opts.push_back(ep.is_bluetooth ? (ep.name + " [Bluetooth]") : ep.name);
          }
          host_->emplace_overlay<choice_overlay>(std::move(opts), static_cast<unsigned>(output_idx_),
              [this](unsigned idx) {
                output_idx_ = idx;
                if (idx > 0 && idx - 1 < state_.outputs.size()) {
                  const auto& ep = state_.outputs[idx - 1];
                  static_cast<void>(openxmb::integrations::set_system_audio_output(ep.id));
                  if (host_) host_->set_audio_device(ep.name);
                } else if (host_) {
                  host_->set_audio_device("");
                }
              });
          return result::success | result::ok_sound;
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
    c.rect(0, 0, 1920, 1080, {0, 0, 0, dialog_chrome::shade_alpha(dialog_chrome::message_shade) * footer_alpha});
    dialog_chrome::divider_frame(c, divider_alpha);
    icons_.box(c, "../setup/bar_device", 110.0F, 150.0F, 46.0F, 46.0F, content_alpha);
    dialog_chrome::dialog_shadowed_text(c, ::openxmb::localization::shell_locale::translate("Audio Device Settings"),
                                        168.0F, 188.0F, 26.0F, content_alpha * 0.96F, 0.0F, false);

    // 31-segment vertical-pill live input level meter (025143)
    dialog_chrome::level_meter(c, 960.0F, 344.0F, 31, smoothed_peak_, content_alpha);

    const float ui = config::CONFIG.textScale;
    const float pixels = 24.0F * c.scale * ui;
    const std::string in_label = input_idx_ == 0 ? "Do Not Use" : state_.inputs[input_idx_ - 1].name;
    const std::string out_label = output_idx_ == 0 ? "System Default Device"
        : (state_.outputs[output_idx_ - 1].is_bluetooth
               ? (state_.outputs[output_idx_ - 1].name + " [BT]")
               : state_.outputs[output_idx_ - 1].name);
    const std::string vol_label = muted_ ? "Muted" : (std::to_string(master_pct_) + "%");

    const std::array<std::pair<std::string, std::string>, 4> rows{{
        {"Microphone Level", std::to_string(mic_level_)},
        {"Input Device", in_label},
        {"Output Device", out_label},
        {"Master Volume", vol_label},
    }};

    const float key_right = 936.0F;
    const float val_left = 976.0F;
    const float row_top = 472.0F;
    const float pitch = 56.0F * ui;

    for (std::size_t i = 0; i < rows.size(); ++i) {
      const float y = row_top + static_cast<float>(i) * pitch;
      const float kw = renderer.text_width_pixels(rows[i].first, pixels) / c.scale;
      const bool row_disabled = (i == 0 && input_idx_ == 0);
      dialog_chrome::dialog_shadowed_text(c, rows[i].first, key_right - kw, y, 24.0F,
                                          content_alpha * (row_disabled ? 0.56F : 0.92F), 0.0F, false);
      setup_controls::selectable_text(c, rows[i].second, val_left, y, 24.0F,
                                      focus_ == i, content_alpha, false, false, row_disabled);
    }

    // Beveled silver OK push button below the form (025143)
    const float ok_w = dialog_chrome::push_button_width(renderer, c, "OK");
    dialog_chrome::push_button(c, renderer, 960.0F - ok_w * 0.5F, row_top + 4.0F * pitch + 24.0F, ok_w, "OK",
                               {.focus = focus_ == 4 ? 1.0F : 0.0F, .pressed = 0.0F, .alpha = content_alpha});

    if (!state_.supported && !state_.status_message.empty()) {
      dialog_chrome::bottom_hint(c, state_.status_message, content_alpha);
    } else {
      dialog_chrome::bottom_hint(c, "Use Left/Right to adjust levels or switch devices. Press Enter on Master Volume to mute.", content_alpha);
    }

    if (host) {
      host->render_message_footer(
          renderer,
          std::array{std::pair{action::ok, focus_ == 4 ? "Enter" : "Select"},
                     std::pair{action::cancel, "Back"}},
          footer_alpha);
    }
  }

private:
  openxmb::integrations::SystemAudioState state_{};
  int mic_level_{3};
  int master_pct_{100};
  bool muted_{false};
  std::size_t input_idx_{0};
  std::size_t output_idx_{0};
  std::size_t focus_{0}; // 0..3 rows, 4 = OK button
  float target_peak_{0.0F};
  float smoothed_peak_{0.0F};
  std::chrono::steady_clock::time_point last_peak_poll_{};
  std::future<float> peak_job_;
  shell* host_{nullptr};
  media_icons icons_;
  bool icons_loaded_{false};
  std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()};
};

// ---------------------------------------------------------------------------
// 2. Manage Bluetooth Devices (025117..025131)
//    Native paired list, empty-state confirmation, pairing prep ("Start
//    Scanning"), and live "Scanning... Please wait." with top-right radar
//    spinner. Zero OS Settings popouts.
// ---------------------------------------------------------------------------
class bluetooth_devices_overlay final : public component, public action_receiver {
public:
  enum class Stage { loading_paired, unavailable, empty_prompt, paired_list, scan_prep, scanning, scan_results };

  bluetooth_devices_overlay() { start_load_paired(); }

  ~bluetooth_devices_overlay() override {
    if (worker_.valid()) {
      try { worker_.wait(); } catch (...) {}
    }
  }

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  bool staged_entrance() const override { return true; }
  float typography_scale() const override { return 2.5F; }

  result tick(shell* host) override {
    host_ = host;
    if (!icons_loaded_ && host != nullptr) {
      icons_loaded_ = true;
      if (auto* loader = host->resource_loader_ptr()) icons_.load(*loader, "../setup/bar_device");
    }
    if (worker_.valid() && worker_.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
      try {
        auto result_pack = worker_.get();
        bt_state_ = result_pack.state;
        devices_ = std::move(result_pack.devices);
        error_msg_ = std::move(result_pack.error);
        if (stage_ == Stage::loading_paired) {
          if (!bt_state_.supported) stage_ = Stage::unavailable;
          else if (devices_.empty()) { stage_ = Stage::empty_prompt; empty_choice_ = 0; }
          else { stage_ = Stage::paired_list; selected_ = 0; }
        } else if (stage_ == Stage::scanning) {
          stage_ = Stage::scan_results;
          selected_ = 0;
        }
      } catch (...) {
        stage_ = Stage::unavailable;
        error_msg_ = "Bluetooth query failed.";
      }
    }
    return result::success;
  }

  result on_action(action a) override {
    if (a == action::cancel) {
      if (stage_ == Stage::scan_prep || stage_ == Stage::scan_results) {
        if (!devices_.empty()) { stage_ = Stage::paired_list; selected_ = 0; return result::success | result::back_sound; }
      }
      return result::close | result::back_sound;
    }
    if (stage_ == Stage::loading_paired || stage_ == Stage::scanning) return result::success;
    if (stage_ == Stage::unavailable) {
      return a == action::ok ? (result::close | result::confirm_sound) : result::success;
    }
    if (stage_ == Stage::empty_prompt) {
      if (a == action::left || a == action::right) {
        empty_choice_ = 1 - empty_choice_;
        return result::success | result::ok_sound;
      }
      if (a == action::ok) {
        if (empty_choice_ == 0) { stage_ = Stage::scan_prep; return result::success | result::confirm_sound; }
        return result::close | result::back_sound;
      }
      return result::success;
    }
    if (stage_ == Stage::scan_prep) {
      if (a == action::ok) {
        start_scan();
        return result::success | result::confirm_sound;
      }
      return result::success;
    }
    // paired_list or scan_results
    const std::size_t total = devices_.size() + (stage_ == Stage::paired_list ? 1U : 0U);
    if (a == action::up) {
      if (selected_ == 0) return result::success | result::error_rumble;
      --selected_;
      return result::success | result::ok_sound;
    }
    if (a == action::down) {
      if (selected_ + 1 >= total) return result::success | result::error_rumble;
      ++selected_;
      return result::success | result::ok_sound;
    }
    if (a == action::ok && host_) {
      if (stage_ == Stage::paired_list && selected_ == devices_.size()) {
        stage_ = Stage::scan_prep;
        return result::success | result::ok_sound;
      }
      if (selected_ < devices_.size()) {
        const auto dev = devices_[selected_];
        std::vector<std::string> acts{dev.connected ? "Disconnect" : "Connect"};
        if (dev.paired) acts.push_back("Delete");
        host_->emplace_overlay<choice_overlay>(std::move(acts), 0u, [this, dev](unsigned idx) {
          if (idx == 0) {
            const auto r = dev.connected
                ? openxmb::integrations::disconnect_bluetooth_device(dev.address)
                : openxmb::integrations::connect_bluetooth_device(dev.address);
            if (host_) {
              host_->emplace_overlay<message_overlay>("Manage Bluetooth® Devices", r.message,
                                                      std::vector<std::string>{"OK"});
            }
            start_load_paired();
          } else if (idx == 1 && host_) {
            auto* dlg = host_->emplace_overlay<message_overlay>(
                "Delete", "The Bluetooth® device registration will be deleted.\nAre you sure you want to continue?",
                std::vector<std::string>{"Yes", "No"},
                [this, dev](unsigned cidx) {
                  if (cidx != 0) return;
                  const auto r = openxmb::integrations::unpair_bluetooth_device(dev.address);
                  if (host_ && !r) {
                    host_->emplace_overlay<message_overlay>("Manage Bluetooth® Devices", r.message,
                                                            std::vector<std::string>{"OK"});
                  }
                  start_load_paired();
                });
            dlg->set_two_column_target({}, dev.name);
          }
        });
        return result::success | result::ok_sound;
      }
    }
    return result::success;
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
    c.rect(0, 0, 1920, 1080, {0, 0, 0, dialog_chrome::shade_alpha(dialog_chrome::message_shade) * footer_alpha});
    dialog_chrome::divider_frame(c, divider_alpha);
    icons_.box(c, "../setup/bar_device", 110.0F, 150.0F, 46.0F, 46.0F, content_alpha);
    dialog_chrome::dialog_shadowed_text(c, "Manage Bluetooth® Devices", 168.0F, 188.0F, 26.0F, content_alpha * 0.96F, 0.0F, false);

    const float ui = config::CONFIG.textScale;

    if (stage_ == Stage::loading_paired || stage_ == Stage::scanning) {
      dialog_chrome::radar_spinner(c, 1796.0F, 118.0F, 18.0F, xmb_canvas::animation_seconds(), content_alpha);
      dialog_chrome::dialog_shadowed_text(c, stage_ == Stage::scanning ? "Scanning..." : "Checking Bluetooth® devices...",
                                          960.0F, 524.0F, 26.0F, content_alpha, 0.0F, true);
      dialog_chrome::dialog_shadowed_text(c, "Please wait.", 960.0F, 566.0F, 26.0F, content_alpha, 0.0F, true);
    } else if (stage_ == Stage::unavailable) {
      dialog_chrome::dialog_shadowed_text(
          c, bt_state_.status_message.empty() ? "Bluetooth® is unavailable on this system." : bt_state_.status_message,
          960.0F, 520.0F, 25.0F, content_alpha, 0.0F, true);
      dialog_chrome::text_choice_row(c, renderer, 960.0F, 600.0F, std::array<std::string_view, 1>{"OK"}, 0, 0.0F, content_alpha);
    } else if (stage_ == Stage::empty_prompt) {
      dialog_chrome::dialog_shadowed_text(c, "There are no Bluetooth® devices registered.", 960.0F, 480.0F, 25.0F, content_alpha, 0.0F, true);
      dialog_chrome::dialog_shadowed_text(c, "Do you want to register a device?", 960.0F, 518.0F, 25.0F, content_alpha, 0.0F, true);
      dialog_chrome::text_choice_row(c, renderer, 960.0F, 602.0F, std::array<std::string_view, 2>{"Yes", "No"}, empty_choice_, 0.0F, content_alpha);
    } else if (stage_ == Stage::scan_prep) {
      dialog_chrome::dialog_shadowed_text(c, "To register (pair), you will need to prepare the Bluetooth® device.",
                                          364.0F, 332.0F, 25.0F, content_alpha, 0.0F, false);
      dialog_chrome::dialog_shadowed_text(c, "For information on preparing the device, refer to the instructions supplied with the Bluetooth® device.",
                                          364.0F, 372.0F, 25.0F, content_alpha, 0.0F, false);
      setup_controls::selectable_text(c, "Start Scanning", 960.0F, 540.0F, 25.0F, true, content_alpha, true, true, false);
    } else {
      const std::size_t total = devices_.size() + (stage_ == Stage::paired_list ? 1U : 0U);
      if (total == 0) {
        dialog_chrome::dialog_shadowed_text(c, "No Bluetooth® devices were found nearby.", 960.0F, 540.0F, 25.0F, content_alpha, 0.0F, true);
      } else {
        const float start_y = 330.0F;
        const float pitch = 48.0F * ui;
        const std::size_t cap_rows = 10;
        const std::size_t target_scroll = selected_ >= cap_rows ? (selected_ - cap_rows + 1) : 0;
        const float blend = 1.0F - std::exp(-16.0F * dt);
        visual_scroll_ += (static_cast<float>(target_scroll) - visual_scroll_) * blend;
        if (std::abs(static_cast<float>(target_scroll) - visual_scroll_) < 0.002F) visual_scroll_ = static_cast<float>(target_scroll);

        if (total > cap_rows) {
          setup_controls::scrollbar_smooth(
              c, 340.0F, start_y - 22.0F, static_cast<float>(cap_rows) * pitch - 10.0F,
              total, cap_rows, visual_scroll_, content_alpha);
        }
        renderer.set_clip(
            (c.ox + 360.0F * c.scale) / static_cast<float>(renderer.frame_size.width),
            (c.oy + (start_y - 32.0F * ui) * c.scale) / static_cast<float>(renderer.frame_size.height),
            (1220.0F * c.scale) / static_cast<float>(renderer.frame_size.width),
            ((static_cast<float>(cap_rows) * pitch + 16.0F * ui) * c.scale) / static_cast<float>(renderer.frame_size.height));
        for (std::size_t idx = 0; idx < total; ++idx) {
          const float rel = static_cast<float>(idx) - visual_scroll_;
          if (rel < -1.1F || rel > static_cast<float>(cap_rows) + 0.3F) continue;
          float edge_fade = 1.0F;
          if (rel < 0.0F) edge_fade = std::clamp(1.0F + rel, 0.0F, 1.0F);
          else if (rel > static_cast<float>(cap_rows) - 1.0F) edge_fade = std::clamp(static_cast<float>(cap_rows) - rel, 0.0F, 1.0F);
          const float y = start_y + rel * pitch;
          const bool focused = (idx == selected_);
          std::string left, right;
          if (idx < devices_.size()) {
            const auto& d = devices_[idx];
            left = d.name;
            right = d.connected ? "Connected" : (d.paired ? "Paired" : "Discovered");
            if (!d.category.empty()) right += " · " + d.category;
            if (d.battery_percent >= 0) right += " (" + std::to_string(d.battery_percent) + "%)";
          } else {
            left = "Register New Device";
            right = "Scan";
          }
          setup_controls::selectable_text(c, left, 420.0F, y, 24.0F, focused, content_alpha * edge_fade, false, false, false);
          const float rw = renderer.text_width_pixels(right, 20.0F * c.scale * ui) / c.scale;
          dialog_chrome::dialog_shadowed_text(c, right, 1520.0F - rw, y, 20.0F, content_alpha * edge_fade * (focused ? 0.94F : 0.68F), 0.0F, false);
        }
        renderer.reset_clip();
      }
      if (!bt_state_.adapter_name.empty()) {
        dialog_chrome::bottom_hint(c, "Adapter: " + bt_state_.adapter_name, content_alpha);
      }
    }

    if (host) {
      const bool busy = (stage_ == Stage::loading_paired || stage_ == Stage::scanning);
      host->render_message_footer(
          renderer,
          std::array{std::pair{busy ? action::none : action::ok, "Enter"},
                     std::pair{action::cancel, stage_ == Stage::scan_prep || busy ? "Cancel" : "Back"}},
          footer_alpha);
    }
  }

private:
  struct WorkerResult {
    openxmb::integrations::BluetoothState state;
    std::vector<openxmb::integrations::BluetoothDevice> devices;
    std::string error;
  };

  void start_load_paired() {
    stage_ = Stage::loading_paired;
    worker_ = std::async(std::launch::async, []() -> WorkerResult {
      WorkerResult r;
      r.state = openxmb::integrations::query_bluetooth_state();
      if (r.state.supported) r.devices = openxmb::integrations::list_bluetooth_devices(&r.error);
      return r;
    });
  }

  void start_scan() {
    stage_ = Stage::scanning;
    worker_ = std::async(std::launch::async, []() -> WorkerResult {
      WorkerResult r;
      r.state = openxmb::integrations::query_bluetooth_state();
      if (r.state.supported) r.devices = openxmb::integrations::scan_bluetooth_devices(&r.error);
      return r;
    });
  }

  Stage stage_{Stage::loading_paired};
  openxmb::integrations::BluetoothState bt_state_{};
  std::vector<openxmb::integrations::BluetoothDevice> devices_;
  std::string error_msg_;
  std::size_t selected_{0};
  float visual_scroll_{0.0F};
  std::size_t empty_choice_{0};
  std::future<WorkerResult> worker_;
  shell* host_{nullptr};
  media_icons icons_;
  bool icons_loaded_{false};
  std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()};
  std::chrono::steady_clock::time_point last_render_{};
};

// ---------------------------------------------------------------------------
// 3. Internet Connection Settings / Native Wi-Fi Wizard (024618..024914)
// ---------------------------------------------------------------------------
class wifi_setup_overlay final : public component, public action_receiver {
public:
  enum class Stage { intro, method, connection_type, wlan_mode, scanning, ssid_list, security, connecting };

  wifi_setup_overlay() = default;
  ~wifi_setup_overlay() override {
    if (scan_job_.valid()) {
      try { scan_job_.wait(); } catch (...) {}
    }
    if (connect_job_.valid()) {
      try { connect_job_.wait(); } catch (...) {}
    }
  }

  bool is_opaque() const override { return true; }
  bool do_fade_in() const override { return true; }
  bool do_fade_out() const override { return true; }
  bool staged_entrance() const override { return true; }
  float typography_scale() const override { return 2.5F; }

  result tick(shell* host) override {
    host_ = host;
    if (!icons_loaded_ && host != nullptr) {
      icons_loaded_ = true;
      if (auto* loader = host->resource_loader_ptr()) {
        icons_.load(*loader, "../setup/bar_network");
        icons_.load(*loader, "../setup/lan_cable");
      }
    }
    if (stage_ == Stage::scanning && scan_job_.valid() &&
        scan_job_.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
      try {
        auto pack = scan_job_.get();
        networks_ = std::move(pack.first);
        scan_error_ = std::move(pack.second);
      } catch (...) {
        scan_error_ = "Wi-Fi scan failed.";
      }
      selected_ = 0;
      stage_ = Stage::ssid_list;
    }
    if (stage_ == Stage::connecting && connect_job_.valid() &&
        connect_job_.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
      openxmb::integrations::SystemControlResult res{};
      try { res = connect_job_.get(); } catch (...) { res = {false, false, "Connection request failed."}; }
      if (host_) {
        host_->emplace_overlay<message_overlay>("Internet Connection Settings", res.message,
                                                std::vector<std::string>{"OK"});
      }
      return result::close | (res ? result::confirm_sound : result::error_rumble);
    }
    return result::success;
  }

  result on_action(action a) override {
    if (a == action::cancel) return result::close | result::back_sound;
    if (stage_ == Stage::scanning || stage_ == Stage::connecting) return result::success;
    if (a == action::left) {
      if (stage_ == Stage::connection_type) { stage_ = Stage::method; selected_ = 0; return result::success | result::back_sound; }
      if (stage_ == Stage::wlan_mode) { stage_ = Stage::connection_type; selected_ = 1; return result::success | result::back_sound; }
      if (stage_ == Stage::ssid_list) { stage_ = Stage::wlan_mode; selected_ = 0; return result::success | result::back_sound; }
      if (stage_ == Stage::security) { stage_ = Stage::wlan_mode; selected_ = 1; return result::success | result::back_sound; }
      return result::success;
    }

    const std::size_t count = current_choice_count();
    if (a == action::up && count > 0) {
      if (selected_ == 0) return result::success | result::error_rumble;
      --selected_;
      return result::success | result::ok_sound;
    }
    if (a == action::down && count > 0) {
      if (selected_ + 1 >= count) return result::success | result::error_rumble;
      ++selected_;
      return result::success | result::ok_sound;
    }
    if (a == action::ok || a == action::right) {
      return advance();
    }
    return result::success;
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
    c.rect(0, 0, 1920, 1080, {0, 0, 0, dialog_chrome::shade_alpha(dialog_chrome::message_shade) * footer_alpha});
    dialog_chrome::divider_frame(c, divider_alpha);
    icons_.box(c, "../setup/bar_network", 110.0F, 150.0F, 46.0F, 46.0F, content_alpha);
    dialog_chrome::dialog_shadowed_text(c, "Internet Connection Settings", 168.0F, 188.0F, 26.0F, content_alpha * 0.96F, 0.0F, false);

    const float ui = config::CONFIG.textScale;

    if (stage_ == Stage::intro) {
      dialog_chrome::dialog_shadowed_text(c, "Adjust settings for connection to the Internet.", 526.0F, 488.0F, 25.0F, content_alpha, 0.0F, false);
      dialog_chrome::dialog_shadowed_text(c, "If making a wired connection, you must have an Ethernet cable connected.", 526.0F, 526.0F, 25.0F, content_alpha, 0.0F, false);
      dialog_chrome::text_choice_row(c, renderer, 960.0F, 610.0F, std::array<std::string_view, 1>{"OK"}, 0, 0.0F, content_alpha);
    } else if (stage_ == Stage::scanning || stage_ == Stage::connecting) {
      dialog_chrome::radar_spinner(c, 1796.0F, 118.0F, 18.0F, xmb_canvas::animation_seconds(), content_alpha);
      dialog_chrome::dialog_shadowed_text(c, stage_ == Stage::scanning ? "Scanning for access points..." : ("Connecting to " + chosen_ssid_ + "..."),
                                          960.0F, 524.0F, 26.0F, content_alpha, 0.0F, true);
      dialog_chrome::dialog_shadowed_text(c, "Please wait.", 960.0F, 566.0F, 26.0F, content_alpha, 0.0F, true);
    } else if (stage_ == Stage::ssid_list) {
      setup_controls::page_arrow(c, true, content_alpha);
      if (!networks_.empty()) setup_controls::page_arrow(c, false, content_alpha);
      dialog_chrome::dialog_shadowed_text(c, "Select an access point.", 960.0F, 304.0F, 25.0F, content_alpha, 0.0F, true);
      if (networks_.empty()) {
        dialog_chrome::dialog_shadowed_text(c, scan_error_.empty() ? "No wireless access points were found." : scan_error_,
                                            960.0F, 540.0F, 24.0F, content_alpha, 0.0F, true);
      } else {
        const float start_y = 374.0F;
        const float pitch = 44.0F * ui;
        const std::size_t cap_rows = 10;
        const std::size_t target_scroll = selected_ >= cap_rows ? (selected_ - cap_rows + 1) : 0;
        const float blend = 1.0F - std::exp(-16.0F * dt);
        visual_scroll_ += (static_cast<float>(target_scroll) - visual_scroll_) * blend;
        if (std::abs(static_cast<float>(target_scroll) - visual_scroll_) < 0.002F) visual_scroll_ = static_cast<float>(target_scroll);

        if (networks_.size() > cap_rows) {
          setup_controls::scrollbar_smooth(
              c, 340.0F, start_y - 20.0F, static_cast<float>(cap_rows) * pitch - 8.0F,
              networks_.size(), cap_rows, visual_scroll_, content_alpha);
        }
        renderer.set_clip(
            (c.ox + 360.0F * c.scale) / static_cast<float>(renderer.frame_size.width),
            (c.oy + (start_y - 30.0F * ui) * c.scale) / static_cast<float>(renderer.frame_size.height),
            (1220.0F * c.scale) / static_cast<float>(renderer.frame_size.width),
            ((static_cast<float>(cap_rows) * pitch + 16.0F * ui) * c.scale) / static_cast<float>(renderer.frame_size.height));
        for (std::size_t idx = 0; idx < networks_.size(); ++idx) {
          const float rel = static_cast<float>(idx) - visual_scroll_;
          if (rel < -1.1F || rel > static_cast<float>(cap_rows) + 0.3F) continue;
          float edge_fade = 1.0F;
          if (rel < 0.0F) edge_fade = std::clamp(1.0F + rel, 0.0F, 1.0F);
          else if (rel > static_cast<float>(cap_rows) - 1.0F) edge_fade = std::clamp(static_cast<float>(cap_rows) - rel, 0.0F, 1.0F);
          const auto& n = networks_[idx];
          const float y = start_y + rel * pitch;
          const bool focused = (idx == selected_);
          const std::string title = n.connected ? (n.ssid + "  [Connected]") : n.ssid;
          const std::string meta = n.security + "   " + std::to_string(n.signal_percent) + "%";
          setup_controls::selectable_text(c, title, 420.0F, y, 24.0F, focused, content_alpha * edge_fade, false, false, false);
          const float rw = renderer.text_width_pixels(meta, 20.0F * c.scale * ui) / c.scale;
          dialog_chrome::dialog_shadowed_text(c, meta, 1520.0F - rw, y, 20.0F, content_alpha * edge_fade * (focused ? 0.94F : 0.70F), 0.0F, false);
        }
        renderer.reset_clip();
      }
      dialog_chrome::bottom_hint(c, "Press Enter to connect or forget a saved network. Press Left to go back.", content_alpha);
    } else {
      if (stage_ != Stage::method) setup_controls::page_arrow(c, true, content_alpha);
      setup_controls::page_arrow(c, false, content_alpha);
      const auto prompt = current_prompt();
      const auto opts = current_options();
      dialog_chrome::dialog_shadowed_text(c, prompt, 960.0F, 336.0F, 26.0F, content_alpha, 0.0F, true);
      const float pitch = 44.0F * ui;
      for (std::size_t i = 0; i < opts.size(); ++i) {
        const float y = 516.0F + static_cast<float>(i) * pitch;
        setup_controls::selectable_text(c, opts[i], 856.0F, y, 25.0F, i == selected_, content_alpha, false, true, false);
      }
      if (stage_ == Stage::connection_type && selected_ == 0) {
        icons_.box(c, "../setup/lan_cable", 960.0F - 151.0F, 680.0F, 302.0F, 34.0F, content_alpha);
      }
      const auto hint = current_hint();
      if (!hint.empty()) dialog_chrome::bottom_hint(c, hint, content_alpha);
    }

    if (host) {
      const bool busy = (stage_ == Stage::scanning || stage_ == Stage::connecting);
      host->render_message_footer(
          renderer,
          std::array{std::pair{busy ? action::none : action::ok, "Enter"},
                     std::pair{action::cancel, stage_ == Stage::intro ? "Back" : "Cancel"}},
          footer_alpha);
    }
  }

private:
  std::size_t current_choice_count() const {
    if (stage_ == Stage::ssid_list) return networks_.size();
    return current_options().size();
  }

  std::string_view current_prompt() const {
    switch (stage_) {
      case Stage::method: return "Select a setting method.";
      case Stage::connection_type: return "Select a connection method.";
      case Stage::wlan_mode: return "WLAN Settings";
      case Stage::security: return "WLAN Security Setting";
      default: return {};
    }
  }

  std::vector<std::string_view> current_options() const {
    switch (stage_) {
      case Stage::method: return {"Easy", "Custom"};
      case Stage::connection_type: return {"Wired Connection", "Wireless"};
      case Stage::wlan_mode: return {"Scan", "Enter Manually"};
      case Stage::security: return {"None", "WEP", "WPA-PSK / WPA2-PSK"};
      default: return {};
    }
  }

  std::string_view current_hint() const {
    if (stage_ == Stage::wlan_mode && selected_ == 0) {
      return "OpenXMB will scan for the SSID of the access point. Select this option if you don't know the SSID.";
    }
    if (stage_ == Stage::wlan_mode && selected_ == 1) {
      return "Enter the SSID of the wireless access point manually using the on-screen keyboard.";
    }
    return {};
  }

  void begin_scan() {
    stage_ = Stage::scanning;
    scan_job_ = std::async(std::launch::async, []() {
      std::string err;
      auto list = openxmb::integrations::scan_wifi_networks(&err);
      return std::pair{std::move(list), std::move(err)};
    });
  }

  void begin_connect(std::string ssid, std::string pass, std::string sec) {
    chosen_ssid_ = std::move(ssid);
    stage_ = Stage::connecting;
    connect_job_ = std::async(std::launch::async, [s = chosen_ssid_, p = std::move(pass), k = std::move(sec)]() {
      return openxmb::integrations::connect_wifi_network(s, p, k);
    });
  }

  result advance() {
    if (stage_ == Stage::intro) { stage_ = Stage::method; selected_ = 0; return result::success | result::ok_sound; }
    if (stage_ == Stage::method) { stage_ = Stage::connection_type; selected_ = 1; return result::success | result::ok_sound; }
    if (stage_ == Stage::connection_type) {
      if (selected_ == 0) {
        if (host_) {
          const auto st = openxmb::integrations::query_network_status();
          const std::string msg = st.connected && !st.is_wireless
              ? ("Wired Ethernet connection is active (" + st.ip_address + ").")
              : "Connect an Ethernet cable; automatic DHCP is managed by the operating system.";
          host_->emplace_overlay<message_overlay>("Internet Connection Settings", msg, std::vector<std::string>{"OK"});
        }
        return result::close | result::confirm_sound;
      }
      stage_ = Stage::wlan_mode;
      selected_ = 0;
      return result::success | result::ok_sound;
    }
    if (stage_ == Stage::wlan_mode) {
      if (selected_ == 0) {
        begin_scan();
        return result::success | result::ok_sound;
      }
      if (host_) {
        host_->emplace_overlay<text_entry_overlay>("SSID", chosen_ssid_, [this](std::string ssid) {
          chosen_ssid_ = std::move(ssid);
          if (!chosen_ssid_.empty()) { stage_ = Stage::security; selected_ = 2; }
        });
      }
      return result::success | result::ok_sound;
    }
    if (stage_ == Stage::security) {
      const auto sec = selected_ == 0 ? "None" : selected_ == 1 ? "WEP" : "WPA2-PSK";
      if (selected_ == 0) {
        begin_connect(chosen_ssid_, "", "None");
        return result::success | result::confirm_sound;
      }
      if (host_) {
        host_->emplace_overlay<text_entry_overlay>("WPA Key", "", [this, sec](std::string key) {
          begin_connect(chosen_ssid_, std::move(key), sec);
        });
      }
      return result::success | result::ok_sound;
    }
    if (stage_ == Stage::ssid_list && selected_ < networks_.size() && host_) {
      const auto net = networks_[selected_];
      if (net.saved || net.connected) {
        host_->emplace_overlay<choice_overlay>(
            std::vector<std::string>{"Connect", "Forget Network"}, 0u,
            [this, net](unsigned idx) {
              if (idx == 1) {
                const auto r = openxmb::integrations::forget_wifi_network(net.ssid);
                if (host_) host_->emplace_overlay<message_overlay>("Internet Connection Settings", r.message, std::vector<std::string>{"OK"});
                begin_scan();
              } else if (!net.secured) {
                begin_connect(net.ssid, "", "None");
              } else if (host_) {
                host_->emplace_overlay<text_entry_overlay>("WPA Key", "", [this, net](std::string key) {
                  begin_connect(net.ssid, std::move(key), net.security);
                });
              }
            });
      } else if (!net.secured) {
        begin_connect(net.ssid, "", "None");
      } else {
        host_->emplace_overlay<text_entry_overlay>("WPA Key", "", [this, net](std::string key) {
          begin_connect(net.ssid, std::move(key), net.security);
        });
      }
      return result::success | result::ok_sound;
    }
    return result::success;
  }

  Stage stage_{Stage::intro};
  std::size_t selected_{0};
  float visual_scroll_{0.0F};
  std::string chosen_ssid_;
  std::vector<openxmb::integrations::WifiNetwork> networks_;
  std::string scan_error_;
  std::future<std::pair<std::vector<openxmb::integrations::WifiNetwork>, std::string>> scan_job_;
  std::future<openxmb::integrations::SystemControlResult> connect_job_;
  shell* host_{nullptr};
  media_icons icons_;
  bool icons_loaded_{false};
  std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()};
  std::chrono::steady_clock::time_point last_render_{};
};

} // namespace app
