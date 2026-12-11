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
#include "openxmb/xmb/status_bar.hpp"
#include <SDL2/SDL.h>
#undef main
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module openxmb.app:power_overlay;

import auroreengine;
import glm;
import openxmb.config;
import :component;
import :dialog_chrome;
import :main;
import :message_overlay;
import :xmb_presentation;

export namespace app {

// Hold-Guide / PS-button full-screen Power & Controller overlay matching the
// PS3 XMB power menu (Image 12): opaque black frame between top/bottom
// hairlines, bare top-right clock, centered vertical actions, and the
// bottom-left controller port LEDs + Charge Level readout.
class power_overlay final : public component, public action_receiver {
public:
  struct Item {
    enum class Kind { quit_game, turn_off_system, suspend_system, turn_off_controller, exit_openxmb };
    Kind kind;
    std::string label;
  };

  explicit power_overlay(bool session_running, int active_port = 1,
                         int controller_bars = -1, bool controller_charging = false)
      : session_running_(session_running),
        active_port_(std::clamp(active_port, 1, 4)),
        controller_bars_(controller_bars),
        controller_charging_(controller_charging) {
    rebuild_items();
    power_status_ = openxmb::integrations::query_system_power();
  }

  bool is_opaque() const override { return true; }
  float typography_scale() const override { return 2.5F; }
  bool staged_entrance() const override { return true; }

  result tick(shell* host) override {
    host_ = host;
    if (!pending_) return result::success;
    if (dialog_chrome::seconds_since(pressed_at_) <
        std::chrono::duration<float>(dialog_chrome::press_feedback).count()) {
      return result::success;
    }
    pending_ = false;
    if (selected_ >= items_.size() || !host) return result::close;
    const auto kind = items_[selected_].kind;
    switch (kind) {
      case Item::Kind::quit_game:
        host->quit_session();
        return result::close | result::confirm_sound;
      case Item::Kind::turn_off_system:
        host->emplace_overlay<message_overlay>(
            "Turn Off the System",
            "Do you want to turn off the system?",
            std::vector<std::string>{"Yes", "No"},
            [host](unsigned idx) {
              if (idx != 0) return;
              const auto res = openxmb::integrations::request_power_action(
                  openxmb::integrations::PowerAction::power_off);
              if (!res) {
                host->emplace_overlay<message_overlay>("Turn Off the System", res.message,
                                                       std::vector<std::string>{"OK"});
              }
            });
        return result::close | result::confirm_sound;
      case Item::Kind::suspend_system: {
        const auto res = openxmb::integrations::request_power_action(
            openxmb::integrations::PowerAction::suspend);
        if (!res) {
          host->emplace_overlay<message_overlay>("Suspend System", res.message,
                                                 std::vector<std::string>{"OK"});
        }
        return result::close | result::confirm_sound;
      }
      case Item::Kind::turn_off_controller: {
        // Attempt to disconnect any connected Bluetooth controller via native API.
        std::string err;
        const auto devices = openxmb::integrations::list_bluetooth_devices(&err);
        bool disconnected = false;
        for (const auto& d : devices) {
          if (d.connected && d.category == "Controller") {
            if (openxmb::integrations::disconnect_bluetooth_device(d.address)) {
              disconnected = true;
              break;
            }
          }
        }
        if (!disconnected) {
          host->emplace_overlay<message_overlay>(
              "Turn Off the Controller",
              "No wireless Bluetooth controller could be disconnected automatically.\n"
              "Hold the controller's home button to power it off directly.",
              std::vector<std::string>{"OK"});
        }
        return result::close | result::confirm_sound;
      }
      case Item::Kind::exit_openxmb:
        host->request_quit();
        return result::close | result::confirm_sound;
    }
    return result::close;
  }

  result on_action(action a) override {
    if (pending_) return result::success;
    switch (a) {
      case action::up:
        if (selected_ == 0) return result::success | result::error_rumble;
        --selected_;
        return result::success | result::ok_sound;
      case action::down:
        if (selected_ + 1 >= items_.size()) return result::success | result::error_rumble;
        ++selected_;
        return result::success | result::ok_sound;
      case action::ok:
        pending_ = true;
        pressed_at_ = std::chrono::steady_clock::now();
        return result::success;
      case action::cancel:
        return result::close | result::back_sound;
      default:
        return result::success;
    }
  }

