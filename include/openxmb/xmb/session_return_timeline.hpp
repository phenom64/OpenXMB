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
#pragma once

#include <algorithm>

namespace openxmb::xmb {

// Coming back to the XMB when a game ends. The PS3 does not cut straight to
// the crossbar: the screen goes black, the sparkles fade in, the ribbon
// emerges as the sky exposes, then the crossbar returns and the game's art
// fades back in behind it. The firmware sequences this inside the VSH, not in
// an RCO animation, so these times are OpenXMB's, paced like the coldboot.
struct SessionReturnTimeline {
  static constexpr double black_end = 0.50;
  static constexpr double sparkles_begin = 0.50;
  static constexpr double sparkles_end = 1.40;
  static constexpr double ribbon_begin = 1.20;
  static constexpr double ribbon_end = 2.40;
  static constexpr double sky_begin = 0.90;
  static constexpr double sky_end = 2.70;
  static constexpr double menu_begin = 2.60;
  static constexpr double menu_end = 3.20;
  static constexpr double art_begin = 3.10;
  static constexpr double art_end = 3.90;
};

struct SessionReturnSample {
  double sparkles{};        // particle gain
  double ribbon{};          // ribbon gain
  double sky{};             // 0 the coldboot black sky, 1 the time of day's
  double menu_visibility{}; // crossbar, clock and icons
  double art{};             // the selected game's background art
  bool finished{};
};

[[nodiscard]] inline SessionReturnSample sample_session_return(double t) noexcept {
  using T = SessionReturnTimeline;
  const auto ease = [t](double begin, double end) {
    const double u = std::clamp((t - begin) / (end - begin), 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
  };
  SessionReturnSample s;
  s.sparkles = ease(T::sparkles_begin, T::sparkles_end);
  s.ribbon = ease(T::ribbon_begin, T::ribbon_end);
  s.sky = ease(T::sky_begin, T::sky_end);
  s.menu_visibility = ease(T::menu_begin, T::menu_end);
  s.art = ease(T::art_begin, T::art_end);
  s.finished = t >= T::art_end;
  return s;
}

} // namespace openxmb::xmb
