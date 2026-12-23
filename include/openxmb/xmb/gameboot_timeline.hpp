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

// The game launch ("gameboot") sequence, timed to the firmware's own
// anim_gameboot in custom_render_plugin.rco (times in ms from its start):
//     0  ps3logo hidden at scale 0.938; fire anim_gameboot_BG2
//   500  ps3logo Fade -> 1 over 863 (accel 3) and Resize -> 1.0 over 863
//        (accel 4); fire anim_gameboot_BG3
//  1600  ps3logo Fade -> 0 over 174 (accel 1) and Resize -> 1.284 (accel 1)
//  2800  fire anim_gameboot_Finished (the game takes over)
// The RCO does not name its accel modes; from how the firmware uses them we
// read 1 as accelerate (ease-in), 3 as ease-in-out and 4 as ease-out.
// BG2/BG3 switch the wave to the gameboot2/gameboot3 scenes
// (resolve_firmware_gameboot_scene); OpenXMB draws its wordmark where the
// firmware draws its logo, and holds black after Finished until the game's
// own window covers the shell.
struct GamebootTimeline {
  static constexpr double menu_fade = 0.30;       // crossbar fades as the sequence starts
  static constexpr double bg3 = 0.500;            // anim_gameboot_BG3
  static constexpr double logo_in_begin = 0.500;
  static constexpr double logo_in_end = 1.363;    // 500 + 863
  static constexpr double logo_initial_scale = 0.938;
  static constexpr double logo_out_begin = 1.600;
  static constexpr double logo_out_end = 1.774;   // 1600 + 174
  static constexpr double logo_exit_scale = 1.284;
  static constexpr double finished = 2.800;       // anim_gameboot_Finished
  static constexpr double black_begin = 2.800;
  static constexpr double black_end = 3.200;
  static constexpr double cue = 4.47;             // NSE.startup.GameBoot.wav
  // Prototype 0.90, from the XMB 0.89 mod: BG2 and the logo at 0, BG3 at
  // 2000 ms, logo out 1300 ms later over 150 ms, then Finished.
  static constexpr double prototype_logo_fade = 0.150;
  static constexpr double prototype_bg3 = 2.000;
  static constexpr double prototype_logo_out = 3.300;
  static constexpr double prototype_leave_begin = 2.950; // the wave runs off to the right
  static constexpr double prototype_leave_end = 3.400;
  static constexpr double prototype_finished = 3.450;
  // Fast logo-less handoff for emulator-native PS1/PS2 games: crossbar fades,
  // wave + sparkles + bottom-right underglow sweep smoothly to black, then
  // PCSX2 / DuckStation plays the authentic BIOS disc logo immediately.
  static constexpr double fast_native_black_begin = 0.55;
  static constexpr double fast_native_black_end = 0.95;
  static constexpr double fast_native_finished = 0.95;
  // PS2 disc logo: the Original gameboot without its logo (crossbar fade,
  // BG2/BG3 wave with the particle burst and the bottom-right underglow), cut
  // short: once the underglow has gone it sweeps to black as the logo would
  // have left, and after a brief black gap the PS2 logo appears on black,
  // coalesces for ps2_logo_settle, and the console holds it until a hard cut
  // 2.80 s after it first appeared.
  static constexpr double ps2_black_begin = 1.45;
  static constexpr double ps2_black_end = 1.85;
  static constexpr double ps2_logo_onset = ps2_black_end + 0.10;
  static constexpr double ps2_logo_settle = 0.30;
  static constexpr double ps2_logo_cut = ps2_logo_onset + 2.80;
};

struct GamebootSample {
  double menu_visibility{1.0}; // opacity of the crossbar, clock and icons
  double logo_alpha{0.0};
  double logo_scale{GamebootTimeline::logo_initial_scale};
  double black_alpha{0.0};     // after Finished, until the game appears
  bool finished{false};        // anim_gameboot_Finished has fired
};

[[nodiscard]] inline GamebootSample sample_gameboot(double seconds, bool fast_native = false, bool prototype_090 = false, bool ps2_disc_logo = false) noexcept {
  using T = GamebootTimeline;
  const double t = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
  const auto unit = [](double x, double a, double b) { return std::clamp((x - a) / (b - a), 0.0, 1.0); };
  const auto ease_in_out = [](double u) { return u * u * (3.0 - 2.0 * u); };  // accel 3
  const auto ease_out = [](double u) { return 1.0 - (1.0 - u) * (1.0 - u); }; // accel 4
  const auto ease_in = [](double u) { return u * u; };                         // accel 1
  GamebootSample s;
  const double menu = std::clamp(t / (fast_native && !ps2_disc_logo ? 0.25 : T::menu_fade), 0.0, 1.0);
  s.menu_visibility = (1.0 - menu) * (1.0 - menu);
  if(ps2_disc_logo) {
    // The Original gameboot without its logo, swept to black, then the PS2
    // disc-logo screen (rom0:PS2LOGO), timed against a 60 fps capture of the
    // BIOS: the logo coalesces out of a blue haze over 0.30 s (drawn by the
    // overlay from ps2_logo_onset), holds crisp, then cuts straight to black
    // 2.80 s after it appeared, as the console does.
    s.black_alpha = ease_in_out(unit(t, T::ps2_black_begin, T::ps2_black_end));
    const bool shown = t >= T::ps2_logo_onset && t < T::ps2_logo_cut;
    s.logo_alpha = shown ? 1.0 : 0.0;
    s.logo_scale = 1.0;
    s.finished = t >= T::ps2_logo_cut;
    return s;
  }
  if(fast_native) {
    s.logo_alpha = 0.0;
    s.logo_scale = 1.0;
    s.black_alpha = ease_in_out(unit(t, T::fast_native_black_begin, T::fast_native_black_end));
    s.finished = t >= T::fast_native_finished;
    return s;
  }
  if(prototype_090) {
    // The XMB 0.89 mod's anim_gameboot: the logo arrives with the wave, holds
    // through the burst, then punches out as the screen cuts to black.
    const double in = unit(t, 0.0, T::prototype_logo_fade);
    const double out = ease_in(unit(t, T::prototype_logo_out, T::prototype_finished));
    const double fade = std::clamp(t / T::prototype_logo_fade, 0.0, 1.0);
    s.menu_visibility = (1.0 - fade) * (1.0 - fade);
    s.logo_alpha = ease_in_out(in) * (1.0 - out);
    s.logo_scale = T::logo_initial_scale + (1.0 - T::logo_initial_scale) * ease_out(in) +
                   (T::logo_exit_scale - 1.0) * out;
    s.black_alpha = unit(t, T::prototype_logo_out + 0.05, T::prototype_finished);
    s.finished = t >= T::prototype_finished;
    return s;
  }
  const double in = unit(t, T::logo_in_begin, T::logo_in_end);
  const double out = ease_in(unit(t, T::logo_out_begin, T::logo_out_end));
  s.logo_alpha = ease_in_out(in) * (1.0 - out);
  s.logo_scale = T::logo_initial_scale + (1.0 - T::logo_initial_scale) * ease_out(in) +
                 (T::logo_exit_scale - 1.0) * out;
  s.black_alpha = ease_in_out(unit(t, T::black_begin, T::black_end));
  s.finished = t >= T::finished;
  return s;
}

} // namespace openxmb::xmb
