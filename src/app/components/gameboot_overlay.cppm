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
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

#include "openxmb/harness_clock.hpp"
#include "openxmb/xmb/boot_pack.hpp"
#include "openxmb/xmb/gameboot_logo.hpp"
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
  explicit gameboot_overlay(
      std::chrono::steady_clock::time_point start,
      openxmb::xmb::GamebootBrand brand = openxmb::xmb::GamebootBrand::openxmb,
      std::shared_ptr<auroreengine::texture> logo_texture = {},
      openxmb::xmb::BootPack pack = {})
      : start_(start), brand_(brand), logo_texture_(std::move(logo_texture)), pack_(std::move(pack)) {}

  [[nodiscard]] openxmb::xmb::BootStyle style() const noexcept { return pack_.style; }
  [[nodiscard]] openxmb::xmb::GamebootBrand brand() const noexcept { return brand_; }
  ~gameboot_overlay() override {
    auto* chunk = static_cast<sdl::mix::Chunk*>(sound_);
    if(channel_ >= 0 && sdl::mix::GetChunk(channel_) == chunk && sdl::mix::Playing(channel_))
      sdl::mix::HaltChannel(channel_);
    if(chunk) sdl::mix::FreeChunk(chunk);
  }

  // True once anim_gameboot_Finished (2.8 s) has fired and the wordmark is gone.
  [[nodiscard]] bool finished() const { return sample().finished; }

  // True once anim_gameboot_Finished has fired and the screen is fully black,
  // so launch_handoff can safely focus the game window and minimise the shell.
  [[nodiscard]] bool ready_for_handoff() const {
    const auto s = sample();
    return s.finished && s.black_alpha >= 1.0;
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
      if(!openxmb::xmb::gameboot_is_emulator_native(brand_)) {
        play_cue();
      }
    }
    const auto s = sample();
    if(!s.finished || s.black_alpha < 1.0) return result::success;
    // After anim_gameboot_Finished: hold black while the launched game is
    // still bringing up its window (the shell drops the hand-off once the
    // game covers it, fails or times out) and while the cue still plays.
    const bool waiting = host != nullptr && host->launch_pending();
    const bool cue_playing = !openxmb::xmb::gameboot_is_emulator_native(brand_) &&
        channel_ >= 0 && sdl::mix::Playing(channel_) &&
        elapsed() < openxmb::xmb::GamebootTimeline::cue + 0.1;
    if((waiting || cue_playing) && elapsed() < kMaxBlackHold) return result::success;
    return result::close;
  }
  result on_action(action) override { return result::success; }

  void render(auroreengine::gui_renderer& renderer, shell* host) override {
    const auto s = sample();
    const float w = static_cast<float>(renderer.frame_size.width);
    const float h = static_cast<float>(renderer.frame_size.height);
    const bool ps2_logo_on_black = has_ps2_disc_logo();
    // For PS2 disc logo mode, the black screen drops first so the authentic
    // PlayStation 2 disc logo renders cleanly on pure black (just like PS2/PS3).
    if(ps2_logo_on_black && s.black_alpha > 0.0)
      renderer.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, static_cast<float>(s.black_alpha)});
    if(s.logo_alpha > 0.001) {
      const float unit = h / 1080.0F;
      const float scale = static_cast<float>(s.logo_scale);
      const float alpha = static_cast<float>(s.logo_alpha);
      if(logo_texture_ && logo_texture_->loaded.load(std::memory_order_acquire) &&
         logo_texture_->width > 0 && logo_texture_->height > 0) {
        const float pal_aspect = (ps2_logo_on_black && logo_texture_->height > 132U) ? 1.15F : 1.0F;
        const float lw = static_cast<float>(logo_texture_->width) * unit * scale * (ps2_logo_on_black ? 1.15F * pal_aspect : 1.0F);
        const float lh = static_cast<float>(logo_texture_->height) * unit * scale * (ps2_logo_on_black ? 1.15F : 1.0F);
        renderer.draw_image(logo_texture_->imageView.get(),
                            ((w - lw) * 0.5F) / w, ((h - lh) * 0.5F) / h, lw / h, lh / h,
                            {1.0F, 1.0F, 1.0F, alpha});
      } else {
        // Fallback wordmark (commanding OpenXMB title for PC/Steam/apps, matching
        // the PlayStation 3 / System Information screen visual scale; PLAYSTATION 3
        // if PS3 firmware custom_render_plugin.rco is unavailable).
        const std::string fallback_owned = !pack_.wordmark.empty() && brand_ == openxmb::xmb::GamebootBrand::openxmb
            ? pack_.wordmark
            : std::string(openxmb::xmb::gameboot_fallback_wordmark(brand_));
        const std::string_view wordmark = fallback_owned;
        if(!wordmark.empty()) {
          auto* play = host != nullptr ? host->wordmark_font() : nullptr;
          auroreengine::gui_renderer font_ctx(renderer.get_command_buffer(), renderer.get_frame(), renderer.get_render_pass(),
              renderer.frame_size, play != nullptr ? play : renderer.get_font_renderer(),
              renderer.get_image_renderer(), renderer.get_simple_renderer());
          const float base_px = brand_ == openxmb::xmb::GamebootBrand::ps3 ? 92.0F : 118.0F;
          float pixels = base_px * unit * scale;
          const float max_width = w * 0.68F * scale;
          const float measured = font_ctx.text_width_pixels(wordmark, pixels);
          if(measured > max_width && measured > 1.0F) pixels *= max_width / measured;
          const float x = w * 0.5F - font_ctx.text_width_pixels(wordmark, pixels) * 0.5F;
          const float baseline = h * 0.5F + pixels * 0.36F;
          const float r = 4.0F * unit;
          for(const auto& offset : std::array<glm::vec2, 4>{{{-r, 0}, {r, 0}, {0, -r}, {0, r}}})
            font_ctx.draw_text_pixels(wordmark, x + offset.x, baseline + offset.y, pixels,
                                      {0.92F, 0.96F, 1.0F, alpha * 0.10F}, 0.0F, 1.0F);
          font_ctx.draw_text_pixels(wordmark, x, baseline, pixels, {1.0F, 1.0F, 1.0F, alpha}, 0.0F, 0.35F);
        }
      }
    }
    if(!ps2_logo_on_black && s.black_alpha > 0.0)
      renderer.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, static_cast<float>(s.black_alpha)});
  }

  // Seconds since launch; the visual harness advances it one frame per tick
  // or pins an exact timestamp when OPENXMB_FIXED_GAMEBOOT_SECONDS is set.
  [[nodiscard]] double elapsed() const {
    if(const char* fixed_env = std::getenv("OPENXMB_FIXED_GAMEBOOT_SECONDS"); fixed_env && *fixed_env) {
      char* end = nullptr;
      const double val = std::strtod(fixed_env, &end);
      if(end != fixed_env && std::isfinite(val) && val >= 0.0) return val;
    }
    if(const auto fixed = openxmb::harness::frame_seconds())
      return static_cast<double>(ticks_) * *fixed;
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
  }

