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
#include <atomic>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "openxmb/desktop/library.hpp"
#include "openxmb/harness_clock.hpp"
#include "openxmb/xmb/boot_pack.hpp"
#include "openxmb/xmb/gameboot_logo.hpp"
#include "openxmb/xmb/gameboot_timeline.hpp"
#include "openxmb/xmb/ps2_logo_intro.hpp"
#include "openxmb/xmb/ps2_logo_sound.hpp"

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
      openxmb::xmb::BootPack pack = {},
      std::vector<std::shared_ptr<auroreengine::texture>> ps2_intro = {},
      std::shared_ptr<auroreengine::texture> ps2_wordmark = {},
      std::shared_ptr<const std::atomic<bool>> ps2_intro_done = {},
      std::vector<std::shared_ptr<auroreengine::texture>> psp_video = {},
      double psp_fps = 29.97,
      std::optional<std::vector<std::uint8_t>> psp_wav = {})
      : start_(start), brand_(brand), logo_texture_(std::move(logo_texture)), ps2_intro_(std::move(ps2_intro)),
        ps2_wordmark_(std::move(ps2_wordmark)), ps2_intro_done_(std::move(ps2_intro_done)),
        psp_video_(std::move(psp_video)), psp_fps_(psp_fps), pack_(std::move(pack)),
        psp_wav_(std::move(psp_wav)) {
    if(has_ps2_disc_logo()) {
      const std::string pcsx2_pref = config::CONFIG.preference("runner.pcsx2.path");
      std::filesystem::path pcsx2(std::u8string(pcsx2_pref.begin(), pcsx2_pref.end()));
      ps2_sound_ = std::async(std::launch::async, [pcsx2]() -> std::optional<std::vector<std::uint8_t>> {
        try {
          const auto dirs = openxmb::desktop::pcsx2_data_directories(pcsx2);
          return openxmb::xmb::load_ps2_logo_sound_wav(dirs);
        } catch(const std::exception&) {
          return std::nullopt;
        }
      });
    }
  }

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
    if(black_since_ < 0.0) return false;
    // Launching can stall the shell, which would freeze whatever frame came
    // last. Let black reach the screen first, unless nothing is being drawn.
    return black_frames_ >= 4 || elapsed() - black_since_ > 0.5;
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
      if(has_ps2_disc_logo()) {
        if(logo_clock() >= openxmb::xmb::GamebootTimeline::ps2_logo_onset) {
          started_audio_ = true;
          play_ps2_cue();
        }
      } else if(brand_ == openxmb::xmb::GamebootBrand::psp) {
        started_audio_ = true;
        play_psp_cue();
      } else {
        started_audio_ = true;
        if(!openxmb::xmb::gameboot_is_emulator_native(brand_)) play_cue();
      }
    }
    const auto s = sample();
    if(!s.finished || s.black_alpha < 1.0) return result::success;
    if(black_since_ < 0.0) black_since_ = elapsed();
    // After anim_gameboot_Finished: hold black while the launched game is
    // still bringing up its window (the shell drops the hand-off once the
    // game covers it, fails or times out) and while the cue still plays.
    const bool waiting = host != nullptr && host->launch_pending();
    const bool cue_playing = !openxmb::xmb::gameboot_is_emulator_native(brand_) &&
        channel_ >= 0 && sdl::mix::Playing(channel_) &&
        elapsed() < std::max(openxmb::xmb::GamebootTimeline::cue, cue_length_) + 0.1;
    if((waiting || cue_playing) && elapsed() < kMaxBlackHold) return result::success;
    return result::close;
  }
  result on_action(action) override { return result::success; }

  void render(auroreengine::gui_renderer& renderer, shell* host) override {
    const auto s = sample();
    if(s.finished && s.black_alpha >= 1.0) ++black_frames_;
    const float w = static_cast<float>(renderer.frame_size.width);
    const float h = static_cast<float>(renderer.frame_size.height);
    const bool ps2_logo_on_black = has_ps2_disc_logo();
    // For PS2 disc logo mode, the black screen drops first so the authentic
    // PlayStation 2 disc logo renders cleanly on pure black (just like PS2/PS3).
    if(ps2_logo_on_black && s.black_alpha > 0.0)
      renderer.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, static_cast<float>(s.black_alpha)});
    if(brand_ == openxmb::xmb::GamebootBrand::psp && !psp_video_.empty()) {
      const double t = elapsed();
      const std::size_t idx = std::min(psp_video_.size() - 1,
          static_cast<std::size_t>(std::max(0.0, t * psp_fps_)));
      const auto& frame = psp_video_[idx];
      if(frame && frame->loaded.load(std::memory_order_acquire) && frame->width > 0 && frame->height > 0) {
        // Aspect-cover 480x272 PSP gameboot video cleanly across 16:9/3:2 viewports (eliminates 4px pillarboxes on 1080p).
        const float fade_in = static_cast<float>(std::clamp(t / 0.18, 0.0, 1.0));
        const float fade_out = static_cast<float>(1.0 - s.black_alpha);
        const float alpha = std::clamp(fade_in * fade_out, 0.0F, 1.0F);
        const float aspect = static_cast<float>(frame->width) / static_cast<float>(frame->height);
        float dw = w, dh = w / aspect;
        if(dh < h) { dh = h; dw = h * aspect; }
        renderer.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, fade_in});
        renderer.draw_image(auroreengine::rhi::texture_ref(*frame),
                            ((w - dw) * 0.5F) / w, ((h - dh) * 0.5F) / h,
                            dw / h, dh / h, {1.0F, 1.0F, 1.0F, alpha});
        // Real PSP firmware composites the genuine Sony tex_psp_logo from
        // opening_plugin.rco over the bright white wash of gameboot.pmf (t ~ 0.85..2.35s).
        if(t >= 0.78 && t <= 2.48) {
          const float logo_in = static_cast<float>(std::clamp((t - 0.78) / 0.28, 0.0, 1.0));
          const float logo_out = static_cast<float>(std::clamp((2.48 - t) / 0.25, 0.0, 1.0));
          const float logo_a = std::clamp(logo_in * logo_out * fade_out, 0.0F, 1.0F);
          if(logo_a > 0.001F) {
            const float unit = h / 1080.0F;
            if(logo_texture_ && logo_texture_->loaded.load(std::memory_order_acquire) &&
               logo_texture_->width > 0 && logo_texture_->height > 0) {
              // PSP native canvas is 480x272 (exact 1/4 linear of 1920x1080);
              // tex_psp_logo is 260x80 and displays at ~1:1 native PSP texels (~4x at 1080p).
              const float psp_scale = 3.6F * unit;
              const float lw = static_cast<float>(logo_texture_->width) * psp_scale;
              const float lh = static_cast<float>(logo_texture_->height) * psp_scale;
              renderer.draw_image(auroreengine::rhi::texture_ref(*logo_texture_),
                                  ((w - lw) * 0.5F) / w, ((h - lh) * 0.5F) / h,
                                  lw / h, lh / h, {1.0F, 1.0F, 1.0F, logo_a});
            } else {
              auto* play = host != nullptr ? host->wordmark_font() : nullptr;
              auroreengine::gui_renderer font_ctx(renderer.commands(), renderer.get_frame(),
                  renderer.frame_size, play != nullptr ? play : renderer.get_font_renderer(),
                  renderer.get_image_renderer(), renderer.get_simple_renderer());
              const float main_px = 132.0F * unit;
              const std::string_view psp_mark = "PSP";
              const float mw = font_ctx.text_width_pixels(psp_mark, main_px);
              const float mx = w * 0.5F - mw * 0.5F;
              const float my = h * 0.495F + main_px * 0.22F;
              font_ctx.draw_text_pixels(psp_mark, mx, my, main_px, {0.10F, 0.11F, 0.13F, logo_a}, 0.0F, 0.0F);
              const float sub_px = 28.0F * unit;
              const std::string_view psp_sub = "PlayStation\xC2\xAEPortable";
              const float sw = renderer.text_width_pixels(psp_sub, sub_px);
              renderer.draw_text_pixels(psp_sub, w * 0.5F - sw * 0.5F, my + 48.0F * unit, sub_px,
                                        {0.18F, 0.19F, 0.22F, logo_a * 0.92F}, 0.0F, 0.0F);
            }
          }
        }
        if(s.black_alpha > 0.0)
          renderer.draw_rect({0.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 0.0F, 0.0F, static_cast<float>(s.black_alpha)});
        return;
      }
    }
    if(ps2_logo_on_black) {
      if(logo_texture_ && logo_texture_->loaded.load(std::memory_order_acquire) &&
         logo_texture_->width > 0 && logo_texture_->height > 0) {
        if(s.logo_alpha > 0.0) draw_ps2_logo(renderer, w, h, logo_clock() - openxmb::xmb::GamebootTimeline::ps2_logo_onset);
      }
    } else if(s.logo_alpha > 0.001) {
      const float unit = h / 1080.0F;
      const float scale = static_cast<float>(s.logo_scale);
      const float alpha = static_cast<float>(s.logo_alpha);
      if(logo_texture_ && logo_texture_->loaded.load(std::memory_order_acquire) &&
         logo_texture_->width > 0 && logo_texture_->height > 0) {
        // Drawn at 1080p size, shrunk if it would crowd the screen.
        const float fit = std::min({1.0F, w * 0.68F / (static_cast<float>(logo_texture_->width) * unit),
                                    h * 0.40F / (static_cast<float>(logo_texture_->height) * unit)});
        const float lw = static_cast<float>(logo_texture_->width) * unit * scale * fit;
        const float lh = static_cast<float>(logo_texture_->height) * unit * scale * fit;
        renderer.draw_image(auroreengine::rhi::texture_ref(*logo_texture_),
                            ((w - lw) * 0.5F) / w, ((h - lh) * 0.5F) / h, lw / h, lh / h,
                            {1.0F, 1.0F, 1.0F, alpha});
      } else {
        // Fallback wordmark (commanding OpenXMB title for PC/Steam/apps, matching
        // the PlayStation 3 / System Information screen visual scale; PLAYSTATION 3
        // if PS3 firmware custom_render_plugin.rco is unavailable).
        const std::string fallback_owned = !pack_.wordmark.empty() && (pack_.branded || brand_ == openxmb::xmb::GamebootBrand::openxmb)
            ? pack_.wordmark
            : std::string(openxmb::xmb::gameboot_fallback_wordmark(brand_));
        const std::string_view wordmark = fallback_owned;
        if(!wordmark.empty()) {
          auto* play = host != nullptr ? host->wordmark_font() : nullptr;
          auroreengine::gui_renderer font_ctx(renderer.commands(), renderer.get_frame(),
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
  double black_since_ = -1.0; // elapsed() when the screen went fully black
  int black_frames_ = 0;      // fully black frames drawn since
  // The loaded gameboot cue's length; the black hold waits for it to end.
  double cue_length_ = 0.0;
  [[nodiscard]] bool has_ps2_disc_logo() const noexcept {
    return brand_ == openxmb::xmb::GamebootBrand::ps2_native && logo_texture_ != nullptr;
  }
  // The BIOS intro frames are rendered and uploaded while the crossbar fades,
  // which takes about 0.6 s, a little longer than the fade to black. The PS2
  // logo screen waits on black for them, up to kPs2IntroMaxWait, so the smoke
  // plays from its start instead of being skipped. The wait is decided once;
  // afterwards the logo's clock runs that much behind elapsed().
  static constexpr double kPs2IntroMaxWait = 0.5;
  [[nodiscard]] bool ps2_intro_ready() const {
    return !ps2_intro_.empty() && std::all_of(ps2_intro_.begin(), ps2_intro_.end(), [](const auto& f) {
      return f && f->loaded.load(std::memory_order_acquire);
    });
  }
  [[nodiscard]] static bool real_time_clock() {
    const char* pinned = std::getenv("OPENXMB_FIXED_GAMEBOOT_SECONDS");
    return !(pinned && *pinned) && !openxmb::harness::frame_seconds();
  }
  [[nodiscard]] double logo_clock() const {
    const double t = elapsed();
    if(!has_ps2_disc_logo() || ps2_intro_.empty() || !real_time_clock()) return t;
    constexpr double onset = openxmb::xmb::GamebootTimeline::ps2_logo_onset;
    if(!ps2_logo_delay_) {
      if(t < onset) return t;
      const bool gave_up = (ps2_intro_done_ && ps2_intro_done_->load(std::memory_order_acquire)) || t - onset >= kPs2IntroMaxWait;
      if(!ps2_intro_ready() && !gave_up) return onset - 1e-3;
      ps2_logo_delay_ = t - onset;
    }
    return t - *ps2_logo_delay_;
  }
  [[nodiscard]] openxmb::xmb::GamebootSample sample() const {
    return openxmb::xmb::sample_gameboot(
        logo_clock(),
        openxmb::xmb::gameboot_is_emulator_native(brand_),
        pack_.style == openxmb::xmb::BootStyle::prototype_090,
        has_ps2_disc_logo());
  }

  // The rom0:PS2LOGO screen. The smoke that turns into the wordmark is
  // rendered ahead of time from the vector keyframes in the user's BIOS (see
  // ps2_logo_intro.hpp), one texture per 60 Hz tick; the disc's own logo then
  // slides in over it from slightly up-left, as on the console. t counts from
  // the first lit frame. The logo's ink spans 61% of the 4:3 picture's width,
  // centred at 49% of its height; disc logos are wider on screen than in
  // their image (PAL by 1.57x, NTSC by 1.23x).
  void draw_ps2_logo(auroreengine::gui_renderer& renderer, float w, float h, double t) const {
    if(t < 0.0) return;
    namespace x = openxmb::xmb;
    const auto unit = [](double v, double a, double b) { return std::clamp((v - a) / (b - a), 0.0, 1.0); };
    const double tick = x::kPs2IntroVisibleTick + t * x::kPs2IntroTicksPerSecond;
    const auto lit = static_cast<float>(unit(tick, x::kPs2IntroVisibleTick, x::kPs2IntroVisibleTick + 2.0));
    // Ink box of Sony's disc logo images: PAL 344x71 ink x 5..335, full height;
    // NTSC 384x64 ink x 5..335, y 2..61.
    const bool pal = logo_texture_->height > 264U;
    const float ink_w = pal ? 331.0F / 344.0F : 331.0F / 384.0F;
    const float ink_h = pal ? 1.0F : 60.0F / 64.0F;
    const float ink_cx = pal ? 340.0F / 688.0F : 341.0F / 768.0F;
    // On-screen ink box: PAL measured on a PCSX2 capture, NTSC on console footage.
    const float iw = h * (4.0F / 3.0F) * (pal ? 0.621F : 0.6135F);
    const float ih = h * (pal ? 0.138F : 0.121F);
    const float tw = iw / ink_w, th = ih / ink_h;   // whole texture on screen
    const float cx = w * 0.5F, cy = h * (pal ? 0.498F : 0.492F);
    const auto draw = [&](auto view, float dw, float dh, float dx, float dy, glm::vec4 colour) {
      renderer.draw_image(view, (cx - dw * 0.5F + dx) / w, (cy - dh * 0.5F + dy) / h, dw / h, dh / h, colour);
    };
    // Decided once, on the first lit frame: frames that finish rendering
    // later are skipped rather than cutting in halfway through. A pinned
    // harness clock has no real first frame, so it just waits for them.
    const bool ready = ps2_intro_ready();
    const bool real_time = real_time_clock();
    if(!ps2_intro_shown_ && real_time) ps2_intro_shown_ = ready;
    const bool have_intro = real_time ? *ps2_intro_shown_ : ready;
    if(have_intro) {
      // Frames cover the 4:3 picture centred on the ink box; blend between
      // neighbouring ticks and let the last one die away over two ticks.
      const double pos = std::clamp(tick - x::kPs2IntroFirstTick, 0.0, static_cast<double>(ps2_intro_.size() - 1));
      const auto k = static_cast<std::size_t>(pos);
      const auto frac = static_cast<float>(pos - static_cast<double>(k));
      const auto fade = static_cast<float>(1.0 - unit(tick, x::kPs2IntroLastTick, x::kPs2IntroLastTick + 2.0));
      const float pw = h * (4.0F / 3.0F);
      if(fade * lit > 0.002F) {
        draw(auroreengine::rhi::texture_ref(*ps2_intro_[k]), pw, h, 0.0F, 0.0F, {1.0F, 1.0F, 1.0F, lit * fade});
        if(frac > 0.0F && k + 1 < ps2_intro_.size())
          draw(auroreengine::rhi::texture_ref(*ps2_intro_[k + 1]), pw, h, 0.0F, 0.0F, {1.0F, 1.0F, 1.0F, lit * fade * frac});
      }
    }
    // The disc's own wordmark, posed as the renderer feeds it into the smoke.
    const auto pose = x::ps2_wordmark_pose(tick);
    // The renderer blends in linear light; pose.alpha is sRGB coverage.
    const float alpha = std::pow(pose.alpha * lit, 2.2F);
    if(alpha <= 0.002F) return;
    const glm::vec4 tint{pose.white, pose.white, pose.white, alpha};
    if(ps2_wordmark_ && ps2_wordmark_->loaded.load(std::memory_order_acquire) && ps2_wordmark_->width > 2 * x::kPs2WordmarkPad) {
      // The BIOS wordmark, filled from its vectors at screen resolution: its
      // ink box is exactly iw x ih, so at full size it lands pixel for pixel.
      const auto pad = static_cast<float>(x::kPs2WordmarkPad);
      const float sx = iw / (static_cast<float>(ps2_wordmark_->width) - 2.0F * pad);
      const float sy = ih / (static_cast<float>(ps2_wordmark_->height) - 2.0F * pad);
      draw(auroreengine::rhi::texture_ref(*ps2_wordmark_), static_cast<float>(ps2_wordmark_->width) * sx * pose.scale,
           static_cast<float>(ps2_wordmark_->height) * sy * pose.scale, pose.dx * iw, pose.dy * iw, tint);
      return;
    }
    // No BIOS: the disc's own logo image.
    const float dx = (0.5F - ink_cx) * tw * pose.scale + pose.dx * iw, dy = pose.dy * iw;
    draw(auroreengine::rhi::texture_ref(*logo_texture_), tw * pose.scale, th * pose.scale, dx, dy, tint);
  }

  void play_psp_cue() {
    // Authentic PSP gameboot ATRAC3+ audio decoded at runtime from the user's
    // own PSP firmware gameboot.pmf; an explicit sounds/psp_gameboot.wav overrides it.
    sdl::mix::Chunk* chunk = nullptr;
    const auto override_path = config::CONFIG.asset_directory / "sounds/psp_gameboot.wav";
    if(std::filesystem::is_regular_file(override_path)) chunk = sdl::mix::LoadWAV(override_path.string().c_str());
    if(!chunk && psp_wav_ && !psp_wav_->empty()) {
      if(auto* rw = sdl::RWFromConstMem(psp_wav_->data(), static_cast<int>(psp_wav_->size())))
        chunk = sdl::mix::LoadWAV_RW(rw, 1);
    }
    if(!chunk) {
      play_cue();
      return;
    }
    sound_ = chunk;
    const double volume = std::clamp(config::CONFIG.number("audio.master", 100) / 100.0, 0.0, 1.0) *
                          std::clamp(config::CONFIG.number("audio.effects", 100) / 100.0, 0.0, 1.0);
    sdl::mix::VolumeChunk(chunk, static_cast<int>(112 * volume));
    channel_ = sdl::mix::PlayChannel(-1, chunk, 0);
    cue_length_ = chunk_seconds(chunk);
  }

  void play_ps2_cue() {
    // The BIOS's own logo chime, rendered from the user's PS2 BIOS (see
    // ps2_logo_sound.hpp); an explicit sounds/ps2_gameboot.wav overrides it.
    sdl::mix::Chunk* chunk = nullptr;
    const auto override_path = config::CONFIG.asset_directory / "sounds/ps2_gameboot.wav";
    if(std::filesystem::is_regular_file(override_path)) chunk = sdl::mix::LoadWAV(override_path.string().c_str());
    if(!chunk && ps2_sound_.valid() &&
       ps2_sound_.wait_for(std::chrono::milliseconds(250)) == std::future_status::ready) {
      ps2_wav_ = ps2_sound_.get();
      if(ps2_wav_) {
        if(auto* rw = sdl::RWFromConstMem(ps2_wav_->data(), static_cast<int>(ps2_wav_->size())))
          chunk = sdl::mix::LoadWAV_RW(rw, 1);
      } else {
        spdlog::info("gameboot_overlay: no PS2 BIOS found, PS2 logo plays silently");
      }
    }
    if(!chunk) return;
    sound_ = chunk;
    const double volume = std::clamp(config::CONFIG.number("audio.master", 100) / 100.0, 0.0, 1.0) *
                          std::clamp(config::CONFIG.number("audio.effects", 100) / 100.0, 0.0, 1.0);
    sdl::mix::VolumeChunk(chunk, static_cast<int>(112 * volume));
    channel_ = sdl::mix::PlayChannel(-1, chunk, 0);
  }

  // How long a loaded chunk plays, from the mixer's output format.
  [[nodiscard]] static double chunk_seconds(const sdl::mix::Chunk* chunk) {
    int frequency = 0, channels = 0;
    std::uint16_t format = 0;
    if(chunk == nullptr || !sdl::mix::QuerySpec(&frequency, &format, &channels) || frequency <= 0 || channels <= 0)
      return 0.0;
    const int bytes = (format & 0xFF) / 8;
    return bytes > 0 ? static_cast<double>(chunk->alen) / (frequency * channels * bytes) : 0.0;
  }

  void play_cue() {
    std::vector<std::filesystem::path> candidates;
    if(!pack_.audio_path.empty()) candidates.push_back(pack_.audio_path);
    if(const auto themed = config::CONFIG.themeSounds.find("gameboot"); themed != config::CONFIG.themeSounds.end())
      candidates.push_back(themed->second);
    if(const auto original = config::CONFIG.soundscape_sound("gameboot")) candidates.push_back(*original);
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
    cue_length_ = chunk_seconds(chunk);
    if(channel_ == -1) {
      spdlog::warn("gameboot_overlay: PlayChannel failed for {}: {}", loaded_path, sdl::mix::GetError());
    } else {
      spdlog::debug("gameboot_overlay: playing {}", loaded_path);
    }
  }

  std::chrono::steady_clock::time_point start_;
  openxmb::xmb::GamebootBrand brand_{openxmb::xmb::GamebootBrand::openxmb};
  std::shared_ptr<auroreengine::texture> logo_texture_;
  std::vector<std::shared_ptr<auroreengine::texture>> ps2_intro_;
  std::shared_ptr<auroreengine::texture> ps2_wordmark_;
  std::shared_ptr<const std::atomic<bool>> ps2_intro_done_;
  std::vector<std::shared_ptr<auroreengine::texture>> psp_video_;
  double psp_fps_{29.97};
  mutable std::optional<bool> ps2_intro_shown_;
  mutable std::optional<double> ps2_logo_delay_;
  openxmb::xmb::BootPack pack_{};
  long long ticks_{0};
  void* sound_{nullptr};
  int channel_{-1};
  bool started_audio_{false};
  std::future<std::optional<std::vector<std::uint8_t>>> ps2_sound_;
  std::optional<std::vector<std::uint8_t>> ps2_wav_;
  std::optional<std::vector<std::uint8_t>> psp_wav_;
};

}
