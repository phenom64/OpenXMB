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

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace openxmb::xmb {

inline constexpr std::uint32_t kFirmwareRibbonGridSize = 128;
inline constexpr std::uint32_t kFirmwareRibbonVertexCount =
    kFirmwareRibbonGridSize * kFirmwareRibbonGridSize;
inline constexpr std::uint32_t kFirmwareRibbonIndexCount = 35306;
inline constexpr std::uint32_t kFirmwareRibbonRestartIndex = 0xFFFFFFFFu;
inline constexpr std::uint32_t kFirmwareControlGridSize = 19;
inline constexpr std::uint32_t kFirmwareMaxParticles = 2044;
inline constexpr std::uint32_t kFirmwarePaletteWidth = 64;
inline constexpr std::uint32_t kFirmwarePaletteHeight = 32;

// Particle system parameters (PARTICLES.mnu and its per-scene overrides). The
// defaults are the base file; scenes such as gameboot3/4 swap in their own set.
// "global alpha" lives in FirmwareSceneParams::particle_global_alpha.
struct FirmwareParticleParams {
  // Emission
  float emit_vel_min{0.15064F};
  float emit_vel_mul{0.19F};
  float emit_vel_var{0.282567F};
  float emit_cone_deg{51.8695F};
  float emit_neg_prob{0.173899F};
  float emit_vel_zscale{0.0F};
  float emit_per_frame{16.6539F};
  float emit_prob{0.479115F};
  // Motion
  float aging_speed{0.00285223F};
  float aging_variance{0.493003F};
  float friction{0.030551F};
  float spin_time_scale{2.74F};
  float delta_time{0.0088883F};
  float gravity{-6.8e-05F};
  std::array<float, 3> wind_dir{0.340188F, 0.0F, 0.35F};
  float wind_scale{0.0F};
  float brownian_scale{0.225311F};
  // Lighting
  float specular_power{35.2904F};
  float specular_coeff{74.74F};
  float lambert_coeff{8.0F};
  float exposure{0.0390458F};
  float fresnel{1.33319F};
  float color_control{1.0F};
  float iridescent_exp{1.0F};
  // Size and depth of field
  float size_middle{0.0536233F};
  float size_near{0.0772033F};
  float size_far{0.874062F};
  float near_focus{6.12435F};
  float near_focus_dist{1.3193F};
  float near_focus_pow{2.47206F};
  float near_darkness{6.24028F};
  float near_fuzziness{3.79F};
  float far_focus{12.8327F};
  float far_focus_dist{3.54129F};
  float far_focus_pow{1.83324F};
  float far_darkness{13.9F};
  float near_align{0.722F};
  float size_align{13.19F};
  // Glare sprites
  float glare{0.159705F};
  float glare_scale{5.44386F};
  float glare_p1{0.99F};
  float glare_p2{4.44F};
};

// ICONS.mnu: glass icon lighting. Defaults are override/day; every
// time-of-day override changes the glass amount, the time colour mix and
// the light angles (the key light swings round with the hour).
struct FirmwareIconParams {
  float glass{0.152523F};          // GLASS
  float time_color_mix{0.486059F}; // TIME COLOR MIX
  float expose{1.1574F};           // EXPOSE
  std::array<float, 2> lit1_deg{22.4976F, 289.969F}; // LIT1 ANG Z, LIT1 ANG X
  std::array<float, 2> lit2_deg{282.47F, 289.969F};  // LIT2 ANG Z, LIT2 ANG X
};

// How much of each FFD lattice shapes the ribbon. The crossfade is linear, so
// scenes blend by blending weights.
struct FirmwareFfdMix {
  float retail{1.0F};
  float prototype_surge{0.0F}; // 0.90 FFD SHADER 2, the red swell
  float prototype_twist{0.0F}; // 0.90 FFD SHADER 1, turns over across the width
};

// Parameters interpolated across the four time-of-day scenes (night, dawn/yoake,
// day, dusk/higure) from LINE1.mnu, BACKGROUND.mnu, and HDR.mnu.
struct FirmwareSceneParams {
  // Ribbon shading & geometry (LINE1.mnu)
  float damping{0.0001F};
  float length{0.306001F};
  float tension{0.25F};
  float spacing{407.658F};
  float thinness{1.0F};
  float brightness{0.701917F};
  float mipmap_bias{1.86707F};
  float fresnel{0.638971F};
  float falloff{1.00318F};
  float timestep{2.0F};
  float perturbation{0.1F};
  std::array<float, 3> pos{-8.2F, -1.08844F, -6.40287F};
  std::array<float, 3> ang_axis{-0.994157F, 0.0867576F, 0.065364F};
  float ang_rot_deg{18.1208F};
  std::array<float, 3> end_amp{3.0F, 0.4F, 0.2F};
  std::array<float, 3> ffd_scale1{5.67726F, 1.00077F, 1.0F};
  std::array<float, 3> ffd_scale2{3.2F, 1.27579F, 2.88782F};
  // FFD PARAM 1: the sheet stays gathered to the right-hand edge's side of this
  // x and opens out past it, so sliding it folds or unfolds the ribbon.
  float ffd_pinch_x{-1.33509F};
  FirmwareFfdMix ffd_mix{};

  // Background gradient multipliers & day/night curves (BACKGROUND.mnu)
  int colour_shader{0};    // 0 = back_colours0 (monthly/TOD), 1 = back_colours1 (music/welcome)
  float fovy_deg{71.846F}; // BACKGROUND.mnu FOVY (71.846 -> 53.0 deg actual vertical FOV)
  std::array<float, 3> bg_colour1{1.0F, 1.0F, 1.0F};
  std::array<float, 3> bg_colour2{1.0F, 1.0F, 1.0F};
  std::array<float, 3> ribbon_colour3{0.847347F, 0.846155F, 0.846448F};
  std::array<float, 3> ribbon_colour4{0.92487F, 0.922603F, 0.922933F};
  float night_blend{0.499947F};
  float night2day_begin{0.0F};
  float night2day_end{5.16611F};
  float day2night_begin{18.498F};
  float day2night_end{20.3312F};
  float day_spread{2.68038F};
  float night_white_bias{0.486059F};

  // HDR composite & glare (HDR.mnu)
  float exposure{1.05F};
  float white_level{0.899181F};
  float glare_level{1.10245F};
  float glare_thresh{0.738857F};
  std::array<float, 3> gaussian_rad{1.23888F, 1.43176F, 1.55787F};
  float glare_sum_pow{0.557478F};
  float particle_global_alpha{1.0F};

  // PARTICLES.mnu (base file or this scene's override)
  FirmwareParticleParams particles{};

  // ICONS.mnu (this scene's override; scenes without one keep their base's)
  FirmwareIconParams icons{};
};

enum class FirmwareScenePreset : std::uint8_t {
  time_of_day = 0,
  coldboot1,
  coldboot2,
  gameboot1,
  gameboot2,
  gameboot3,
  gameboot4,
  gameboot5,
  initial_setting,
  music_1,
  welcome_1,
  welcome_2,
  black,
  bright,
};

// Uniforms for the 64x32 background colour shader (back_colours0).
struct FirmwareBackgroundUniforms {
  int month_curr{0};       // [0..11]
  int month_next{1};       // [0..11]
  float day_time{1200.0F}; // [0..2400], noon = 1200
  float night_time{1200.0F};
  float month_time{15.0F}; // day of month in [1..31]
  float night_brightness{0.486059F};
  float night_day_blend{1.0F};
  float alpha{1.0F};
};

// GPU vertex layout for the 128x128 deformed ribbon mesh (std430 / vertex buffer).
struct alignas(16) FirmwareRibbonVertex {
  std::array<float, 4> pos{};  // clip-space xyzw (OpenGL convention, Y flipped in VS)
  std::array<float, 4> nrm{};  // unnormalized clip-space cross(dP/dr, dP/dc), w = 0
  std::array<float, 4> uv{};   // x = r/127, y = fade(r)*fade(c), z = 0, w = 0
};
static_assert(sizeof(FirmwareRibbonVertex) == 48);

// GPU instance layout for the 2,044 particles (consumed by both passes).
struct alignas(16) FirmwareParticleInstance {
  std::array<float, 4> pos_alpha{}; // world xyz, w = age_alpha (0 if inactive)
  std::array<float, 4> rot_quat{};  // unit quaternion (qx, qy, qz, qw)
};
static_assert(sizeof(FirmwareParticleInstance) == 32);

// Resolves smooth piecewise-linear scene parameters for local_hour in [0, 24).
[[nodiscard]] FirmwareSceneParams
resolve_firmware_scene(float local_hour) noexcept;

// Resolves a named firmware override preset from lines.qrc/override/.
[[nodiscard]] FirmwareSceneParams
resolve_firmware_preset(FirmwareScenePreset preset,
                        float local_hour = 12.0F) noexcept;

// Blends two firmware scene parameter sets linearly (t in [0, 1]).
[[nodiscard]] FirmwareSceneParams
blend_firmware_scenes(const FirmwareSceneParams &a,
                      const FirmwareSceneParams &b, float t) noexcept;

// Resolves the 1:1 PS3 coldboot1 -> coldboot2 -> active TOD wave sequence
// synchronized to elapsed boot seconds (0..18.5s).
[[nodiscard]] FirmwareSceneParams
resolve_firmware_coldboot_scene(double boot_elapsed_seconds,
                                float local_hour) noexcept;

// Prototype 0.90 coldboot: the XMB 0.89 mod's own scenes and script. The red
// swell grows from the right, crosses the screen, then drains to the user's sky.
// `shape_seconds` keeps the shape on its own clock when the warning is skipped;
// it reaches the home wave at kPrototypeSettledSeconds.
inline constexpr double kPrototypeSettledSeconds = 15.5;
[[nodiscard]] FirmwareSceneParams
resolve_firmware_coldboot_scene_prototype_090(double boot_elapsed_seconds,
                                              float local_hour,
                                              std::optional<double> shape_seconds = {}) noexcept;

// The wave coming back from a game: coldboot1's black sky exposing into the
// time of day's as `sky` goes 0 -> 1 (sample_session_return).
[[nodiscard]] FirmwareSceneParams
resolve_firmware_return_scene(double sky, float local_hour) noexcept;

// Resolves the game launch wave, timed to anim_gameboot (BG2 at 0 s, BG3 at
// 0.5 s, Finished at 2.8 s): gameboot1 -> gameboot2 -> gameboot3 -> gameboot4.
[[nodiscard]] FirmwareSceneParams
resolve_firmware_gameboot_scene(double gameboot_elapsed_seconds,
                                const FirmwareSceneParams &base_scene) noexcept;

// Prototype 0.90 gameboot: the silver wave holds behind the logo for two
// seconds, then collapses into the red burst.
[[nodiscard]] FirmwareSceneParams
resolve_firmware_gameboot_scene_prototype_090(
    double gameboot_elapsed_seconds,
    const FirmwareSceneParams &base_scene) noexcept;

// Resolves back_colours0 uniforms from civil calendar date/time.
[[nodiscard]] FirmwareBackgroundUniforms
resolve_firmware_background_uniforms(int month_zero_based, int day_of_month,
                                     float local_hour,
                                     const FirmwareSceneParams &scene) noexcept;

// Evaluates the analytic 6x6 Chebyshev polynomial model of the 64x32 monthly
// day or night palette into linear RGBA32F texels (row 0 = horizon/bottom,
// row 31 = sky/top). Zero external textures required.
void evaluate_firmware_palette_64x32(
    int month_zero_based, bool night,
    std::array<float, kFirmwarePaletteWidth * kFirmwarePaletteHeight * 4> &out_rgba) noexcept;

// Evaluates the exact 128x1 FFD lattice shader (ffd_shader1) for _Time = t.
// Output layout: flat index = iw * 32 + iv * 8 + iu, 4 floats (x, y, 0, 0).
void evaluate_firmware_ffd_lattice(
    float ffd_time, std::array<std::array<float, 4>, 128> &out_lattice) noexcept;

// Same layout, with the retail and 0.90 shapes blended by `mix`.
void evaluate_firmware_ffd_lattice(
    float ffd_time, const FirmwareFfdMix &mix,
    std::array<std::array<float, 4>, 128> &out_lattice) noexcept;

// Builds the exact 35,306-index strip buffer (8 column tiles, 0xFFFFFFFF restart).
[[nodiscard]] std::vector<std::uint32_t> build_firmware_ribbon_indices();

// Builds the exact 4x4 column-major MVP matrix for the ribbon (fovy = 53.0 deg,
// near = 0.1, far = 1000.1, V = Translate(0, 0, -2), M = Translate(POS) * Rotate(ANG_ROT, ANG)).
[[nodiscard]] std::array<float, 16>
build_firmware_ribbon_mvp(const FirmwareSceneParams &scene,
                          float aspect = 16.0F / 9.0F) noexcept;

// Builds column-major View, Projection, and ViewProjection matrices for particles
// (matching camera at (0, 0, +2) looking down -Z, fovy = 53.0 deg).
void build_firmware_camera_matrices(float aspect,
                                    std::array<float, 16> &out_view,
                                    std::array<float, 16> &out_proj,
                                    std::array<float, 16> &out_vp) noexcept;

// Computes normalized 15-tap separable Gaussian weights (k = 0..7) for a single
// RGB channel radius from HDR.mnu.
[[nodiscard]] std::array<float, 8>
compute_firmware_gaussian_weights(float radius) noexcept;

// Computes the 6 mip accumulation weights (m = 0..5, 128x64 down to 4x2)
// from HDR.mnu GLARE LEVEL and GLARE SUM POW.
[[nodiscard]] std::array<float, 6>
compute_firmware_glare_weights(float glare_level, float glare_sum_pow) noexcept;

// Complete deterministic CPU simulation for the 19x19 spring-mass ribbon,
// 11x7x7 tricubic B-spline FFD, 16x16 bicubic patch mesh, and 2,044 particles.
class FirmwareWaveSimulation {
public:
  FirmwareWaveSimulation() noexcept;

  // Advances (or deterministically seeks when seconds is pinned or jumps) the
  // ribbon + FFD + particle simulation. When evaluate_cpu_mesh is false, only
  // the 19x19 clip-space control grid (5.6 KiB) is updated for GPU evaluation.
  void update(double seconds, const FirmwareSceneParams &scene,
              float aspect = 16.0F / 9.0F,
              bool simulate_particles = true,
              bool evaluate_cpu_mesh = true) noexcept;

  [[nodiscard]] const std::array<std::array<float, 4>,
                                 kFirmwareControlGridSize * kFirmwareControlGridSize> &
  control_grid() const noexcept {
    return clip_ctrl_;
  }

  [[nodiscard]] const std::vector<FirmwareRibbonVertex> &
  ribbon_vertices() const noexcept {
    return vertices_;
  }

  [[nodiscard]] const std::vector<FirmwareParticleInstance> &
  particles() const noexcept {
    return particle_instances_;
  }

  [[nodiscard]] std::uint32_t active_particle_count() const noexcept {
    return active_particles_;
  }

  // Injects a PARTICLES_UI.mnu directional navigation impulse (icon wind = 11.3877,
  // brownian = 0.60) that swirls the bokeh dust on XMB D-pad navigation.
  void inject_ui_wind(float dir_x, float dir_y, float strength = 1.0F) noexcept;

  void reset() noexcept;

  // Opens on the same folds every time, however long loading took.
  void restart() noexcept;

private:
  struct ParticleState {
    std::array<float, 3> pos{};
    float age{-666.0F}; // -666 sentinel = inactive
    std::array<float, 3> vel{};
    float aging_speed{0.00285223F};
    std::array<float, 4> rot{0.0F, 0.0F, 0.0F, 1.0F};
  };

  void settle_cloth() noexcept;
  void step_cloth(const FirmwareSceneParams &scene) noexcept;
  void advance_lattice_clock(float step) noexcept;
  void evaluate_control_points(const FirmwareSceneParams &scene, float ffd_time,
                               float aspect) noexcept;
  void evaluate_ribbon_mesh(const FirmwareSceneParams &scene, float ffd_time,
                            float aspect) noexcept;
  void reset_particles() noexcept;
  void step_particles(const FirmwareSceneParams &scene) noexcept;
  float next_rand_neg1_to_1() noexcept;
  float next_rand_0_to_1() noexcept;

  // 19x19 spring-mass cloth state
  std::array<std::array<float, 3>, kFirmwareControlGridSize * kFirmwareControlGridSize>
      cloth_pos_{};
  std::array<std::array<float, 3>, kFirmwareControlGridSize * kFirmwareControlGridSize>
      cloth_vel_{};
  // Where the sheet was one tick ago, so any refresh rate draws between ticks
  std::array<std::array<float, 3>, kFirmwareControlGridSize * kFirmwareControlGridSize>
      cloth_prev_{};
  std::uint32_t cloth_noise_{0};
  float edge_phase_{0.0F};
  // World-space deformed 19x19 points (for particle emission along ribbon)
  std::array<std::array<float, 3>, kFirmwareControlGridSize * kFirmwareControlGridSize>
      world_ctrl_{};
  // Clip-space deformed 19x19 control points (uploaded directly as 5.6 KiB UBO)
  std::array<std::array<float, 4>, kFirmwareControlGridSize * kFirmwareControlGridSize>
      clip_ctrl_{};

  // Precomputed 128x19 B-spline value & derivative matrices
  std::array<float, kFirmwareRibbonGridSize * kFirmwareControlGridSize> bspline_M_{};
  std::array<float, kFirmwareRibbonGridSize * kFirmwareControlGridSize> bspline_D_{};

  // Output ribbon vertices (allocated once in constructor)
  std::vector<FirmwareRibbonVertex> vertices_;

  // Particle simulation state (Park-Miller LCG matching particles.elf)
  std::vector<ParticleState> particle_state_;
  std::vector<FirmwareParticleInstance> particle_instances_;
  std::uint32_t active_particles_{0};
  std::uint32_t rng_state_{0x98756161u};
  float emit_accum_{0.0F};
  std::array<float, 2> ui_wind_vel_{0.0F, 0.0F};
  float ui_wind_brownian_{0.0F};

  double last_seconds_{-1.0};
  double origin_seconds_{0.0};
  bool restarting_{false};
  double sim_accum_{0.0};
  float sim_ffd_time_{0.0F};
  // The lattice clock restarts at 100 and fades over from its old shape
  float old_ffd_time_{0.0F};
  float old_ffd_fade_{0.0F};
  bool initialized_{false};
};

} // namespace openxmb::xmb
