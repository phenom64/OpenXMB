#include "openxmb/xmb/boot_timeline.hpp"
#include "openxmb/xmb/gameboot_logo.hpp"
#include "openxmb/xmb/gameboot_timeline.hpp"
#include "openxmb/xmb/identity.hpp"
#include "openxmb/xmb/layout.hpp"
#include "openxmb/xmb/ps2_logo_intro.hpp"
#include "openxmb/xmb/ps2_logo_sound.hpp"
#include "openxmb/xmb/boot_layout.hpp"

#include <array>
#include <cstdlib>
#include <span>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

import openxmb.xmb.root_scene;

namespace {

using namespace openxmb::xmb;

void require(bool condition, std::string_view message) {
  if (!condition) {
    throw std::runtime_error(std::string(message));
  }
}

void require_near(double actual, double expected, double tolerance,
                  std::string_view message) {
  if (std::abs(actual - expected) > tolerance) {
    throw std::runtime_error(std::string(message) + ": expected " +
                             std::to_string(expected) + ", got " +
                             std::to_string(actual));
  }
}

void test_layout_transforms() {
  const auto identity = make_layout_transform({1920, 1080});
  require_near(identity.scale_x, 1.0, 1e-12, "identity scale x");
  require_near(identity.scale_y, 1.0, 1e-12, "identity scale y");
  require(identity.point_to_framebuffer({566.0, 289.0}) == Point{566.0, 289.0},
          "identity anchor transform");

  const auto four_three = make_layout_transform({1024, 768});
  require_near(four_three.scale_x, 1024.0 / 1920.0, 1e-12, "4:3 scale");
  require_near(four_three.offset_x, 0.0, 1e-12, "4:3 x offset");
  require_near(four_three.offset_y, 96.0, 1e-12, "4:3 letterbox offset");
  const auto four_three_center =
      four_three.point_to_framebuffer({960.0, 540.0});
  require_near(four_three_center.x, 512.0, 1e-9, "4:3 center x");
  require_near(four_three_center.y, 384.0, 1e-9, "4:3 center y");

  const auto ultrawide = make_layout_transform({2560, 1080});
  require_near(ultrawide.scale_x, 1.0, 1e-12, "21:9 scale");
  require_near(ultrawide.offset_x, 320.0, 1e-12, "21:9 pillarbox offset");
  const auto ultrawide_anchor = ultrawide.point_to_framebuffer({566.0, 289.0});
  require_near(ultrawide_anchor.x, 886.0, 1e-9, "21:9 active category x");
  require_near(ultrawide_anchor.y, 289.0, 1e-9, "21:9 category y");

  const auto portrait = make_layout_transform({1080, 1920});
  require_near(portrait.scale_x, 0.5625, 1e-12, "portrait scale");
  require_near(portrait.offset_x, 0.0, 1e-12, "portrait x offset");
  require_near(portrait.offset_y, 656.25, 1e-12, "portrait letterbox offset");
  const auto portrait_center = portrait.point_to_framebuffer({960.0, 540.0});
  require_near(portrait_center.x, 540.0, 1e-9, "portrait center x");
  require_near(portrait_center.y, 960.0, 1e-9, "portrait center y");
  const auto round_trip =
      portrait.point_to_logical(portrait.point_to_framebuffer({683.0, 515.0}));
  require_near(round_trip.x, 683.0, 1e-9, "layout round trip x");
  require_near(round_trip.y, 515.0, 1e-9, "layout round trip y");
}

void test_boot_timeline() {
  static_assert(kStartupIdentity == "Syndromatic Limited Bharat Britannia");
  static_assert(kStartupIdentity.find("PS3") == std::string_view::npos);

  const auto wave_start = sample_boot_timeline(BootMilestones::wave_emerge_seconds);
  require_near(wave_start.wave_boot_time_seconds, 0.0, 1e-12,
               "wave start time");
  require_near(wave_start.wave_gain, 0.0, 1e-12, "wave start gain");
  const auto wave_speed = [](double time) {
    constexpr double step = 0.0001;
    return (sample_boot_timeline(time + step).wave_boot_time_seconds -
            sample_boot_timeline(time - step).wave_boot_time_seconds) / (2 * step);
  };
  require(wave_speed(0.31) > 1.9 && wave_speed(0.31) < 2.1,
          "startup wave emerges already flowing at about twice the regular speed");
  require(wave_speed(2.2) > 3.1, "startup wave peaks as the identity arrives");
  require(wave_speed(3.8) > 1.7, "startup wave eases before settling");
  require_near(wave_speed(8.0), 1.0, 1e-8,
               "startup wave settles to the regular speed");
  for (const double boundary : {0.3, 2.2, 4.3, 7.665, 16.9}) {
    const auto before = sample_boot_timeline(boundary - 0.00001);
    const auto after = sample_boot_timeline(boundary + 0.00001);
    require(after.wave_boot_time_seconds >= before.wave_boot_time_seconds &&
                after.wave_boot_time_seconds - before.wave_boot_time_seconds < 0.0001,
            "wave phase stays continuous across startup milestones");
  }
  require_near(sample_boot_timeline(2.2).background_exposure_top, 0.0, 1e-12,
               "boot background stays black until the identity arrives");
  require(sample_boot_timeline(3.6).background_exposure_top >
              sample_boot_timeline(3.6).background_exposure_bottom,
          "boot background top leads the bottom like the firmware");
  require(sample_boot_timeline(6.0).background_exposure_top > 1.0,
          "boot background top briefly overshoots");
  require_near(sample_boot_timeline(7.2).background_exposure_top, 1.0, 1e-12,
               "boot background reaches steady exposure");
  require_near(sample_boot_timeline(7.2).customise, 0.0, 1e-12,
               "boot shows the month's standard colour");
  require(sample_boot_timeline(17.0).customise > 0.0 &&
              sample_boot_timeline(17.0).customise < 1.0,
          "user colour blends in while the menu reveals");
  require_near(sample_boot_timeline(18.5).customise, 1.0, 1e-12,
               "user colour and time of day fully applied after the reveal");

  require_near(sample_boot_timeline(BootMilestones::identity_in_seconds).identity_opacity, 0.0, 1e-12,
               "identity starts at identity_in_seconds");
  const auto partial_identity = sample_boot_timeline(2.05);
  require(partial_identity.identity_gradient[0] > partial_identity.identity_gradient[1] + 0.15 &&
              partial_identity.identity_gradient[1] > partial_identity.identity_gradient[2] + 0.15,
          "identity sweeps left-to-right during reveal");
  const auto identity_full = sample_boot_timeline(3.5);
  require_near(identity_full.identity_opacity, 1.0, 1e-12,
               "identity full at 3.5s");
  require_near(identity_full.identity_blur_px, 0.0, 1e-12,
               "identity sharp at 3.5s");
  require_near(sample_boot_timeline(2.5).identity_glow, 1.0, 1e-12, "the identity glows while it writes on");
  require(sample_boot_timeline(3.4).identity_glow > 0.1 && sample_boot_timeline(3.4).identity_glow < 0.9,
          "the glow eases away once the identity is written");
  require_near(sample_boot_timeline(3.95).identity_glow, 0.0, 1e-12, "the glow is gone before the identity fades");
  require_near(sample_boot_timeline(0.5).identity_glow, 0.0, 1e-12, "no glow before the identity appears");
  require_near(sample_boot_timeline(4.05).identity_opacity, 1.0, 1e-12,
               "identity fade starts at 4.05s");
  const auto partial_exit = sample_boot_timeline(4.75);
  require(partial_exit.identity_gradient[0] < partial_exit.identity_gradient[1] - 0.15 &&
              partial_exit.identity_gradient[1] < partial_exit.identity_gradient[2] - 0.15,
          "identity dissolves left-to-right during fade-out");
  require_near(sample_boot_timeline(BootMilestones::identity_out_seconds).identity_opacity, 0.0, 1e-12,
               "identity gone at identity_out_seconds");

  require_near(sample_boot_timeline(7.665).warning_opacity, 1.0, 1e-12,
               "warning hard cut in");
  require_near(sample_boot_timeline(12.53).warning_opacity, 0.0, 1e-12,
               "warning hard cut out");
  require(sample_boot_timeline(8.0).warning_backdrop_blur_px > 6.49,
          "warning backdrop reaches 6.5px blur");

  require_near(sample_boot_timeline(15.9).ui_reveal, 0.0, 1e-12,
               "UI reveal starts at 15.9s");
  const auto complete = sample_boot_timeline(16.9);
  require_near(complete.ui_reveal, 1.0, 1e-12, "UI reveal completes at 16.9s");
  require(complete.complete, "boot completes at 16.9s");

  double previous_wave = 0.0;
  double previous_ui = 0.0;
  for (int tick = 0; tick <= 1690; ++tick) {
    const auto sample = sample_boot_timeline(static_cast<double>(tick) / 100.0);
    require(sample.wave_gain + 1e-12 >= previous_wave,
            "wave gain is monotonic");
    require(sample.ui_reveal + 1e-12 >= previous_ui, "UI reveal is monotonic");
    previous_wave = sample.wave_gain;
    previous_ui = sample.ui_reveal;
  }

  BootTimeline timeline;
  require(timeline.sample(0.0).effect == BootEffect::play_startup_cue,
          "first tick requests startup cue");
  require(timeline.sample(0.1).effect == BootEffect::none,
          "startup cue is once-only");
  const auto skipped = timeline.skip(3.0);
  require(skipped.complete && skipped.skipped,
          "skip transitions to complete state");
  require_near(skipped.identity_opacity, 0.0, 1e-12, "skip hides identity");
  require_near(skipped.warning_opacity, 0.0, 1e-12, "skip hides warning");
  require_near(skipped.ui_reveal, 1.0, 1e-12, "skip reveals UI");
  require_near(skipped.customise, 1.0, 1e-12, "skip lands on the user's colour");

  BootTimeline warning;
  require(!warning.dismiss_warning(3.0), "confirm cannot skip the identity intro");
  const auto warning_before = warning.sample(8.0);
  require(warning.dismiss_warning(8.0), "visible warning accepts dismissal");
  const auto dismissed = warning.sample(8.0);
  require_near(dismissed.warning_opacity, 0.0, 1e-12, "dismissal hides warning");
  require_near(dismissed.warning_backdrop_blur_px, 0.0, 1e-12,
               "dismissal releases the warning backdrop");
  require_near(dismissed.ui_reveal, 0.0, 1e-12,
               "dismissal starts, rather than bypasses, UI reveal");
  require_near(dismissed.wave_boot_time_seconds, warning_before.wave_boot_time_seconds,
               1e-12, "warning dismissal never jumps wave motion");
  require(!warning.dismiss_warning(8.1), "repeated confirm cannot restart UI reveal");
  require_near(warning.sample(8.5).ui_reveal, 0.5, 1e-12,
               "dismissed warning reveals UI over one second");
  require(warning.sample(9.0).complete, "dismissal completes early");
  require(!warning.dismiss_warning(20.0), "completed boot ignores warning dismissal");
  warning.reset();
  require_near(warning.sample(8.0).warning_opacity, 1.0, 1e-12,
               "reset restores normal warning timing");
}

void test_boot_text_layout() {
  require_near(kBootIdentityRightX, 1764.0 / 1920.0, 1e-12,
               "identity right edge follows xmb-web logo gap");
  require_near(kBootIdentityCenterY, 530.0 / 1080.0, 1e-12,
               "identity vertical center follows xmb-web logo center");
  require_near(kBootIdentityMaxWidth, 0.365, 1e-12,
               "identity text is fitted to the xmb-web logo box width");
  require_near(kBootNativeTextMeasureToVisualScale, 0.5, 1e-12,
               "boot overlay compensates the native renderer's 2x text measure");
  require(kBootIdentityBaseSize > 0.08 && kBootIdentityBaseSize < 0.09,
          "identity text is a slightly smaller one-line xmb-web logo fit");

  const auto identity =
      place_startup_identity_text({.width = 0.52, .height = 0.07});
  require_near(identity.x, 1764.0/1920.0-0.52, 1e-12,
               "identity text is right-aligned to the xmb-web logo gap");
  require_near(identity.y, 530.0/1080.0-0.035, 1e-12,
               "identity text is vertically centered on the xmb-web logo");

  constexpr std::array<double, 4> warning_widths{{0.31, 0.64, 0.58, 0.51}};
  const auto warning = place_boot_warning_block(warning_widths);
  require_near(warning.x, 0.18, 1e-12,
               "warning block is centered by its longest line");
  require_near(warning.first_top_y, 0.43703703703703706, 1e-12,
               "warning block top is vertically centered by line count and pitch");
  require_near(kBootWarningReferenceFontSize, 24.0 / 1080.0, 1e-12,
               "warning records the xmb-web 24px reference size");
  require(warning.font_size > 0.045,
          "warning draw size compensates native glyph scale");
  require_near(warning.line_pitch, 34.0 / 1080.0, 1e-12,
               "warning line pitch matches xmb-web 34px reference pitch");
}

void test_root_scene() {
  auto state = make_users_root_scene();
  const auto initial = sample_root_scene(state, 0.0);
  const auto &users = initial.categories[0];
  require(users.definition.semantic_id == "root.category.users",
          "stable Users category ID");
  require_near(users.center.x, 566.0, 1e-12, "active category x");
  require_near(users.center.y, 279.0, 1e-12, "active category y lift");
  require_near(users.icon_extent, 180.0, 1e-12, "active category extent");
  require_near(users.label_y, 342.0, 1e-12, "category label baseline");
  require_near(users.label_size, 20.0, 1e-12, "category label size");

  require_near(initial.categories[1].center.x, 769.0, 1e-12, "category pitch");
  require_near(initial.categories[1].center.y, 289.0, 1e-12,
               "inactive category baseline");
  require_near(initial.categories[1].icon_extent, 117.0, 1e-12,
               "inactive category extent");
  require_near(initial.categories[1].alpha, 0.85, 1e-12, "near category alpha");
  require_near(initial.categories[3].alpha, 0.85, 1e-12, "far category alpha");

  require(initial.users_items[0].definition.semantic_id ==
              "users.item.turn-off-system",
          "stable Turn Off System ID");
  require(initial.users_items[1].definition.semantic_id ==
              "users.item.create-new-user",
          "stable Create New User ID");
  require(initial.users_items[2].definition.semantic_id ==
              "users.item.current-user",
          "stable current-user ID");
  require_near(initial.users_items[0].icon_center.y, 515.0, 1e-12,
               "focused item y");
  require_near(initial.users_items[1].icon_center.y, 682.0, 1e-12,
               "focused-to-next geometry");
  require_near(initial.users_items[2].icon_center.y, 762.0, 1e-12,
               "item pitch");
  require_near(initial.users_items[0].label_anchor.x, 683.0, 1e-12,
               "item label x");
  require_near(initial.users_items[0].icon_extent, 180.0, 1e-12,
               "focused icon base extent");
  require_near(initial.users_items[0].label_size, 34.0, 1e-12,
               "focused label size");
  require_near(initial.users_items[1].alpha, 0.48, 1e-12,
               "inactive item alpha");
  require_near(initial.users_items[0].scale_tier, 1.3, 1e-12,
               "focused scale tier");

  require(select_users_item(state, 1, 10.0), "select second Users item");
  const auto halfway = sample_root_scene(state, 10.1);
  require_near(halfway.item_transition_progress, 0.5, 1e-9,
               "item transition linear progress");
  // crossbar_settle(0.5, 0.2 s) == 0.8392816: old focused Y 515 -> new
  // above-slot Y 120.
  require_near(halfway.users_items[0].icon_center.y, 183.4837659, 1e-6,
               "old item eased anchor");
  require_near(halfway.users_items[1].icon_center.y, 541.8399719, 1e-6,
               "new item eased anchor");
  const auto settled = sample_root_scene(state, 10.2);
  require_near(settled.users_items[0].icon_center.y, 120.0, 1e-9,
               "above-item settled anchor");
  require_near(settled.users_items[1].icon_center.y, 515.0, 1e-9,
               "new focus settled anchor");

  const auto hidden =
      sample_root_scene(state, 10.2, {.ui = 0.0, .label = 0.0, .icons = 0.0});
  require_near(hidden.categories[0].alpha, 0.0, 1e-12, "boot hides categories");
  require_near(hidden.users_items[1].alpha, 0.0, 1e-12, "boot hides items");
}

std::string read_text(const std::filesystem::path &path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    throw std::runtime_error("unable to read shader interface fixture: " +
                             path.string());
  }
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

void test_shader_interface() {
  const auto source_root =
      std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  const auto vertex =
      read_text(source_root / "shaders/captured_wave.vert");
  const auto fragment =
      read_text(source_root / "shaders/captured_wave.frag");
  const auto renderer =
      read_text(source_root / "src/xmb/renderer/captured_wave_renderer.cppm");
  const auto shell = read_text(source_root / "src/app/shell.cpp");

  require(vertex.contains("layout(location = 0) in vec4 in_clip"),
          "shader clip attribute matches renderer location 0 / vec4");
  require(vertex.contains("layout(location = 1) in vec3 in_normal"),
          "shader normal attribute matches renderer location 1 / vec3");
  require(vertex.contains("layout(location = 2) in vec2 in_uv"),
          "shader UV attribute matches renderer location 2 / vec2");
  require(
      vertex.contains("layout(push_constant) uniform CapturedWaveParameters"),
      "vertex shader declares captured-wave push block");
  require(
      fragment.contains("layout(push_constant) uniform CapturedWaveParameters"),
      "fragment shader declares matching push block");
  require(renderer.contains("sizeof(CapturedWaveRenderer::PushConstants)") &&
              renderer.contains("sizeof(float) * 16"),
          "renderer fixes shader push interface at 64 bytes");
  require(shell.contains("background_exposure_top"),
          "startup gradient exposure is wired into the native background pass");
  require(renderer.contains("line_passes{7}"),
          "renderer exposes seven reference line passes");
  require(renderer.contains("line_spread_px{5.4F}"),
          "renderer exposes 5.4px line spread");
  require(renderer.contains("CapturedWaveBlendMode::boot_alpha_over"),
          "renderer exposes boot alpha-over mode");
  require(renderer.contains("CapturedWaveBlendMode::idle_additive"),
          "renderer exposes idle additive mode");
  require(shell.contains("xmb_web_native_steady_wave_fill_alpha"),
          "native steady captured wave compensates for xmb-web supersampled composition");
  require(shell.contains("OPENXMB_HEADLESS_STARTUP"),
          "headless visual verification can opt into the real startup overlay");
  require(shell.contains("OPENXMB_FIXED_BOOT_SECONDS"),
          "headless startup visual verification can pin the boot timestamp");
  require(shell.contains("startup_background_blur_px"),
          "startup warning blur is wired into the native background blur pass");
}

void test_ps2_gameboot_logo_and_timeline() {
  const auto encode_ps2_logo = [](int w, int h, std::uint8_t key) {
    std::vector<std::uint8_t> plain(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    // Draw clean vertical bars + letter strokes so vertical autocorrelation clearly selects (w, h)
    for (int y = h / 4; y < (h * 3) / 4; ++y) {
      for (int x = w / 8; x < (w * 7) / 8; ++x) {
        if ((x % 24) < 10) {
          plain[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] = 0xFF;
        }
      }
    }
    plain[0] = 0; // ensures raw[0] == key
    std::vector<std::uint8_t> enc(14u * 2048u, 0);
    for (std::size_t i = 0; i < plain.size(); ++i) {
      const std::uint8_t b = plain[i];
      const std::uint8_t rot = static_cast<std::uint8_t>(((b << 3) | (b >> 5)) & 0xFFu);
      enc[i] = static_cast<std::uint8_t>(rot ^ key);
    }
    return enc;
  };

  const auto ntsc_raw = encode_ps2_logo(384, 64, 0x5Au);
  const auto ntsc = decode_ps2_gameboot_logo_sectors(ntsc_raw);
  require(ntsc.has_value(), "NTSC PS2 logo sectors should decode");
  require(ntsc->width == 1536 && ntsc->height == 256, "NTSC PS2 logo should 4x upscale to 1536x256");
  require(ntsc->rgba.size() == 1536u * 256u * 4u, "NTSC PS2 RGBA byte count mismatch");

  const auto pal_raw = encode_ps2_logo(344, 71, 0xA3u);
  const auto pal = decode_ps2_gameboot_logo_sectors(pal_raw);
  require(pal.has_value(), "PAL PS2 logo sectors should decode");
  require(pal->width == 1376 && pal->height == 284, "PAL PS2 logo should 4x upscale to 1376x284");

  // PS2 disc-logo timeline: black first, logo from the onset, hard cut 2.80 s later
  using T = openxmb::xmb::GamebootTimeline;
  const auto t_wave = sample_gameboot(1.2, true, false, true);
  require(t_wave.menu_visibility == 0.0 && t_wave.black_alpha == 0.0 && t_wave.logo_alpha == 0.0,
          "PS2 launch plays the Original wave, burst and underglow without a logo before sweeping to black");
  const auto t_pre = sample_gameboot(T::ps2_logo_onset - 0.01, true, false, true);
  require(t_pre.black_alpha >= 0.99 && t_pre.logo_alpha == 0.0, "PS2 disc logo waits on black for its onset");
  const auto t_mid = sample_gameboot(T::ps2_logo_onset + 0.5, true, false, true);
  require(t_mid.black_alpha >= 0.99, "PS2 disc logo must sit on pure black");
  require(t_mid.logo_alpha >= 0.99, "PS2 disc logo must be fully visible after its onset");
  require(!sample_gameboot(T::ps2_logo_cut - 0.01, true, false, true).finished,
          "PS2 disc logo must hold until its cut");
  const auto t_end = sample_gameboot(T::ps2_logo_cut, true, false, true);
  require(t_end.finished && t_end.logo_alpha == 0.0 && t_end.black_alpha >= 0.99,
          "PS2 disc logo must cut straight to black 2.80s after it appears");
}


// A synthetic BIOS: ROMDIR {RESET, ROMDIR, PS2LOGO}, PS2LOGO holding a stored
// gzip of a one-voice SShd bank. No Sony data is involved.
void test_ps2_logo_sound_from_synthetic_bios() {
  std::vector<std::uint8_t> program(0x200, 0);
  const auto put16 = [](std::vector<std::uint8_t>& b, std::size_t o, std::uint16_t v) { b[o] = static_cast<std::uint8_t>(v & 0xFFU); b[o + 1] = static_cast<std::uint8_t>(v >> 8); };
  const auto put32 = [](std::vector<std::uint8_t>& b, std::size_t o, std::uint32_t v) {
    for(int i = 0; i < 4; ++i) b[o + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
  };
  constexpr std::size_t kBlocks = 8;
  put32(program, 0, 0xFFFFFFFFU);
  put32(program, 4, (kBlocks + 1) * 16);
  put32(program, 8, 0xFFFFFFFFU);
  std::memcpy(program.data() + 12, "SShd", 4);
  for(int i = 0; i < 28; ++i) put32(program, 0x10 + 4 * i, i == 7 ? 0x80U : 0xFFFFFFFFU);
  put16(program, 0x80, 100);                   // master volume; one entry (count-1 = 0)
  put16(program, 0xA0, 0x6000); put16(program, 0xA2, 0x6000);
  put16(program, 0xA4, 0x1000);                // pitch 1.0
  put16(program, 0xA8, 0x82FF); put16(program, 0xAA, 0x5FCF);
  for(std::size_t b = 0; b < kBlocks; ++b) {    // ADPCM after a silent lead-in block at 0xE0
    const std::size_t o = 0xF0 + b * 16;
    program[o] = 0x00;
    program[o + 1] = static_cast<std::uint8_t>(b + 1 == kBlocks ? 1 : 0);
    for(std::size_t j = 2; j < 16; ++j) program[o + j] = static_cast<std::uint8_t>((b & 1) ? 0x99 : 0x77);
  }
  std::uint32_t crc = 0xFFFFFFFFU;
  for(auto byte : program) {
    crc ^= byte;
    for(int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
  }
  crc ^= 0xFFFFFFFFU;
  std::vector<std::uint8_t> gz{0x1F, 0x8B, 0x08, 0, 0, 0, 0, 0, 0, 0xFF, 0x01};
  const auto len = static_cast<std::uint16_t>(program.size());
  gz.insert(gz.end(), {static_cast<std::uint8_t>(len), static_cast<std::uint8_t>(len >> 8),
                       static_cast<std::uint8_t>(~len & 0xFF), static_cast<std::uint8_t>((~len >> 8) & 0xFF)});
  gz.insert(gz.end(), program.begin(), program.end());
  for(unsigned i = 0; i < 4; ++i) gz.push_back(static_cast<std::uint8_t>(crc >> (8U * i)));
  for(unsigned i = 0; i < 4; ++i) gz.push_back(static_cast<std::uint8_t>(program.size() >> (8U * i)));
  std::vector<std::uint8_t> module(0x40, 0xEE);  // ELF-ish preamble before the stream
  module.insert(module.end(), gz.begin(), gz.end());

  std::vector<std::uint8_t> bios(0x140 + ((module.size() + 15) & ~std::size_t{15}), 0);
  const auto entry = [&](std::size_t at, const char* name, std::uint32_t size) {
    std::memcpy(bios.data() + at, name, std::strlen(name));
    put32(bios, at + 12, size);
  };
  entry(0x10, "RESET", 0x100);
  entry(0x20, "ROMDIR", 0x40);
  entry(0x30, "PS2LOGO", static_cast<std::uint32_t>(module.size()));
  std::memcpy(bios.data() + 0x140, module.data(), module.size());

  const auto extracted = openxmb::xmb::extract_ps2_logo_program(bios);
  require(extracted.has_value() && *extracted == program, "PS2LOGO program should gunzip out of the ROMDIR image");
  require(!openxmb::xmb::extract_ps2_logo_program(std::span(bios).first(0x100)).has_value(),
          "an image without PS2LOGO is not a PS2 BIOS");
  const auto wav = openxmb::xmb::render_ps2_logo_sound_wav(*extracted);
  require(wav.has_value() && wav->size() > 44 && std::memcmp(wav->data(), "RIFF", 4) == 0 &&
              std::memcmp(wav->data() + 8, "WAVEfmt ", 8) == 0,
          "PS2 logo chime should render as a RIFF/WAVE file");
  std::uint32_t rate = 0;
  std::memcpy(&rate, wav->data() + 24, 4);
  int peak = 0;
  for(std::size_t i = 44; i + 1 < wav->size(); i += 2)
    peak = std::max(peak, std::abs(static_cast<int>(static_cast<std::int16_t>(static_cast<std::uint16_t>((*wav)[i] | ((*wav)[i + 1] << 8))))));
  require(rate == 48000 && peak > 16000, "PS2 logo chime should be 48 kHz and audible");
}

// A synthetic PS2LOGO program image (loaded at 0x100000): three smoke groups
// keyed at ticks 0 and 9, and an outline group growing from a point at tick 0
// to a 100x20 box at tick 24. No Sony data is involved.
void test_ps2_logo_intro_from_synthetic_keyframes() {
  constexpr std::uint32_t base = 0x100000;
  std::vector<std::uint8_t> image(0x2000, 0);
  const auto put32 = [&](std::size_t o, std::uint32_t v) {
    for(std::size_t i = 0; i < 4; ++i) image[o + i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFU);
  };
  const auto putf = [&](std::size_t o, float f) {
    std::uint32_t v = 0;
    std::memcpy(&v, &f, sizeof v);
    put32(o, v);
  };
  std::size_t cursor = 0x400;
  // One closed box path (move + 4 straight cubic segments + end), behind a
  // one-entry pointer list; returns the list's address.
  const auto box = [&](float l, float b, float r, float t) {
    const std::size_t path = cursor;
    const float pts[5][2] = {{l, b}, {r, b}, {r, t}, {l, t}, {l, b}};
    for(int i = 0; i < 6; ++i) {
      const std::size_t rec = path + static_cast<std::size_t>(i) * 48;
      if(i == 0) {
        putf(rec, pts[0][0]); putf(rec + 4, pts[0][1]);
        put32(rec + 32, 0);
      } else if(i < 5) {
        const auto& a = pts[i - 1];
        const auto& z = pts[i];
        for(int k = 0; k < 3; ++k) {
          const float u = static_cast<float>(k + 1) / 3.0F;
          putf(rec + 8 * static_cast<std::size_t>(k), a[0] + (z[0] - a[0]) * u);
          putf(rec + 8 * static_cast<std::size_t>(k) + 4, a[1] + (z[1] - a[1]) * u);
        }
        put32(rec + 32, 2);
      } else {
        put32(rec + 32, 3);
      }
    }
    const std::size_t list = path + 6 * 48;
    put32(list, base + static_cast<std::uint32_t>(path));
    cursor = list + 16;
    return base + static_cast<std::uint32_t>(list);
  };
  std::size_t table = 0x100;
  const auto entry = [&](std::uint32_t tick, std::uint32_t address) {
    put32(table, tick); put32(table + 4, address); put32(table + 8, 1);
    table += 12;
  };
  for(int g = 0; g < 3; ++g) {
    const float x = static_cast<float>(g) * 30.0F;
    entry(0, box(x - 40.0F, -60.0F, x - 10.0F, 0.0F));
    entry(9, box(x, -20.0F, x + 25.0F, 0.0F));
  }
  entry(0, box(50.0F, -10.0F, 50.0F, -10.0F));
  entry(24, box(0.0F, -20.0F, 100.0F, 0.0F));

  const auto vectors = openxmb::xmb::parse_ps2_logo_vectors(image);
  require(vectors.has_value() && vectors->groups.size() == 4, "PS2 logo keyframe table should parse into four groups");
  require(vectors->groups[3].outline && !vectors->groups[0].outline, "the group growing from a point is the outline");
  require(std::abs(vectors->ink_left) < 1e-3F && std::abs(vectors->ink_right - 100.0F) < 1e-3F &&
              std::abs(vectors->ink_bottom + 20.0F) < 1e-3F && std::abs(vectors->ink_top) < 1e-3F,
          "the ink box comes from the outline's last keyframe");
  require(!openxmb::xmb::parse_ps2_logo_vectors(std::vector<std::uint8_t>(0x2000, 0)).has_value(),
          "a program without a keyframe table yields no vectors");

  const auto frames = openxmb::xmb::render_ps2_logo_intro(*vectors, {}, 128, 96);
  require(frames.frames.size() == openxmb::xmb::kPs2IntroFrameCount && frames.width == 128 && frames.height == 96,
          "the intro renders one frame per tick");
  std::uint32_t lit = 0;
  for(std::size_t i = 3; i < frames.frames[0].size(); i += 4) lit += frames.frames[0][i] > 1 ? 1U : 0U;
  require(lit > 50, "the first intro frame should show smoke");

  const auto large = openxmb::xmb::render_ps2_logo_intro(*vectors, {}, 1440, 1080);
  require(large.frames.size() == openxmb::xmb::kPs2IntroFrameCount && large.width == 1440 && large.frames.back().size() == 1440U * 1080U * 4U,
          "the intro renders at screen resolution");
  require(openxmb::xmb::ps2_intro_height(2160) == 1080 && openxmb::xmb::ps2_intro_width(1080) == 1440 &&
              openxmb::xmb::ps2_intro_height(720) == 720,
          "intro frames follow the screen height up to 1080 lines");

  // The outline's last keyframe is a 100x20 box: filled at 200x40 it covers
  // the whole ink box and nothing in the transparent border.
  const auto word = openxmb::xmb::render_ps2_wordmark(*vectors, 200.0F, 40.0F);
  const auto pad = openxmb::xmb::kPs2WordmarkPad;
  require(word.width == 200 + 2 * pad && word.height == 40 + 2 * pad && word.rgba.size() == std::size_t{word.width} * word.height * 4,
          "the wordmark is sized to its on-screen ink box");
  const auto alpha = [&](std::uint32_t x, std::uint32_t y) { return word.rgba[(std::size_t{y} * word.width + x) * 4 + 3]; };
  require(alpha(word.width / 2, word.height / 2) == 255 && alpha(pad + 1, pad + 1) == 255 && alpha(word.width - pad - 2, word.height - pad - 2) == 255,
          "the wordmark is filled solid inside its ink box");
  require(alpha(0, 0) == 0 && alpha(word.width - 1, word.height / 2) == 0, "the wordmark border stays transparent");
  require(word.rgba[0] == 255 && word.rgba[1] == 255 && word.rgba[2] == 255, "the wordmark is white");
  require(openxmb::xmb::render_ps2_wordmark(*vectors, 2.0F, 1.0F).rgba.empty(), "a degenerate size yields no wordmark");
}
} // namespace

int main() {
  try {
    test_layout_transforms();
    test_boot_timeline();
    test_boot_text_layout();
    test_root_scene();
    test_shader_interface();
    test_ps2_gameboot_logo_and_timeline();
    test_ps2_logo_sound_from_synthetic_bios();
    test_ps2_logo_intro_from_synthetic_keyframes();
    std::cout << "OpenXMB layout/timeline/root/shader tests passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "OpenXMB test failure: " << error.what() << '\n';
    return 1;
  }
}
