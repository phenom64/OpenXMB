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
#include <array>
#include <chrono>
#include <optional>
#include <string_view>

#include "openxmb/harness_clock.hpp"
#include "openxmb/xmb/gameboot_timeline.hpp"

export module openxmb.app:gameboot_overlay;

import :component;
import :main;
import auroreengine;
import glm;
import sdl2;
import spdlog;
import openxmb.config;

namespace app {

// The game launch sequence (see openxmb::xmb::GamebootTimeline). The shell
// runs the firmware gameboot wave scenes and particle burst underneath; this
// overlay fades the crossbar away, plays the gameboot cue, shows the OpenXMB
// wordmark where the firmware shows its logo and then holds black until the
// game's window takes over. It ignores input, like the console.
export class gameboot_overlay final : public component, public action_receiver {
public:
  // The shell's wave reads elapsed() so both follow one clock.
  explicit gameboot_overlay(std::chrono::steady_clock::time_point start) : start_(start) {}
  ~gameboot_overlay() override {
    auto* chunk = static_cast<sdl::mix::Chunk*>(sound_);
    if(channel_ >= 0 && sdl::mix::GetChunk(channel_) == chunk && sdl::mix::Playing(channel_))
      sdl::mix::HaltChannel(channel_);
    if(chunk) sdl::mix::FreeChunk(chunk);
  }

  // Opaque once the crossbar has faded, so the menus stop drawing beneath.
  bool is_opaque() const override { return sample().menu_visibility <= 0.0; }
  float menu_visibility() const override { return static_cast<float>(sample().menu_visibility); }
  bool do_fade_out() const override { return true; }
  std::chrono::milliseconds fade_duration() const override { return std::chrono::milliseconds(300); }
  float fade_zoom() const override { return 1.0F; }

  result tick(shell* host) override {
    ++ticks_;
    if(!started_audio_) {
      started_audio_ = true;
      play_cue();
    }
    const auto s = sample();
    if(!s.finished || s.black_alpha < 1.0) return result::success;
    // After anim_gameboot_Finished: hold black while the launched game is
    // still bringing up its window (the shell drops the hand-off once the
    // game covers it, fails or times out) and while the cue still plays.
    const bool waiting = host != nullptr && host->launch_pending();
    const bool cue_playing = channel_ >= 0 && sdl::mix::Playing(channel_) &&
        elapsed() < openxmb::xmb::GamebootTimeline::cue + 0.1;
    if((waiting || cue_playing) && elapsed() < kMaxBlackHold) return result::success;
    return result::close;
  }
  result on_action(action) override { return result::success; }

  void render(auroreengine::gui_renderer& renderer, shell*) override {
    const auto s = sample();
    const float w = static_cast<float>(renderer.frame_size.width);
    const float h = static_cast<float>(renderer.frame_size.height);
    if(s.logo_alpha > 0.001) {
      // The firmware's ps3logo plane is a crisp, widely tracked white
      // wordmark (1095 x 39 px of glyphs centred in a 1200 x 128 texture)
      // with no glow of its own. OpenXMB's wordmark takes the same place:
      // centred, about 39 px cap height, its letters opened up to ~470 px.
      constexpr std::string_view wordmark = "OpenXMB";
      const float unit = h / 1080.0F;
      const float scale = static_cast<float>(s.logo_scale);
      const float pixels = 56.0F * unit * scale;
      float natural = 0.0F;
      std::array<float, wordmark.size()> advance{};
      for(std::size_t i = 0; i < wordmark.size(); ++i) {
        advance[i] = renderer.text_width_pixels(wordmark.substr(i, 1), pixels);
        natural += advance[i];
      }
      const float spread = 470.0F * unit * scale;
      const float gap = std::max(0.0F, (spread - natural) / static_cast<float>(wordmark.size() - 1));
      const float alpha = static_cast<float>(s.logo_alpha);
      const float baseline = h * 0.5F + pixels * 0.36F;
      float x = w * 0.5F - (natural + gap * static_cast<float>(wordmark.size() - 1)) * 0.5F;
      for(std::size_t i = 0; i < wordmark.size(); ++i) {
        const auto glyph = wordmark.substr(i, 1);
        // A faint halo keeps the wordmark luminous over the black sky
        // without blurring its edges.
        const float r = 3.0F * unit;
        for(const auto& offset : std::array<glm::vec2, 4>{{{-r, 0}, {r, 0}, {0, -r}, {0, r}}})
          renderer.draw_text_pixels(glyph, x + offset.x, baseline + offset.y, pixels,
                                    {0.9F, 0.94F, 1.0F, alpha * 0.06F}, 0.0F, 1.0F);
        renderer.draw_text_pixels(glyph, x, baseline, pixels, {1.0F, 1.0F, 1.0F, alpha}, 0.0F, 0.3F);
        x += advance[i] + gap;
      }
    }
    if(s.black_alpha > 0.0)
      renderer.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, static_cast<float>(s.black_alpha)});
  }

  // Seconds since launch; the visual harness advances it one frame per tick.
  [[nodiscard]] double elapsed() const {
    if(const auto fixed = openxmb::harness::frame_seconds())
      return static_cast<double>(ticks_) * *fixed;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
  }

private:
  static constexpr double kMaxBlackHold = 15.0;
  [[nodiscard]] openxmb::xmb::GamebootSample sample() const { return openxmb::xmb::sample_gameboot(elapsed()); }

  void play_cue() {
    const auto path = (config::CONFIG.asset_directory / "sounds/NSE.startup.GameBoot.wav").string();
    auto* chunk = sdl::mix::LoadWAV(path.c_str());
    if(!chunk) {
      spdlog::debug("gameboot_overlay: cannot load {}", path);
      return;
    }
    sound_ = chunk;
    const double volume = std::clamp(config::CONFIG.number("audio.master", 100) / 100.0, 0.0, 1.0) *
                          std::clamp(config::CONFIG.number("audio.effects", 100) / 100.0, 0.0, 1.0);
    sdl::mix::VolumeChunk(chunk, static_cast<int>(112 * volume));
    channel_ = sdl::mix::PlayChannel(-1, chunk, 0);
  }

  std::chrono::steady_clock::time_point start_;
  long long ticks_{0};
  void* sound_{nullptr};
  int channel_{-1};
  bool started_audio_{false};
};

}