  void render(auroreengine::gui_renderer& renderer, shell* host) override {
    const float age = dialog_chrome::seconds_since(opened_);
    const float bg_alpha = dialog_chrome::smooth01(age / 0.14F);
    const float content_alpha = dialog_chrome::smooth01((age - 0.04F) / 0.14F);
    const float divider_alpha = dialog_chrome::smooth01((age - 0.08F) / 0.14F);

    xmb_canvas c(renderer);
    // Opaque black backdrop matching PS3 Hold-PS screen (Image 12).
    c.rect(0, 0, 1920, 1080, {0.0F, 0.0F, 0.0F, 0.96F * bg_alpha});
    dialog_chrome::divider_frame(c, divider_alpha);

    // Bare top-right clock above the top hairline (no box frame).
    if (const auto local = openxmb::xmb::resolve_local_status_bar_time(std::chrono::system_clock::now())) {
      const auto am_text = ::openxmb::localization::shell_locale::translate("AM");
      const auto pm_text = ::openxmb::localization::shell_locale::translate("PM");
      const openxmb::xmb::StatusBarFormat fmt{
          .order = openxmb::xmb::status_bar_date_order(config::CONFIG.preference("date.format", "DD/MM/YYYY")),
          .twelve_hour = config::CONFIG.preference("time.format", "24-hour") == "12-hour",
          .seconds = false,
          .am = am_text,
          .pm = pm_text,
      };
      std::array<char, 64> buf{};
      const auto len = openxmb::xmb::format_status_bar_time(*local, buf, fmt);
      if (len > 0) {
        const std::string_view clock_text(buf.data(), len);
        const float px = 26.0F * c.scale * config::CONFIG.textScale;
        const float w = renderer.text_width_pixels(clock_text, px) / c.scale;
        dialog_chrome::dialog_shadowed_text(c, clock_text, 1816.0F - w, 152.0F, 26.0F, content_alpha * 0.92F, 0.0F, false);
      }
    }

    // Centered vertical stack of power actions.
    const float ui = config::CONFIG.textScale;
    const float item_size = 28.0F;
    const float pitch = 56.0F * ui;
    const float total_h = static_cast<float>(items_.size()) * pitch;
    const float first_y = 540.0F - total_h * 0.5F + 24.0F * ui;
    const float press = dialog_chrome::press_amount(pressed_at_);
    const float pixels = item_size * c.scale * ui;
    const float cap = item_size * dialog_chrome::choice_cap_height * ui;

    for (std::size_t i = 0; i < items_.size(); ++i) {
      const float baseline = first_y + static_cast<float>(i) * pitch;
      const bool focused = (i == selected_);
      if (focused) {
        const float w = renderer.text_width_pixels(items_[i].label, pixels) / c.scale;
        const float focus = (0.45F + 0.55F * dialog_chrome::focus_breath()) * (1.0F - 0.7F * press);
        dialog_chrome::choice_focus_halo(c, 960.0F - w * 0.5F, baseline - cap, w, cap, focus, content_alpha);
        dialog_chrome::dialog_shadowed_text(c, items_[i].label, 960.0F, baseline, item_size, content_alpha, focus, true);
      } else {
        dialog_chrome::dialog_shadowed_text(c, items_[i].label, 960.0F, baseline, item_size, content_alpha * 0.88F, 0.0F, true);
      }
    }

    // Bottom-left PS3 controller status cluster (Image 12):
    // Row 1: Port LEDs [1] [2] [3] [4] with red active square
    // Row 2: Controller  [gamepad] 1
    // Row 3: Charge Level  [bars or "-"]  (plus System Battery on handheld/laptop)
    const float bx = 136.0F;
    const float led_y = 716.0F;
    for (int port = 1; port <= 4; ++port) {
      const float lx = bx + static_cast<float>(port - 1) * 34.0F;
      const bool active = (port == active_port_);
      if (active) {
        c.glow(lx, led_y, 20.0F, 20.0F, {0.95F, 0.16F, 0.12F, 0.45F * content_alpha}, 3.0F, 3.0F, 1.0F);
        c.rect(lx + 2.0F, led_y + 2.0F, 16.0F, 16.0F, {0.92F, 0.18F, 0.14F, 0.95F * content_alpha});
      } else {
        c.rect(lx + 2.0F, led_y + 2.0F, 16.0F, 16.0F, {1.0F, 1.0F, 1.0F, 0.12F * content_alpha});
      }
      dialog_chrome::dialog_shadowed_text(c, std::to_string(port), lx + 10.0F, led_y + 42.0F,
                                          18.0F, content_alpha * (active ? 0.95F : 0.45F), 0.0F, true);
    }

    dialog_chrome::dialog_shadowed_text(c, ::openxmb::localization::shell_locale::translate("Controller"),
                                        bx, 796.0F, 20.0F, content_alpha * 0.85F, 0.0F, false);
    // Compact gamepad silhouette + port number
    const float gx = bx + 136.0F;
    const float gy = 780.0F;
    c.shape(gx, gy, 24.0F, 11.0F, {1.0F, 1.0F, 1.0F, 0.90F * content_alpha}, 5.0F, 0.0F, 1.0F);
    c.shape(gx + 1.0F, gy + 7.0F, 6.0F, 9.0F, {1.0F, 1.0F, 1.0F, 0.90F * content_alpha}, 3.0F, 0.0F, 1.0F);
    c.shape(gx + 17.0F, gy + 7.0F, 6.0F, 9.0F, {1.0F, 1.0F, 1.0F, 0.90F * content_alpha}, 3.0F, 0.0F, 1.0F);
    dialog_chrome::dialog_shadowed_text(c, std::to_string(active_port_), gx + 34.0F, 796.0F,
                                        20.0F, content_alpha * 0.92F, 0.0F, false);

    dialog_chrome::dialog_shadowed_text(c, ::openxmb::localization::shell_locale::translate("Charge Level"),
                                        bx, 834.0F, 20.0F, content_alpha * 0.85F, 0.0F, false);
    const float cx = bx + 136.0F;
    const float cy = 819.0F;
    if (controller_bars_ >= 0) {
      c.rect(cx, cy, 30.0F, 2.0F, {1, 1, 1, 0.9F * content_alpha});
      c.rect(cx, cy + 14.0F, 30.0F, 2.0F, {1, 1, 1, 0.9F * content_alpha});
      c.rect(cx, cy, 2.0F, 16.0F, {1, 1, 1, 0.9F * content_alpha});
      c.rect(cx + 28.0F, cy, 2.0F, 16.0F, {1, 1, 1, 0.9F * content_alpha});
      c.rect(cx + 30.0F, cy + 4.5F, 3.0F, 7.0F, {1, 1, 1, 0.9F * content_alpha});
      const glm::vec4 seg_col = controller_charging_
          ? glm::vec4{0.46F, 0.96F, 0.56F, 0.95F * content_alpha}
          : glm::vec4{1.0F, 1.0F, 1.0F, 0.95F * content_alpha};
      for (int s = 0; s < 3; ++s) {
        c.rect(cx + 4.5F + static_cast<float>(s) * 7.5F, cy + 4.0F, 5.5F, 8.0F,
               s < controller_bars_ ? seg_col : glm::vec4{1, 1, 1, 0.16F * content_alpha});
      }
    } else {
      c.rect(cx + 2.0F, cy + 7.0F, 16.0F, 2.5F, {1, 1, 1, 0.85F * content_alpha});
    }

    if (power_status_.has_battery && power_status_.percent >= 0) {
      const std::string sys_bat =
          ::openxmb::localization::shell_locale::translate("System Battery") + ": " +
          std::to_string(power_status_.percent) + "%" +
          (power_status_.charging ? " (Charging)" : "");
      const float bw = renderer.text_width_pixels(sys_bat, 20.0F * c.scale * ui) / c.scale;
      dialog_chrome::dialog_shadowed_text(c, sys_bat, 1784.0F - bw, 834.0F, 20.0F, content_alpha * 0.85F, 0.0F, false);
    }

    if (host) {
      host->render_message_footer(
          renderer,
          std::array{std::pair{action::ok, "Enter"}, std::pair{action::cancel, "Back"}},
          content_alpha);
    }
  }

private:
  void rebuild_items() {
    items_.clear();
    if (session_running_) {
      items_.push_back({Item::Kind::quit_game, ::openxmb::localization::shell_locale::translate("Quit Game")});
    }
    items_.push_back({Item::Kind::turn_off_system, ::openxmb::localization::shell_locale::translate("Turn Off the System")});
    if (openxmb::integrations::power_action_supported(openxmb::integrations::PowerAction::suspend)) {
      items_.push_back({Item::Kind::suspend_system, ::openxmb::localization::shell_locale::translate("Suspend System")});
    }
    items_.push_back({Item::Kind::turn_off_controller, ::openxmb::localization::shell_locale::translate("Turn Off the Controller")});
    items_.push_back({Item::Kind::exit_openxmb, ::openxmb::localization::shell_locale::translate("Exit OpenXMB")});
  }

  bool session_running_{};
  int active_port_{1};
  int controller_bars_{-1};
  bool controller_charging_{};
  openxmb::integrations::SystemPowerStatus power_status_{};
  std::vector<Item> items_;
  std::size_t selected_{};
  bool pending_{};
  shell* host_{};
  std::chrono::steady_clock::time_point opened_{std::chrono::steady_clock::now()};
  std::chrono::steady_clock::time_point pressed_at_{};
};

} // namespace app
