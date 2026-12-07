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

#include <algorithm>
#include <chrono>
#include <optional>

#include "openxmb/harness_clock.hpp"
#include "openxmb/xmb/session_return_timeline.hpp"

export module openxmb.app:session_return_overlay;

import :component;
import :main;
import auroreengine;
import glm;

namespace app {

// Brings the XMB back after a game ends (openxmb::xmb::SessionReturnTimeline):
// the shell drives the wave from elapsed(); this overlay holds the crossbar
// back until the sky has exposed, then hands it over. With a background that
// is not the firmware wave it fades the whole frame in from black instead.
export class session_return_overlay final : public component, public action_receiver {
public:
  // A held return stays black (over the game, once you confirm Quit) until
  // release() when the game has gone.
  explicit session_return_overlay(std::chrono::steady_clock::time_point start, bool held = false)
      : start_(start), held_(held) {}
  void release(std::chrono::steady_clock::time_point now) {
    if(!held_) return;
    held_ = false; start_ = now; ticks_ = 0;
  }

  bool is_opaque() const override { return sample().menu_visibility <= 0.0; }
  float menu_visibility() const override { return static_cast<float>(sample().menu_visibility); }
  bool do_fade_in() const override { return false; }
  bool do_fade_out() const override { return false; }

  result tick(shell*) override {
    if(held_) {
      // Never strand the shell on black if the game does not exit.
      const auto now = std::chrono::steady_clock::now();
      if(now - start_ < std::chrono::seconds(15)) return result::success;
      release(now);
    }
    ++ticks_;
    return sample().finished ? result::close : result::success;
  }
  // Input waits until the crossbar is back, as on the console.
  result on_action(action) override { return result::success; }

  void render(auroreengine::gui_renderer& renderer, shell* host) override {
    if(!held_ && host != nullptr && host->firmware_background_drawn()) return;
    const auto s = sample();
    const double black = 1.0 - std::max(s.sky, s.menu_visibility);
    if(black > 0.0) renderer.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, static_cast<float>(black)});
  }

  [[nodiscard]] double elapsed() const {
    if(held_) return 0.0;
    if(const auto fixed = openxmb::harness::frame_seconds())
      return static_cast<double>(ticks_) * *fixed;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
  }
  [[nodiscard]] openxmb::xmb::SessionReturnSample sample() const {
    return openxmb::xmb::sample_session_return(elapsed());
  }

private:
  std::chrono::steady_clock::time_point start_;
  long long ticks_{0};
  bool held_{false};
};

}