private:
  static constexpr double kMaxBlackHold = 15.0;
  [[nodiscard]] bool has_ps2_disc_logo() const noexcept {
    return brand_ == openxmb::xmb::GamebootBrand::ps2_native && logo_texture_ != nullptr;
  }
  [[nodiscard]] openxmb::xmb::GamebootSample sample() const {
    return openxmb::xmb::sample_gameboot(
        elapsed(),
        openxmb::xmb::gameboot_is_emulator_native(brand_),
        pack_.style == openxmb::xmb::BootStyle::prototype_090,
        has_ps2_disc_logo());
  }

  void play_cue() {
    std::vector<std::filesystem::path> candidates;
    if(!pack_.audio_path.empty()) candidates.push_back(pack_.audio_path);
    candidates.push_back(config::CONFIG.asset_directory / "sounds/NSE.startup.GameBoot.wav");
    candidates.push_back(config::CONFIG.asset_directory / "sounds/gameboot.wav");
    candidates.push_back(config::CONFIG.asset_directory / "sounds/startup.wav");
    sdl::mix::Chunk* chunk = nullptr;
    std::string loaded_path;
    for(const auto& candidate : candidates) {
      const auto path = candidate.string();
      chunk = sdl::mix::LoadWAV(path.c_str());
      if(chunk) {
        loaded_path = path;
        break;
      }
    }
    if(!chunk) {
      spdlog::warn("gameboot_overlay: cannot load gameboot sound from {}",
                   (config::CONFIG.asset_directory / "sounds").string());
      return;
    }
    sound_ = chunk;
    const double volume = std::clamp(config::CONFIG.number("audio.master", 100) / 100.0, 0.0, 1.0) *
                          std::clamp(config::CONFIG.number("audio.effects", 100) / 100.0, 0.0, 1.0);
    sdl::mix::VolumeChunk(chunk, static_cast<int>(112 * volume));
    channel_ = sdl::mix::PlayChannel(-1, chunk, 0);
    if(channel_ == -1) {
      spdlog::warn("gameboot_overlay: PlayChannel failed for {}: {}", loaded_path, sdl::mix::GetError());
    } else {
      spdlog::debug("gameboot_overlay: playing {}", loaded_path);
    }
  }

  std::chrono::steady_clock::time_point start_;
  openxmb::xmb::GamebootBrand brand_{openxmb::xmb::GamebootBrand::openxmb};
  std::shared_ptr<auroreengine::texture> logo_texture_;
  openxmb::xmb::BootPack pack_{};
  long long ticks_{0};
  void* sound_{nullptr};
  int channel_{-1};
  bool started_audio_{false};
};

}
