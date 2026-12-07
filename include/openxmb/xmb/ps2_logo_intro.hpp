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
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace openxmb::xmb {

// The PlayStation 2 disc-logo intro, rebuilt from the user's own BIOS.
//
// rom0:PS2LOGO's program carries the intro as vector keyframes: groups of
// closed cubic-Bezier outlines (in disc-logo pixel units, y up) keyed at
// 60 Hz ticks. Three groups morph from smoke-like swirls into the letters of
// "PlayStation 2"; the fourth is the wordmark's outline growing from its
// centre. The console draws them into a feedback buffer that is zoomed,
// shifted and faded every tick, which turns the morph into purple smoke with
// echoing outlines, then puts the disc's own logo over it.

struct Ps2LogoPoint { float x{}, y{}; };
struct Ps2LogoSegment { bool move{}; Ps2LogoPoint p[3]{}; };   // move: p[0] only
using Ps2LogoPath = std::vector<Ps2LogoSegment>;
struct Ps2LogoKeyframe { int tick{}; std::vector<Ps2LogoPath> paths; };
struct Ps2LogoGroup { std::vector<Ps2LogoKeyframe> keys; bool outline{}; };

struct Ps2LogoVectors {
  std::vector<Ps2LogoGroup> groups;
  // Ink box of the finished wordmark (outline group's last keyframe).
  float ink_left{}, ink_right{}, ink_bottom{}, ink_top{};
};

// Finds and parses the keyframe table in a PS2LOGO program (see
// extract_ps2_logo_program). nullopt if no consistent table is present.
[[nodiscard]] std::optional<Ps2LogoVectors> parse_ps2_logo_vectors(std::span<const std::uint8_t> logo_program);

struct Ps2LogoIntroFrames {
  // Straight-alpha RGBA frames covering the 4:3 picture, centred on the
  // wordmark's ink box, for linear-light blending over black (alpha is
  // linear-light brightness); frame k shows tick first_tick + k.
  std::uint32_t width{}, height{};
  int first_tick{};
  std::vector<std::vector<std::uint8_t>> frames;
};

// Ink box on screen, as fractions of the 4:3 picture's width and height.
struct Ps2LogoScreenFit { float ink_width{0.6135F}, ink_height{0.121F}; };

[[nodiscard]] Ps2LogoIntroFrames render_ps2_logo_intro(const Ps2LogoVectors& vectors, Ps2LogoScreenFit fit,
                                                       std::uint32_t width = 512, std::uint32_t height = 384);

// The finished "PlayStation 2" wordmark (the outline group's last keyframe),
// filled white at its on-screen size: its ink box spans ink_width x
// ink_height pixels inside a transparent border of `pad` pixels. Alpha is
// coverage. Drawn 1:1 it is sharp at any resolution, in place of the disc's
// low-resolution logo image.
inline constexpr std::uint32_t kPs2WordmarkPad = 2;
struct Ps2WordmarkImage {
  std::uint32_t width{}, height{}, pad{};
  float ink_width{}, ink_height{};
  std::vector<std::uint8_t> rgba;
};
[[nodiscard]] Ps2WordmarkImage render_ps2_wordmark(const Ps2LogoVectors& vectors, float ink_width, float ink_height);

// Intro frame size for a screen `screen_height` pixels tall: the 4:3 picture
// at the screen's height, capped at 1080 lines (the smoke is soft, and 18
// frames at 1440x1080 already take 112 MB). The wordmark is always drawn at
// full screen resolution.
[[nodiscard]] constexpr std::uint32_t ps2_intro_height(std::uint32_t screen_height) noexcept {
  return std::clamp<std::uint32_t>(screen_height, 384U, 1080U);
}
[[nodiscard]] constexpr std::uint32_t ps2_intro_width(std::uint32_t screen_height) noexcept {
  return (ps2_intro_height(screen_height) * 4U + 2U) / 3U;
}


// Ticks: the intro becomes visible at kPs2IntroVisibleTick (the console's
// first lit frame) and runs at 60 ticks per second. Frames cover ticks
// kPs2IntroFirstTick..kPs2IntroLastTick.
inline constexpr double kPs2IntroVisibleTick = 6.5;
inline constexpr double kPs2IntroTicksPerSecond = 60.0;
inline constexpr int kPs2IntroFirstTick = 6;
inline constexpr int kPs2IntroLastTick = 23;
inline constexpr std::size_t kPs2IntroFrameCount = kPs2IntroLastTick - kPs2IntroFirstTick + 1;

// How the white wordmark arrives over the smoke, fitted to a capture of the
// BIOS: faint from tick 10.5 and solid by 19, easing from 90% size and from
// up-left into place by tick 21. Offsets are fractions of the ink box's
// on-screen width (y down). The renderer feeds the same wordmark into its
// feedback buffer, which leaves the larger up-left echoes the console shows.
struct Ps2WordmarkPose { float alpha{}, scale{1.0F}, dx{}, dy{}, white{1.0F}; };
[[nodiscard]] inline Ps2WordmarkPose ps2_wordmark_pose(double tick) noexcept {
  const auto unit = [](double v, double a, double b) { return std::clamp((v - a) / (b - a), 0.0, 1.0); };
  const double arrive = unit(tick, 10.5, 21.0);
  const auto e = static_cast<float>(1.0 - (1.0 - arrive) * (1.0 - arrive));
  return {static_cast<float>(0.3 * unit(tick, 10.5, 12.5) + 0.7 * unit(tick, 15.0, 19.0)), 0.9F + 0.1F * e,
          -0.069F * (1.0F - e), -0.063F * (1.0F - e), 0.92F + 0.08F * e};
}

} // namespace openxmb::xmb
