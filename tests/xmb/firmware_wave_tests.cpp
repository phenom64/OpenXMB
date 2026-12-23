#include "openxmb/xmb/boot_pack.hpp"
#include <filesystem>
#include <fstream>
#include <vector>
#include "openxmb/xmb/firmware_wave.hpp"
#include "openxmb/xmb/gameboot_logo.hpp"
#include "openxmb/xmb/gameboot_timeline.hpp"
#include "openxmb/xmb/session_return_timeline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <string_view>

namespace {

void require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "firmware wave contract failed: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

[[nodiscard]] bool near(float a, float b, float eps = 1e-4F) {
  return std::abs(a - b) <= eps;
}

} // namespace

int main() {
  using namespace openxmb::xmb;

  // 1. Scene 4-way 6-hour piecewise-linear clock blend verified against capture 21266 (02:56:52 -> alpha=0.49132)
  const auto cap_scene = resolve_firmware_scene(6.0F * 0.49132F);
  require(near(cap_scene.brightness, 1.008621F, 1e-4F), "night->yoake brightness matches capture 21266");
  require(near(cap_scene.fresnel, 0.492016F, 1e-4F), "night->yoake fresnel matches capture 21266");
  require(near(cap_scene.exposure, 1.257686F, 1e-4F), "night->yoake exposure matches capture 21266");
  require(near(cap_scene.glare_thresh, 0.749028F, 1e-4F), "night->yoake glare threshold matches capture 21266");
  require(near(cap_scene.ang_rot_deg, 13.9899F, 1e-3F), "night->yoake ANG ROT matches capture 21266");

  const auto noon_scene = resolve_firmware_scene(12.0F);
  require(near(noon_scene.exposure, 1.05F, 1e-5F), "noon uses day exposure");
  require(near(noon_scene.white_level, 0.899181F, 1e-5F), "noon uses day white level");

  // 2. Exact ffd_shader1 verification against capture 21266 lattice (_Time = 3.9640555)
  std::array<std::array<float, 4>, 128> ffd{};
  evaluate_firmware_ffd_lattice(3.9640555F, ffd);
  const std::array<float, 8> expected_w0{
      0.8355F, 0.7493F, 0.2219F, 0.0671F, 0.5389F, 0.7518F, 1.3707F, 1.5161F};
  for (std::size_t iu = 0; iu < 8; ++iu) {
    require(near(ffd[iu][1], expected_w0[iu], 2e-4F), "ffd_shader1 w=0 matches capture 21266");
    const float u = static_cast<float>(iu) * 0.125F;
    const float expected_x = -0.15F + 0.2F * u + 1.3F * u * u;
    require(near(ffd[iu][0], expected_x, 1e-5F), "ffd_shader1 .x quadratic matches capture 21266");
  }
  require(near(ffd[32][1], 1.0121F, 2e-4F), "ffd_shader1 w=1 matches capture 21266");
  require(near(ffd[64][1], 1.0189F, 2e-4F), "ffd_shader1 w=2 matches capture 21266");
  require(near(ffd[96][1], 0.8423F, 2e-4F), "ffd_shader1 w=3 matches capture 21266");

  // 2b. The 0.90 shapes, against values from running the mod's own programs
  // instruction by instruction at the same _Time.
  {
    const std::array<float, 8> proto_x{0.0F, 0.0453F, 0.1313F, 0.2578F, 0.4250F, 0.6328F, 0.8813F, 1.1703F};
    const std::array<float, 8> surge{0.5088F, 0.4213F, -0.1631F, -0.7852F, -0.7811F, 0.0316F, 1.0113F, 1.1889F};
    std::array<std::array<float, 4>, 128> surge_l{}, half{};
    evaluate_firmware_ffd_lattice(3.9640555F, {0.0F, 1.0F}, surge_l);
    evaluate_firmware_ffd_lattice(3.9640555F, {0.5F, 0.5F}, half);
    for (std::size_t iu = 0; iu < 8; ++iu) {
      require(near(surge_l[iu][0], proto_x[iu], 2e-4F), "0.90 swell x curve");
      require(near(surge_l[iu][1], surge[iu], 3e-4F), "0.90 swell shape");
      require(near(half[iu][1], 0.5F * (ffd[iu][1] + surge_l[iu][1]), 1e-5F),
              "lattice shapes crossfade linearly");
    }
    std::array<std::array<float, 4>, 128> twist{};
    evaluate_firmware_ffd_lattice(3.9640555F, {0.0F, 0.0F, 1.0F}, twist);
    for (std::size_t iu = 0; iu < 8; ++iu) {
      require(near(twist[iu][0], proto_x[iu], 2e-4F), "0.90 twist x curve");
      require(near(twist[iu][1] - twist[16 + iu][1], 2.0F * (twist[8 + iu][1] - twist[16 + iu][1]), 1e-4F),
              "0.90 twist turns over evenly across the width");
    }
    require(std::abs(twist[7][1] - twist[16 + 7][1]) > 0.05F, "0.90 twist is not flat");
    evaluate_firmware_ffd_lattice(3.9640555F, FirmwareFfdMix{}, half);
    require(half == ffd, "retail scenes keep the retail lattice untouched");
  }

  // 3. Exact 35,306-index strip buffer
  const auto indices = build_firmware_ribbon_indices();
  require(indices.size() == kFirmwareRibbonIndexCount, "index buffer count is 35,306");
  std::size_t restarts = 0;
  for (std::uint32_t idx : indices) {
    if (idx == kFirmwareRibbonRestartIndex) {
      ++restarts;
    } else {
      require(idx < kFirmwareRibbonVertexCount, "all vertex indices in [0, 16383]");
    }
  }
  require(restarts == 8u * 127u, "8 tiles x 127 strips = 1016 primitive restarts");

  // 4. Analytic 6x6 Chebyshev monthly palettes (24 palettes, bounded and structured)
  std::array<float, kFirmwarePaletteWidth * kFirmwarePaletteHeight * 4> dec_night{};
  std::array<float, kFirmwarePaletteWidth * kFirmwarePaletteHeight * 4> jun_day{};
  evaluate_firmware_palette_64x32(11, true, dec_night);
  evaluate_firmware_palette_64x32(5, false, jun_day);
  for (float v : dec_night) {
    require(std::isfinite(v) && v >= 0.0F && v <= 1.0F, "palette texels bounded in [0,1]");
  }
  // December night row 0 (horizon) is crimson-red (R > 0.45), row 31 (top sky) is dark (R < 0.1)
  const float dec_bot_r = dec_night[32 * 4 + 0];
  const float dec_top_r = dec_night[(31 * 64 + 32) * 4 + 0];
  require(dec_bot_r > 0.45F && dec_top_r < 0.10F, "December night crimson horizon & dark sky");
  require(jun_day[32 * 4 + 1] > dec_night[32 * 4 + 1], "June day differs from December night");

  // 5. Gaussian & glare weights
  const auto gw = compute_firmware_gaussian_weights(1.23888F);
  float gsum = gw[0];
  for (std::size_t k = 1; k < gw.size(); ++k) gsum += 2.0F * gw[k];
  require(near(gsum, 1.0F, 1e-4F), "Gaussian kernel is normalized");
  const auto aw = compute_firmware_glare_weights(1.4134F, 0.5F);
  require(aw[0] > aw[1] && aw[1] > aw[5] && aw[5] > 0.0F, "AccGlare weights decay smoothly");

  // 6. Deterministic ribbon + particle simulation
  FirmwareWaveSimulation sim_a, sim_b;
  sim_a.update(4.0, noon_scene, 16.0F / 9.0F, true);
  sim_b.update(4.0, noon_scene, 16.0F / 9.0F, true);
  require(sim_a.ribbon_vertices()[0].pos == sim_b.ribbon_vertices()[0].pos,
          "deterministic ribbon vertices at pinned timestamp");
  require(sim_a.active_particle_count() > 500 &&
              sim_a.active_particle_count() == sim_b.active_particle_count(),
          "deterministic steady-state particle pool");
  for (const auto &v : sim_a.ribbon_vertices()) {
    for (float c : v.pos) require(std::isfinite(c), "ribbon clip pos finite");
    require(v.pos[3] > 1.0F, "ribbon lies in front of camera (w > 1)");
  }
  const auto pos_t4 = sim_a.ribbon_vertices()[8192].pos;
  sim_a.update(4.5, noon_scene, 16.0F / 9.0F, true);
  require(sim_a.ribbon_vertices()[8192].pos != pos_t4, "ribbon advances smoothly with time");

  // 7. Firmware scene presets (coldboot, gameboot, initial_setting, music_1, welcome, black, bright)
  const auto cb1 = resolve_firmware_preset(FirmwareScenePreset::coldboot1, 12.0F);
  require(cb1.bg_colour1[0] < 0.01F && near(cb1.particle_global_alpha, 0.0F),
          "coldboot1 has black background and hidden particles");
  require(cb1.perturbation == 0.0F && near(cb1.ffd_scale2[1], 0.999999F) && near(cb1.fresnel, 2.0F) &&
              near(cb1.ribbon_colour3[0], 0.0F),
          "coldboot1 is the console's own scene, starting from black");

  const auto cb2 = resolve_firmware_preset(FirmwareScenePreset::coldboot2, 12.0F);
  require(cb2.bg_colour1[0] > 0.7F && near(cb2.particle_global_alpha, 0.0F),
          "coldboot2 reveals month background before particles appear");

  const auto cb_early = resolve_firmware_coldboot_scene(1.1, 12.0F);
  require(cb_early.bg_colour1[0] < 0.01F && cb_early.ribbon_colour3[0] > 0.40F,
          "coldboot at 1.1s emerges tall luminous silver ribbon over black sky");
  const auto cb_mid = resolve_firmware_coldboot_scene(3.2, 12.0F);
  require(cb_mid.bg_colour1[0] > 0.1F && cb_mid.bg_colour1[0] < cb2.bg_colour1[0],
          "coldboot at 3.2s smoothly blends coldboot1 -> coldboot2");
  const auto cb_done = resolve_firmware_coldboot_scene(19.0, 12.0F);
  require(near(cb_done.particle_global_alpha, 1.0F) && near(cb_done.exposure, noon_scene.exposure, 1e-4F),
          "coldboot at 19.0s reaches steady TOD scene with full particles");

  const auto gb_mid = resolve_firmware_gameboot_scene(0.35, noon_scene);
  require(gb_mid.fovy_deg > 70.0F && gb_mid.exposure > 1.3F, "gameboot swoop widens FOVY and boosts exposure");
  const auto gb_black = resolve_firmware_gameboot_scene(1.5, noon_scene);
  require(near(gb_black.bg_colour1[0], 0.0F), "gameboot late stage cuts to black");

  const auto init_set = resolve_firmware_preset(FirmwareScenePreset::initial_setting, 12.0F);
  require(near(init_set.brightness, 0.0F) && near(init_set.fresnel, 1.0F) && near(init_set.bg_colour1[0], 0.0F),
          "initial_setting is hollow Fresnel rim on black");

  const auto music = resolve_firmware_preset(FirmwareScenePreset::music_1, 12.0F);
  require(music.colour_shader == 1 && near(music.fovy_deg, 83.2002F, 1e-3F) && near(music.glare_level, 2.46F, 1e-3F),
          "music_1 selects back_colours1, wide FOVY 83.2 deg, and GLARE LEVEL 2.46");

  // Wide FOVY changes ribbon MVP projection scale
  const auto mvp_std = build_firmware_ribbon_mvp(noon_scene, 16.0F / 9.0F);
  const auto mvp_music = build_firmware_ribbon_mvp(music, 16.0F / 9.0F);
  require(mvp_std != mvp_music, "music_1 wide FOVY produces distinct ribbon MVP");

  // 8. PARTICLES_UI.mnu directional navigation wind swirl
  FirmwareWaveSimulation sim_wind, sim_calm;
  sim_wind.update(4.0, noon_scene, 16.0F / 9.0F, true);
  sim_calm.update(4.0, noon_scene, 16.0F / 9.0F, true);
  sim_wind.inject_ui_wind(1.0F, 0.0F, 1.0F);
  sim_wind.update(4.25, noon_scene, 16.0F / 9.0F, true);
  sim_calm.update(4.25, noon_scene, 16.0F / 9.0F, true);
  float total_dx = 0.0F;
  const std::size_t n_cmp = std::min(sim_wind.active_particle_count(), sim_calm.active_particle_count());
  for (std::size_t i = 0; i < n_cmp; ++i) {
    const auto &pw = sim_wind.particles()[i];
    const auto &pc = sim_calm.particles()[i];
    for (float c : pw.pos_alpha) require(std::isfinite(c), "wind-swirled particle pos finite");
    total_dx += std::abs(pw.pos_alpha[0] - pc.pos_alpha[0]);
  }
  require(total_dx > 1.0F, "inject_ui_wind visibly swirls particle trajectories");

  // 9. Per-scene PARTICLES.mnu: gameboot3 burst, gameboot4 fade, day override
  const auto gb3 = resolve_firmware_preset(FirmwareScenePreset::gameboot3);
  require(near(gb3.particles.delta_time, 0.08F) && near(gb3.particles.size_near, 0.186308F) &&
              near(gb3.particles.glare, 0.423566F) && near(gb3.particle_global_alpha, 1.0F),
          "gameboot3 uses its own PARTICLES.mnu burst");
  require(near(resolve_firmware_preset(FirmwareScenePreset::gameboot4).particle_global_alpha, 0.0F),
          "gameboot4 fades the particles out");
  require(near(noon_scene.particles.size_middle, 0.0464771F) && near(noon_scene.particles.glare, 0.201367F),
          "day scene uses override/day/PARTICLES.mnu");
  const auto gb_burst = resolve_firmware_gameboot_scene(1.0, noon_scene);
  require(gb_burst.particles.delta_time > 0.05F && gb_burst.particles.emit_vel_mul > 1.0F,
          "gameboot swoop speeds the particles up");
  FirmwareWaveSimulation sim_idle, sim_boot;
  sim_idle.update(4.0, noon_scene, 16.0F / 9.0F, true);
  sim_boot.update(4.0, noon_scene, 16.0F / 9.0F, true);
  sim_idle.update(4.0 + 1.5 / 60.0, noon_scene, 16.0F / 9.0F, true);
  sim_boot.update(4.0 + 1.5 / 60.0, gb3, 16.0F / 9.0F, true);
  const std::size_t n_boot = std::min(sim_idle.active_particle_count(), sim_boot.active_particle_count());
  for (std::size_t i = 0; i < n_boot; ++i) {
    for (float c : sim_boot.particles()[i].pos_alpha) require(std::isfinite(c), "burst particle finite");
  }
  FirmwareWaveSimulation ref;
  ref.update(4.0, noon_scene, 16.0F / 9.0F, true);
  // Births shift the list, so follow each particle to its nearest match.
  const auto moved = [&ref](const FirmwareWaveSimulation &sim) {
    double total = 0.0;
    for (std::size_t i = 0; i < ref.active_particle_count(); ++i) {
      const auto &from = ref.particles()[i].pos_alpha;
      double nearest = 1.0;
      for (std::size_t k = 0; k < sim.active_particle_count(); ++k) {
        const auto &to = sim.particles()[k].pos_alpha;
        nearest = std::min(nearest, std::hypot(static_cast<double>(to[0] - from[0]), static_cast<double>(to[1] - from[1]),
                                               static_cast<double>(to[2] - from[2])));
      }
      total += nearest;
    }
    return total;
  };
  const double moved_idle = moved(sim_idle), moved_boot = moved(sim_boot);
  require(moved_boot > moved_idle * 3.0, "gameboot3 delta time moves particles much faster");

  // 10. Game launch sequence timeline (custom_render_plugin.rco anim_gameboot)
  {
    using openxmb::xmb::sample_gameboot;
    require(near(static_cast<float>(sample_gameboot(0.0).menu_visibility), 1.0F) &&
                sample_gameboot(0.31).menu_visibility <= 0.0,
            "gameboot fades the crossbar as it starts");
    require(sample_gameboot(0.49).logo_alpha == 0.0 && near(static_cast<float>(sample_gameboot(0.49).logo_scale), 0.938F),
            "the logo waits at scale 0.938 until anim_gameboot_BG3 (500 ms)");
    require(near(static_cast<float>(sample_gameboot(1.4).logo_alpha), 1.0F) &&
                near(static_cast<float>(sample_gameboot(1.4).logo_scale), 1.0F),
            "the logo is fully in at 500 + 863 ms");
    require(sample_gameboot(1.78).logo_alpha == 0.0 && near(static_cast<float>(sample_gameboot(1.78).logo_scale), 1.284F),
            "the logo zooms to 1.284 and vanishes 174 ms after 1600 ms");
    require(!sample_gameboot(2.79).finished && sample_gameboot(2.8).finished &&
                sample_gameboot(3.25).black_alpha > 0.99,
            "anim_gameboot_Finished at 2800 ms, then black");
    const auto before_bg3 = resolve_firmware_gameboot_scene(0.45, noon_scene);
    const auto after_bg3 = resolve_firmware_gameboot_scene(1.0, noon_scene);
    require(near(before_bg3.particle_global_alpha, 1.0F) && near(after_bg3.particles.delta_time, 0.08F),
            "BG3 at 500 ms starts the gameboot3 particle burst");
    require(near(resolve_firmware_gameboot_scene(3.3, noon_scene).particle_global_alpha, 0.0F),
            "after Finished the wave settles on gameboot4 without particles");
  }

  // 11. Per-time-of-day ICONS.mnu (glass, time colour mix, light angles)
  {
    const auto night_icons = resolve_firmware_scene(0.0F).icons;
    const auto day_icons = resolve_firmware_scene(12.0F).icons;
    const auto dusk_icons = resolve_firmware_scene(18.0F).icons;
    require(near(night_icons.glass, 0.0624733F) && near(night_icons.time_color_mix, 0.61799F),
            "night uses override/night ICONS.mnu");
    require(near(day_icons.glass, 0.152523F) && near(day_icons.time_color_mix, 0.486059F),
            "day uses override/day ICONS.mnu");
    require(near(dusk_icons.glass, 0.0952192F) && near(dusk_icons.lit1_deg[1], 184.98F),
            "dusk uses override/higure ICONS.mnu");
    const auto morning = resolve_firmware_scene(9.0F).icons;
    require(near(morning.glass, (0.0952192F + 0.152523F) * 0.5F),
            "glass blends between dawn and day");
    require(std::abs(morning.lit1_deg[1] - (357.462F + (289.969F - 357.462F) * 0.5F)) < 0.01F,
            "light angles blend the short way round");
    require(std::abs(resolve_firmware_scene(21.0F).icons.lit1_deg[1] - (184.98F + 92.4901F) * 0.5F) < 0.01F,
            "evening light sweeps from dusk to night");
  }

  // 12. Returning from a game: black, sparkles, ribbon, crossbar, then art
  {
    using openxmb::xmb::sample_session_return;
    using T = openxmb::xmb::SessionReturnTimeline;
    const auto black = sample_session_return(0.2);
    require(black.sparkles == 0.0 && black.ribbon == 0.0 && black.sky == 0.0 &&
                black.menu_visibility == 0.0 && black.art == 0.0,
            "the return opens on black");
    require(sample_session_return(T::ribbon_begin).sparkles > 0.5 &&
                sample_session_return(T::ribbon_begin).ribbon == 0.0,
            "sparkles come before the ribbon");
    require(sample_session_return(T::menu_begin).ribbon > 0.99 &&
                sample_session_return(T::menu_begin).menu_visibility == 0.0,
            "the crossbar waits for the ribbon");
    require(sample_session_return(T::art_begin).menu_visibility > 0.9 &&
                sample_session_return(T::art_begin).art == 0.0,
            "the game's art fades in after the crossbar");
    require(sample_session_return(T::art_end).finished && sample_session_return(T::art_end).art == 1.0,
            "the return finishes with the art up");
    const auto black_sky = resolve_firmware_return_scene(0.0, 12.0F);
    const auto day_sky = resolve_firmware_return_scene(1.0, 12.0F);
    const auto noon = resolve_firmware_scene(12.0F);
    require(black_sky.bg_colour1[0] < 0.01F && black_sky.bg_colour1[1] < 0.01F,
            "the return sky starts black");
    require(near(day_sky.bg_colour1[0], noon.bg_colour1[0]) && near(day_sky.bg_colour2[2], noon.bg_colour2[2]),
            "the return sky ends on the time of day");
  }

  // 13. Platform-aware gameboot branding & bounded RCO decoder
  {
    require(resolve_gameboot_brand("rpcs3", "PS3") == GamebootBrand::ps3,
            "RPCS3 runner selects PS3 gameboot brand");
    require(resolve_gameboot_brand("native", "PlayStation 3") == GamebootBrand::ps3,
            "PlayStation 3 platform selects PS3 gameboot brand");
    require(resolve_gameboot_brand("pcsx2", "PS2") == GamebootBrand::ps2_native &&
                gameboot_is_emulator_native(GamebootBrand::ps2_native),
            "PCSX2 / PS2 selects emulator-native fast logo-less gameboot");
    require(resolve_gameboot_brand("duckstation", "PS1") == GamebootBrand::ps1_native &&
                gameboot_is_emulator_native(GamebootBrand::ps1_native),
            "DuckStation / PS1 selects emulator-native fast logo-less gameboot");
    require(resolve_gameboot_brand("steam", "PC") == GamebootBrand::openxmb,
            "Steam/PC selects OpenXMB gameboot brand");
    require(resolve_gameboot_brand("youtube", "") == GamebootBrand::openxmb,
            "Apps select OpenXMB gameboot brand");
    require(gameboot_fallback_wordmark(GamebootBrand::ps3) == "PLAYSTATION 3",
            "PS3 fallback wordmark is PLAYSTATION 3");
    require(gameboot_fallback_wordmark(GamebootBrand::openxmb) == "OpenXMB",
            "OpenXMB fallback wordmark is OpenXMB");
    require(gameboot_fallback_wordmark(GamebootBrand::ps2_native).empty() &&
                gameboot_fallback_wordmark(GamebootBrand::ps1_native).empty(),
            "PS1/PS2 emulator-native brands emit no OpenXMB fallback wordmark");
    const auto fast_mid = sample_gameboot(0.4, true);
    const auto fast_done = sample_gameboot(1.0, true);
    require(fast_mid.logo_alpha == 0.0 && fast_done.logo_alpha == 0.0 &&
                fast_done.finished && fast_done.black_alpha >= 1.0,
            "emulator-native fast gameboot omits OpenXMB logo and hands off quickly");
    const std::array<std::uint8_t, 16> garbage{};
    require(!decode_ps3_gameboot_logo_rco(garbage).has_value(),
            "garbage bytes are rejected cleanly by RCO decoder");
  }

  // 14. Prototype 0.90 coldboot & gameboot wave scenes + modular boot pack resolution
  {
    const auto tod_noon = resolve_firmware_scene(12.0F);
    const auto red = resolve_firmware_coldboot_scene_prototype_090(0.0, 12.0F);
    require(red.ffd_mix.prototype_surge > 0.99F && red.ffd_mix.retail < 0.01F,
            "Prototype coldboot opens on the swell shape");
    const auto twisting = resolve_firmware_coldboot_scene_prototype_090(5.9, 12.0F);
    require(twisting.ffd_mix.prototype_twist > 0.99F && twisting.ffd_mix.prototype_surge < 0.01F,
            "the swell has turned into the twist before the silver");
    const auto first_light = resolve_firmware_coldboot_scene_prototype_090(1.0, 12.0F);
    require(first_light.ribbon_colour3[0] < 0.0F && first_light.ribbon_colour4[0] > 0.75F,
            "Prototype coldboot is dark on the left and red on the right");
    const auto settled = resolve_firmware_coldboot_scene_prototype_090(19.0, 12.0F);
    require(near(settled.ffd_mix.retail, 1.0F, 1e-6F) && near(settled.ffd_mix.prototype_surge, 0.0F, 1e-6F) &&
                near(settled.bg_colour1[0], tod_noon.bg_colour1[0], 1e-3F) &&
                near(settled.ribbon_colour3[0], tod_noon.ribbon_colour3[0], 1e-3F),
            "Prototype coldboot settles into the user's own sky and wave");
    const auto silver = resolve_firmware_gameboot_scene_prototype_090(1.0, tod_noon);
    const auto burst = resolve_firmware_gameboot_scene_prototype_090(GamebootTimeline::prototype_finished, tod_noon);
    require(near(silver.ribbon_colour3[0], 1.0F, 1e-3F) && silver.ffd_mix.prototype_surge == 0.0F &&
                silver.ffd_pinch_x == tod_noon.ffd_pinch_x && silver.pos == tod_noon.pos &&
                silver.bg_colour1[0] < 0.01F,
            "Prototype gameboot holds the silver wave on black behind the logo");
    require(burst.ffd_mix.prototype_surge > 0.2F && near(burst.ffd_pinch_x, 3.08016F, 1e-4F) && near(burst.glare_thresh, 0.0274229F, 1e-4F),
            "Prototype gameboot ends on the red burst");
    require(burst.glare_level > 2.0F * silver.glare_level && burst.brightness > 3.0F * tod_noon.brightness &&
                near(resolve_firmware_gameboot_scene_prototype_090(0.0, tod_noon).brightness, tod_noon.brightness, 1e-6F),
            "the burst flares, starting from the home wave's own light");
    using G = GamebootTimeline;
    require(near(static_cast<float>(sample_gameboot(1.0, false, true).logo_alpha), 1.0F, 1e-6F) &&
                near(static_cast<float>(sample_gameboot(G::prototype_logo_out, false, true).logo_alpha), 1.0F, 1e-6F) &&
                sample_gameboot(G::prototype_finished, false, true).finished &&
                sample_gameboot(G::prototype_finished, false, true).black_alpha >= 1.0,
            "Prototype gameboot logo holds through the burst and leaves on black");
    const auto std_pack = resolve_boot_pack(BootPackKind::coldboot, "Standard", {});
    const auto p90_pack = resolve_boot_pack(BootPackKind::coldboot, "Prototype 0.90", {});
    require(std_pack.style == BootStyle::standard && p90_pack.style == BootStyle::prototype_090,
            "Built-in Standard and Prototype 0.90 boot packs resolve cleanly");

    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / "openxmb-boot-branding-test";
    const auto pack_dir = dir / "boot" / "coldboot" / "mine";
    fs::remove_all(dir);
    fs::create_directories(pack_dir);
    const auto logo = pack_dir / "logo.svg";
    std::ofstream(logo) << "<svg/>";
    const auto dropped = resolve_boot_pack(BootPackKind::coldboot, "mine", {dir});
    require(dropped.logo_path.filename() == "logo.svg", "coldboot packs pick up a dropped-in SVG logo");

    const auto branded = [](BootPackKind kind, std::vector<BootBranding> sources) {
      auto pack = resolve_boot_pack(kind, "Standard", {});
      apply_boot_branding(pack, kind, sources);
      return pack;
    };
    const auto mine = branded(BootPackKind::coldboot, {{"Mine", {}}, {"Theme", logo}});
    require(mine.branded && mine.identity_text == "Mine" && mine.logo_path.empty(),
            "text from Settings beats the theme's logo");
    const auto themed = branded(BootPackKind::gameboot, {{"", dir / "gone.png"}, {"Theme", logo}});
    require(themed.wordmark == "Theme" && themed.logo_path == logo, "a missing logo falls through to the theme");
    require(!branded(BootPackKind::gameboot, {{}, {}}).branded, "nothing chosen leaves the pack alone");
    fs::remove_all(dir);
  }

  // 15. One wave from boot to game: the intros may change its light, never
  // jump its shape. Movement is measured in 1080p pixels per 60 Hz frame.
  {
    const auto home = resolve_firmware_scene(12.0F);
    struct Motion { double fastest{0.0}; double roughest{0.0}; };
    const auto watch = [](double begin, double from, double to, auto scene_at) {
      FirmwareWaveSimulation sim;
      Motion motion;
      auto last = sim.control_grid();
      double last_speed = -1.0;
      for (int i = 0; begin + i / 60.0 < to; ++i) {
        const double t = begin + i / 60.0;
        sim.update(t, scene_at(t), 16.0F / 9.0F, false, false);
        const auto &now = sim.control_grid();
        double moved = 0.0;
        int seen = 0;
        for (std::size_t p = 0; i > 0 && p < now.size(); ++p) {
          const double x = now[p][0] / now[p][3], y = now[p][1] / now[p][3];
          if (std::abs(x) > 1.1 || std::abs(y) > 1.1) continue;
          moved += std::hypot((x - last[p][0] / last[p][3]) * 960.0, (y - last[p][1] / last[p][3]) * 540.0);
          ++seen;
        }
        last = now;
        if (seen == 0) continue;
        const double speed = moved / seen;
        if (t >= from) motion.fastest = std::max(motion.fastest, speed);
        // A fresh wave starts from rest, which is not a jump.
        if (i > 3 && last_speed >= 0.0) motion.roughest = std::max(motion.roughest, std::abs(speed - last_speed));
        last_speed = speed;
      }
      return motion;
    };
    // The opening shows separate folds. The presets' own gather shuts them to under 0.1.
    {
      FirmwareWaveSimulation sim;
      double tightest = 1.0;
      for (int i = 0; i <= 120; ++i) {
        const double t = i / 60.0;
        const auto scene = resolve_firmware_coldboot_scene_prototype_090(t, 12.0F);
        sim.update(t, scene, 16.0F / 9.0F, false, false);
        if (t < 0.4) continue;
        const auto &now = sim.control_grid();
        std::vector<double> heights;
        for (std::size_t b = 0; b < kFirmwareControlGridSize; ++b) {
          double x = 0.0, low = 9.0, high = -9.0;
          for (std::size_t a = 0; a < kFirmwareControlGridSize; ++a) {
            const auto &p = now[a * kFirmwareControlGridSize + b];
            x += p[0] / p[3] / static_cast<double>(kFirmwareControlGridSize);
            low = std::min(low, static_cast<double>(p[1] / p[3]));
            high = std::max(high, static_cast<double>(p[1] / p[3]));
          }
          if (x > 0.0 && x < 1.1) heights.push_back((high - low) / 2.0);
        }
        std::ranges::sort(heights);
        tightest = std::min(tightest, heights.empty() ? 0.0 : heights[heights.size() / 2]);
      }
      require(tightest > 0.15, "Prototype coldboot opens on separate folds");
    }
    const auto idle = watch(30.0, 30.0, 40.0, [&](double) { return home; });
    require(idle.fastest > 0.05 && idle.fastest < 1.0, "the home wave drifts gently");
    const auto boot = watch(0.0, 6.6, 20.0, [](double t) {
      return resolve_firmware_coldboot_scene_prototype_090(t, 12.0F);
    });
    require(boot.fastest < 1.0 && boot.roughest < 0.6, "Prototype coldboot hands its wave to the home screen");
    const auto launch = watch(30.0, 30.0, 32.4, [&](double t) {
      return t < 30.5 ? home : resolve_firmware_gameboot_scene_prototype_090(t - 30.5, home);
    });
    require(launch.fastest < 1.0, "Prototype gameboot carries on from the home wave");
    // Skipping the warning brings the menu forward 7 s; the wave must not notice.
    const auto skipped = watch(0.0, 6.6, 20.0, [](double t) {
      return resolve_firmware_coldboot_scene_prototype_090(t < 8.0 ? t : t + 7.65, 12.0F, t);
    });
    require(skipped.fastest < 1.0 && skipped.roughest < 0.6, "skipping the warning leaves the wave alone");
    {
      FirmwareWaveSimulation sim;
      double left = 9.0;
      for (int i = 0; i <= 204; ++i) {
        sim.update(30.0 + i / 60.0, resolve_firmware_gameboot_scene_prototype_090(i / 60.0, home), 16.0F / 9.0F, false, false);
      }
      for (const auto &p : sim.control_grid()) if (p[3] > 0.0F) left = std::min(left, static_cast<double>(p[0] / p[3]));
      require(left > 1.0, "the Prototype gameboot wave has left the screen before black");
    }
    const auto burst = watch(30.0, 30.0, 33.4, [&](double t) {
      return t < 30.5 ? home : resolve_firmware_gameboot_scene_prototype_090(t - 30.5, home);
    });
    require(burst.roughest < 0.6, "the gameboot burst gathers without a jump");
    const auto retail = watch(30.0, 30.0, 34.5, [&](double t) {
      return t < 30.5 ? home : resolve_firmware_gameboot_scene(t - 30.5, home);
    });
    require(retail.roughest < 1.0, "Standard gameboot pushes in once, without stops");

    // The lattice clock restarts at 100 (about 13 minutes) without a seam.
    const auto wrap = watch(795.0, 795.0, 815.0, [&](double) { return home; });
    require(wrap.fastest < 4.0 && wrap.roughest < 0.2, "the wave's clock restarts unseen");

    // A stall while a game loads picks the wave up where it was.
    FirmwareWaveSimulation stalled;
    stalled.update(30.0, home, 16.0F / 9.0F, false, false);
    const auto before = stalled.control_grid();
    stalled.update(37.0, home, 16.0F / 9.0F, false, false);
    double drift = 0.0;
    for (std::size_t p = 0; p < before.size(); ++p) {
      drift = std::max(drift, static_cast<double>(std::abs(stalled.control_grid()[p][1] / stalled.control_grid()[p][3] -
                                                           before[p][1] / before[p][3])));
    }
    require(drift > 0.0 && drift < 0.15, "a long stall does not restart the wave");
  }

  std::cout << "firmware wave contracts passed\n";
  return 0;
}
