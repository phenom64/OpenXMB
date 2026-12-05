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
#include <cmath>

namespace openxmb::xmb {

// The game launch ("gameboot") sequence. The wave runs the firmware's
// gameboot1..5 scenes over the first 1.7 s (resolve_firmware_gameboot_scene):
// the camera rushes along the ribbon, the gameboot3 particle burst swells
// towards the viewer and gameboot4/5 take the sky to black. Over that black
// the OpenXMB wordmark blooms in, holds while the cue plays and fades out,
// then the screen stays black until the game's own window covers the shell.
// The whole sequence lasts as long as the 4.47 s gameboot cue.
struct GamebootTimeline {
  static constexpr double menu_fade = 0.30;       // crossbar fades as the swoop starts
  static constexpr double wave_end = 1.70;        // gameboot5 reached
  static constexpr double logo_in_begin = 1.25;   // wordmark starts over the darkening sky
  static constexpr double logo_in_end = 1.95;
  static constexpr double bloom_peak = 1.60;      // bright halo flash as it appears
  static constexpr double logo_out_begin = 3.55;
  static constexpr double logo_out_end = 4.20;
  static constexpr double black_begin = 3.90;
  static constexpr double black_end = 4.45;
  static constexpr double duration = 4.47;        // NSE.startup.GameBoot.wav
};

struct GamebootSample {
  double menu_visibility{1.0}; // opacity of the crossbar, clock and icons
  double logo_alpha{0.0};
  double logo_glow{0.0};       // halo strength; flashes, then settles
  double logo_scale{1.0};      // settles from slightly larger to 1
  double black_alpha{0.0};     // final fade to black before the game
  bool complete{false};
};

[[nodiscard]] inline GamebootSample sample_gameboot(double seconds) noexcept {
  using T = GamebootTimeline;
  const double t = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
  const auto clamp01 = [](double x) { return std::clamp(x, 0.0, 1.0); };
  const auto smooth = [&](double x) {
    const double u = clamp01(x);
    return u * u * (3.0 - 2.0 * u);
  };
  GamebootSample s;
  const double menu = clamp01(t / T::menu_fade);
  s.menu_visibility = (1.0 - menu) * (1.0 - menu); // ease-out fade
  const double in = smooth((t - T::logo_in_begin) / (T::logo_in_end - T::logo_in_begin));
  const double out = smooth((t - T::logo_out_begin) / (T::logo_out_end - T::logo_out_begin));
  s.logo_alpha = in * (1.0 - out);
  // Halo: rises with the wordmark, flashes at bloom_peak, then settles to 40%.
  const double flash = std::exp(-std::pow((t - T::bloom_peak) / 0.22, 2.0));
  s.logo_glow = s.logo_alpha * (0.40 + 0.60 * flash);
  s.logo_scale = 1.0 + 0.035 * (1.0 - smooth((t - T::logo_in_begin) / 1.2));
  s.black_alpha = smooth((t - T::black_begin) / (T::black_end - T::black_begin));
  s.complete = t >= T::duration;
  return s;
}

} // namespace openxmb::xmb
