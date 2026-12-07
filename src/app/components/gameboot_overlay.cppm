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
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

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
      if(has_ps2_disc_logo()) {
        play_ps2_cue();
      } else if(!openxmb::xmb::gameboot_is_emulator_native(brand_)) {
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
    if(ps2_logo_on_black) {
      if(logo_texture_ && logo_texture_->loaded.load(std::memory_order_acquire) &&
         logo_texture_->width > 0 && logo_texture_->height > 0) {
        // Authentic PlayStation 2 (rom0:PS2LOGO) boot animation on pure black:
        //   0.48s..1.08s: Anamorphic horizontal light-squeeze + converging electric-blue
        //                 ghost echoes + luminous PS2 cobalt-white flare lock into focus.
        //   1.08s..1.45s: Cobalt-white optical bloom dissipates into razor-sharp white logo.
        //   1.45s..2.22s: Crisp steady hold while PCSX2 fast-boots in parallel.
        //   2.22s..2.72s: Smooth dissolve with subtle horizontal afterimage back to black.
        const double t = elapsed();
        auto unit_d = [](double x, double a, double b) {
          return std::clamp((x - a) / (b - a), 0.0, 1.0);
        };
        auto smoothstep = [](double u) { return u * u * (3.0 - 2.0 * u); };
        auto ease_out_cubic = [](double u) {
          const double inv = 1.0 - u;
          return 1.0 - inv * inv * inv;
        };

        const float unit = h / 1080.0F;
        const float pal_aspect = (logo_texture_->height > 264U) ? 1.15F : 1.0F;
        const float base_w = static_cast<float>(logo_texture_->width) * unit * 0.575F * pal_aspect;
        const float base_h = static_cast<float>(logo_texture_->height) * unit * 0.575F;

        const double u_in = unit_d(t, 0.48, 1.08);
        const double u_lock = ease_out_cubic(u_in);
        const double u_settle = smoothstep(unit_d(t, 1.00, 1.48));
        const double u_out = smoothstep(unit_d(t, 2.22, 2.72));

        // 1. Organic horizontal cobalt-blue & cyan light-streak bloom using the
        //    logo silhouette itself (zero hard rectangular boxes!).
        const float enter_spread = static_cast<float>(1.0 - u_lock);
        const float enter_ghost_a = static_cast<float>(
            smoothstep(unit_d(t, 0.48, 0.78)) * (1.0 - u_settle));
        if(enter_ghost_a > 0.002F) {
          // Wide soft horizontal light-streak bloom pass (stretched horizontally along the wordmark)
          for(int bi = 0; bi < 3; ++bi) {
            const float bf = static_cast<float>(bi + 1);
            const float sw = base_w * (1.20F + 0.55F * bf * (0.45F + 0.55F * enter_spread));
            const float sh = base_h * (0.95F + 0.14F * bf);
            const float ba = enter_ghost_a * (0.16F / bf);
            renderer.draw_image(logo_texture_->imageView.get(),
                                ((w - sw) * 0.5F) / w, ((h - sh) * 0.5F) / h, sw / h, sh / h,
                                {0.20F, 0.58F, 1.00F, ba});
          }
          // 2. Converging electric-blue & cyan ghost echoes (anamorphic squeeze-in)
          const float stretch_x = 1.0F + 0.72F * enter_spread;
          const float squash_y = 1.0F - 0.28F * enter_spread;
          const float shift_px = 145.0F * unit * enter_spread;
          const float gw = base_w * stretch_x;
          const float gh = base_h * squash_y;
          for(int side : {-1, 1}) {
            const float ox = static_cast<float>(side) * shift_px;
            renderer.draw_image(logo_texture_->imageView.get(),
                                ((w - gw) * 0.5F + ox) / w, ((h - gh) * 0.5F) / h, gw / h, gh / h,
                                {0.25F, 0.62F, 1.00F, enter_ghost_a * 0.42F});
            renderer.draw_image(logo_texture_->imageView.get(),
                                ((w - gw) * 0.5F + ox * 0.45F) / w, ((h - gh) * 0.5F) / h, gw / h, gh / h,
                                {0.60F, 0.85F, 1.00F, enter_ghost_a * 0.34F});
          }
          // Expanding optical bloom halo right at lock-in
          const float bloom_s = 1.0F + 0.14F * static_cast<float>(u_settle);
          const float bw = base_w * bloom_s;
          const float bh = base_h * bloom_s;
          renderer.draw_image(logo_texture_->imageView.get(),
                              ((w - bw) * 0.5F) / w, ((h - bh) * 0.5F) / h, bw / h, bh / h,
                              {0.52F, 0.80F, 1.00F, enter_ghost_a * 0.26F});
        }

        // 3. Main razor-sharp PlayStation 2 wordmark (anamorphic settle -> crisp hold -> dissolve)
        const float main_alpha = static_cast<float>(
            smoothstep(unit_d(t, 0.56, 1.04)) * (1.0 - u_out));
        if(main_alpha > 0.002F) {
          const float sx = (1.0F + 0.28F * enter_spread) * (1.0F + 0.07F * static_cast<float>(u_out));
          const float sy = (1.0F - 0.14F * enter_spread) * (1.0F + 0.03F * static_cast<float>(u_out));
          const float lw = base_w * sx;
          const float lh = base_h * sy;
          // Cool cobalt tint smoothly transitions to pure crisp white on lock-in
          const float tint = static_cast<float>(1.0 - u_settle) * 0.35F;
          renderer.draw_image(logo_texture_->imageView.get(),
                              ((w - lw) * 0.5F) / w, ((h - lh) * 0.5F) / h, lw / h, lh / h,
                              {1.0F - tint * 0.55F, 1.0F - tint * 0.20F, 1.0F, main_alpha});
          // Soft horizontal exit shimmer during fade-out
          if(u_out > 0.01 && u_out < 0.99) {
            const float exit_s = 1.0F + 0.14F * static_cast<float>(u_out);
            const float ew = lw * exit_s;
            const float eh = lh * (1.0F - 0.06F * static_cast<float>(u_out));
            renderer.draw_image(logo_texture_->imageView.get(),
                                ((w - ew) * 0.5F) / w, ((h - eh) * 0.5F) / h, ew / h, eh / h,
                                {0.42F, 0.72F, 1.00F, main_alpha * static_cast<float>(u_out) * 0.32F});
          }
        }
      }
    } else if(s.logo_alpha > 0.001) {
      const float unit = h / 1080.0F;
      const float scale = static_cast<float>(s.logo_scale);
      const float alpha = static_cast<float>(s.logo_alpha);
      if(logo_texture_ && logo_texture_->loaded.load(std::memory_order_acquire) &&
         logo_texture_->width > 0 && logo_texture_->height > 0) {
        const float lw = static_cast<float>(logo_texture_->width) * unit * scale;
        const float lh = static_cast<float>(logo_texture_->height) * unit * scale;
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

  void play_ps2_cue() {
    // Allow user-supplied authentic PS2 boot sound (WAV/OGG) in user data or assets;
    // otherwise synthesize a clean crystalline PS2-style resonant chime synced to the
    // 0.48s..1.08s logo lock-in so PS2 launches never feel silent.
    const std::vector<std::filesystem::path> candidates{
        config::CONFIG.asset_directory / "sounds/ps2_gameboot.wav",
        config::CONFIG.asset_directory / "sounds/ps2_gameboot.ogg",
    };
    sdl::mix::Chunk* chunk = nullptr;
    for(const auto& candidate : candidates) {
      if(std::filesystem::is_regular_file(candidate)) {
        chunk = sdl::mix::LoadWAV(candidate.string().c_str());
        if(chunk) break;
      }
    }
    if(!chunk) {
      // Synthesize a 2.6s 44.1 kHz 16-bit stereo WAV in memory:
      // gentle rising air-whoosh into a shimmering crystalline glass chord at t=0.52s
      // with airy stereo chorus and long smooth decay.
      constexpr std::uint32_t kRate = 44100;
      constexpr std::uint32_t kFrames = kRate * 26u / 10u;
      constexpr std::uint32_t kDataBytes = kFrames * 4u;
      std::vector<std::uint8_t> wav(44u + kDataBytes, 0);
      auto put32 = [&](std::size_t off, std::uint32_t v) {
        wav[off + 0] = static_cast<std::uint8_t>(v & 0xFFu);
        wav[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
        wav[off + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
        wav[off + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
      };
      auto put16 = [&](std::size_t off, std::uint16_t v) {
        wav[off + 0] = static_cast<std::uint8_t>(v & 0xFFu);
        wav[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
      };
      std::memcpy(wav.data() + 0, "RIFF", 4); put32(4, 36u + kDataBytes);
      std::memcpy(wav.data() + 8, "WAVE", 4);
      std::memcpy(wav.data() + 12, "fmt ", 4); put32(16, 16u);
      put16(20, 1u); put16(22, 2u); put32(24, kRate); put32(28, kRate * 4u);
      put16(32, 4u); put16(34, 16u);
      std::memcpy(wav.data() + 36, "data", 4); put32(40, kDataBytes);

      constexpr double kTwoPi = 6.28318530717958647692;
      // Luminous fifth/ninth shimmer chord (D3, A3, E4, A4, C#5, F#5)
      constexpr std::array<double, 6> kFreqs{146.83, 220.00, 329.63, 440.00, 554.37, 739.99};
      constexpr std::array<double, 6> kGains{0.24, 0.22, 0.18, 0.15, 0.11, 0.08};
      for(std::uint32_t i = 0; i < kFrames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kRate);
        // Swell arrives at t=0.45s, peaks at t=0.82s, long airy tail through t=2.55s
        const double onset = std::clamp((t - 0.42) / 0.22, 0.0, 1.0);
        const double attack = onset * onset * (3.0 - 2.0 * onset);
        const double decay = (t > 0.55) ? std::exp(-(t - 0.55) * 1.65) : 1.0;
        const double tail_cut = 1.0 - std::clamp((t - 2.30) / 0.28, 0.0, 1.0);
        const double env = attack * decay * tail_cut;
        // Soft low resonant bloom at t=0.48s
        const double sub_env = std::clamp((t - 0.35) / 0.18, 0.0, 1.0) * std::exp(-std::max(0.0, t - 0.50) * 2.8);
        double L = std::sin(kTwoPi * 73.42 * t) * sub_env * 0.26;
        double R = L;
        for(std::size_t h_i = 0; h_i < kFreqs.size(); ++h_i) {
          const double f = kFreqs[h_i];
          const double detune = 0.0028 * static_cast<double>(h_i + 1);
          const double shimmer = 1.0 + 0.18 * std::sin(kTwoPi * (1.8 + 0.4 * static_cast<double>(h_i)) * t);
          L += std::sin(kTwoPi * (f * (1.0 - detune)) * t) * kGains[h_i] * shimmer * env;
          R += std::sin(kTwoPi * (f * (1.0 + detune)) * t) * kGains[h_i] * shimmer * env;
        }
        const auto sL = static_cast<std::int16_t>(std::clamp(L, -0.95, 0.95) * 32000.0);
        const auto sR = static_cast<std::int16_t>(std::clamp(R, -0.95, 0.95) * 32000.0);
        const std::size_t off = 44u + static_cast<std::size_t>(i) * 4u;
        put16(off, static_cast<std::uint16_t>(sL));
        put16(off + 2u, static_cast<std::uint16_t>(sR));
      }
      if(auto* rw = sdl::RWFromConstMem(wav.data(), static_cast<int>(wav.size()))) {
        chunk = sdl::mix::LoadWAV_RW(rw, 1);
      }
    }
    if(!chunk) return;
    sound_ = chunk;
    const double volume = std::clamp(config::CONFIG.number("audio.master", 100) / 100.0, 0.0, 1.0) *
                          std::clamp(config::CONFIG.number("audio.effects", 100) / 100.0, 0.0, 1.0);
    sdl::mix::VolumeChunk(chunk, static_cast<int>(112 * volume));
    channel_ = sdl::mix::PlayChannel(-1, chunk, 0);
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
