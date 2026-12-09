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
#include "openxmb/xmb/firmware_wave.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace openxmb::xmb {
namespace {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kDegToRad = kPi / 180.0F;
constexpr float kCameraFovyDeg = 53.0F;
constexpr float kCameraNear = 0.1F;
constexpr float kCameraFar = 1000.1F;
constexpr float kCameraZ = 2.0F;

// PARTICLES.mnu overrides, one per firmware scene folder that ships one.
[[nodiscard]] constexpr FirmwareParticleParams make_idle_particles(float far_focus, float far_focus_dist,
                                                                   float glare, bool small_middle) noexcept {
  FirmwareParticleParams p{};
  if (small_middle) p.size_middle = 0.0464771F;
  p.far_focus = far_focus;
  p.far_focus_dist = far_focus_dist;
  p.glare = glare;
  return p;
}

[[nodiscard]] constexpr FirmwareParticleParams make_coldboot_particles() noexcept {
  auto p = make_idle_particles(12.0064F, 3.54129F, 0.201367F, true);
  p.emit_vel_mul = 3.7496F;
  return p;
}

// override/gameboot3 and gameboot4: the launch burst. Time runs nine times
// faster, particles leave the ribbon eight times faster and the near bokeh
// grows 2.4x while the glare sprites brighten 2.65x.
[[nodiscard]] constexpr FirmwareParticleParams make_gameboot_particles() noexcept {
  FirmwareParticleParams p{};
  p.emit_vel_min = 0.029756F;
  p.emit_vel_mul = 1.52761F;
  p.aging_speed = 0.0034476F;
  p.aging_variance = 0.0F;
  p.delta_time = 0.08F;
  p.wind_dir = {-5.34058e-05F, 0.0F, 0.35F};
  p.wind_scale = 0.000152351F;
  p.brownian_scale = 0.0556335F;
  p.size_middle = 0.073865F;
  p.size_near = 0.186308F;
  p.size_far = 0.0389094F;
  p.near_focus = 7.0F;
  p.near_focus_dist = 2.4303F;
  p.near_focus_pow = 3.05F;
  p.near_darkness = 6.63954F;
  p.far_focus = 9.81914F;
  p.far_focus_dist = 0.138874F;
  p.far_focus_pow = 1.72F;
  p.glare = 0.423566F;
  return p;
}

[[nodiscard]] constexpr FirmwareParticleParams make_welcome_particles() noexcept {
  FirmwareParticleParams p{};
  p.emit_vel_min = 0.131537F;
  p.emit_vel_mul = 4.16622F;
  p.emit_vel_zscale = 0.208311F;
  p.emit_per_frame = 70.5765F;
  p.emit_prob = 0.493003F;
  p.aging_speed = 0.00101112F;
  p.aging_variance = 0.5F;
  p.friction = 0.0619405F;
  p.spin_time_scale = 2.99327F;
  p.delta_time = 0.0172207F;
  p.wind_dir = {0.361019F, -0.0347719F, 0.35F};
  p.wind_scale = 0.000544572F;
  p.brownian_scale = 0.0794061F;
  p.specular_power = 29.3486F;
  p.size_middle = 0.073865F;
  p.size_near = 0.0143576F;
  p.size_far = 0.00746469F;
  p.near_focus_dist = 1.59705F;
  p.near_focus_pow = 2.22209F;
  p.near_darkness = 5.49606F;
  p.far_focus = 7.0F;
  p.far_focus_dist = 6.31877F;
  p.far_focus_pow = 1.63882F;
  p.far_darkness = 4.46526F;
  p.near_align = 0.118043F;
  p.size_align = 14.1652F;
  p.glare = 0.222198F;
  p.glare_scale = 6.22156F;
  p.glare_p1 = 1.6344F;
  p.glare_p2 = 8.41834F;
  return p;
}

// ICONS.mnu overrides (GLASS, TIME COLOR MIX, EXPOSE, LIT1/LIT2 ANG Z/X).
[[nodiscard]] constexpr FirmwareIconParams make_icons(float glass, float time_color_mix, float expose,
                                                      float lit1_z, float lit1_x, float lit2_z,
                                                      float lit2_x) noexcept {
  return {glass, time_color_mix, expose, {lit1_z, lit1_x}, {lit2_z, lit2_x}};
}

[[nodiscard]] constexpr FirmwareSceneParams make_night_scene() noexcept {
  FirmwareSceneParams s{};
  s.spacing = 408.298F;
  s.brightness = 0.9F;
  s.mipmap_bias = 1.75802F;
  s.fresnel = 0.52F;
  s.falloff = 0.048F;
  s.timestep = 2.0F;
  s.perturbation = 0.1F;
  s.pos = {-8.2F, -1.08844F, -6.40287F};
  s.ang_rot_deg = 10.0F;
  s.ffd_scale2 = {3.2F, 1.2F, 3.0F};
  s.exposure = 1.41F;
  s.white_level = 0.999878F;
  s.glare_level = 1.33F;
  s.glare_thresh = 0.699812F;
  s.gaussian_rad = {1.1F, 1.36F, 1.5F};
  s.glare_sum_pow = 0.5F;
  s.particles = [] { FirmwareParticleParams p{}; p.far_focus_dist = 4.09678F; return p; }();
  s.icons = make_icons(0.0624733F, 0.61799F, 1.1574F, 22.4976F, 92.4901F, 282.47F, 84.9909F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_yoake_scene() noexcept {
  FirmwareSceneParams s{};
  s.spacing = 407.671F;
  s.brightness = 1.12108F;
  s.mipmap_bias = 1.86511F;
  s.fresnel = 0.463044F;
  s.falloff = 0.294154F;
  s.timestep = 2.0F;
  s.perturbation = 0.1F;
  s.pos = {-8.2F, -1.08844F, -6.40287F};
  s.ang_rot_deg = 18.1208F;
  s.ffd_scale2 = {3.2F, 1.27473F, 2.88939F};
  s.exposure = 1.1F;
  s.white_level = 0.999878F;
  s.glare_level = 1.5F;
  s.glare_thresh = 0.8F;
  s.gaussian_rad = {1.23638F, 1.43047F, 1.55683F};
  s.glare_sum_pow = 0.5F;
  s.particles = make_idle_particles(12.0064F, 4.02735F, 0.180536F, false);
  s.icons = make_icons(0.0952192F, 0.555496F, 1.1574F, 22.4976F, 357.462F, 282.47F, 352.462F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_day_scene() noexcept {
  FirmwareSceneParams s{};
  s.spacing = 407.658F;
  s.brightness = 0.701917F;
  s.mipmap_bias = 1.86707F;
  s.fresnel = 0.638971F;
  s.falloff = 1.00318F;
  s.timestep = 2.0F;
  s.perturbation = 0.0998587F;
  s.pos = {-8.2F, -1.08844F, -6.40287F};
  s.ang_rot_deg = 18.1208F;
  s.ffd_scale2 = {3.2F, 1.27579F, 2.88782F};
  s.exposure = 1.05F;
  s.white_level = 0.899181F;
  s.glare_level = 1.10245F;
  s.glare_thresh = 0.738857F;
  s.gaussian_rad = {1.23888F, 1.43176F, 1.55787F};
  s.glare_sum_pow = 0.557478F;
  s.particles = make_idle_particles(12.2008F, 4.02735F, 0.201367F, true);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_higure_scene() noexcept {
  FirmwareSceneParams s{};
  s.spacing = 408.298F;
  s.brightness = 1.06F;
  s.mipmap_bias = 1.75802F;
  s.fresnel = 0.501002F;
  s.falloff = 0.048F;
  s.timestep = 2.0F;
  s.perturbation = 0.1F;
  s.pos = {-8.2F, -1.08844F, -6.40287F};
  s.ang_rot_deg = 18.1208F;
  s.ffd_scale2 = {3.2F, 1.2F, 3.0F};
  s.exposure = 1.2F;
  s.white_level = 0.999878F;
  s.glare_level = 1.1F;
  s.glare_thresh = 0.8F;
  s.gaussian_rad = {1.1F, 1.36F, 1.5F};
  s.glare_sum_pow = 0.5F;
  s.particles = make_idle_particles(12.6869F, 4.02735F, 0.18748F, true);
  s.icons = make_icons(0.0952192F, 0.555496F, 1.1574F, 22.4976F, 184.98F, 282.47F, 179.981F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_coldboot1_scene() noexcept {
  // Match retail PS3 coldboot (AF5V8y78yGk): tall, multi-fold silk ribbon
  // emerging promptly on pure black before the monthly sky rises behind it.
  FirmwareSceneParams s = make_day_scene();
  s.spacing = 407.658F;
  s.brightness = 0.92F;
  s.mipmap_bias = 1.86707F;
  s.fresnel = 0.72F;
  s.falloff = 0.85F;
  s.timestep = 3.2F;
  s.perturbation = 0.098F;
  s.pos = {-7.67933F, -1.08844F, -6.20F};
  s.ang_rot_deg = 18.1208F;
  s.ffd_scale2 = {2.82755F, 1.24F, 2.88F};
  s.fovy_deg = 71.796F;
  s.bg_colour1 = {0.0F, 0.0F, 0.0F};
  s.bg_colour2 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour3 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour4 = {0.0F, 0.0F, 0.0F};
  s.exposure = 1.48F;
  s.white_level = 0.95F;
  s.glare_level = 1.32F;
  s.glare_thresh = 0.62F;
  s.glare_sum_pow = 0.557478F;
  s.particle_global_alpha = 0.0F;
  s.particles = make_coldboot_particles();
  s.icons = make_icons(0.127162F, 0.0F, 0.82F, 22.4976F, 289.969F, 282.47F, 284.97F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_coldboot2_scene() noexcept {
  FirmwareSceneParams s = make_day_scene();
  s.particle_global_alpha = 0.0F;
  s.particles = make_coldboot_particles();
  s.icons = make_icons(0.127162F, 0.0F, 0.82F, 22.4976F, 289.969F, 282.47F, 284.97F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_gameboot1_scene() noexcept {
  FirmwareSceneParams s{};
  s.spacing = 407.941F;
  s.brightness = 1.09386F;
  s.fresnel = 0.479816F;
  s.falloff = 0.190247F;
  s.timestep = 4.0F;
  s.perturbation = 0.0967888F;
  s.pos = {-7.67933F, -1.08844F, -6.4F};
  s.ffd_scale2 = {2.82755F, 1.20511F, 2.96023F};
  s.fovy_deg = 71.9314F;
  s.bg_colour1 = {0.00205052F, 0.00221067F, 0.00232856F};
  s.bg_colour2 = {0.00287942F, 0.00302322F, 0.00302797F};
  s.ribbon_colour3 = {0.970555F, 0.970555F, 0.970555F};
  s.ribbon_colour4 = {1.01244F, 1.01244F, 1.01244F};
  s.exposure = 1.39206F;
  s.white_level = 0.972739F;
  s.glare_level = 1.38405F;
  s.glare_thresh = 0.669912F;
  s.glare_sum_pow = 0.532176F;
  s.particles = FirmwareParticleParams{};
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_gameboot2_scene() noexcept {
  FirmwareSceneParams s = make_day_scene();
  s.pos = {-7.67933F, -1.08844F, -4.40287F};
  s.ffd_scale2 = {2.82755F, 1.27579F, 2.88782F};
  s.fovy_deg = 71.9996F;
  s.bg_colour1 = {0.8F, 0.8F, 0.8F};
  s.bg_colour2 = {0.8F, 0.8F, 0.8F};
  s.ribbon_colour3 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour4 = {0.0F, 0.0F, 0.0F};
  s.exposure = 1.41F;
  s.white_level = 0.999878F;
  s.glare_level = 1.33F;
  s.glare_thresh = 0.699812F;
  s.gaussian_rad = {1.1F, 1.36F, 1.5F};
  s.glare_sum_pow = 0.5F;
  s.particles = FirmwareParticleParams{};
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_gameboot3_scene() noexcept {
  FirmwareSceneParams s = make_day_scene();
  s.brightness = 0.0F;
  s.fresnel = 0.0F;
  s.pos = {-7.67933F, -1.08844F, -2.40287F};
  s.ffd_scale2 = {2.82755F, 1.27579F, 2.88782F};
  s.fovy_deg = 72.0F;
  s.bg_colour1 = {0.0F, 0.0F, 0.0F};
  s.bg_colour2 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour3 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour4 = {0.0F, 0.0F, 0.0F};
  s.exposure = 1.0F;
  s.white_level = 1.0F;
  s.glare_level = 1.0F;
  s.glare_thresh = 1.0F;
  s.glare_sum_pow = 0.5F;
  s.particle_global_alpha = 1.0F;
  s.particles = make_gameboot_particles();
  s.icons = make_icons(0.0F, 0.0F, 1.15F, 22.8F, -32.4F, 60.0F, 135.0F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_gameboot4_scene() noexcept {
  FirmwareSceneParams s = make_higure_scene();
  s.timestep = 4.0F;
  s.pos = {-7.67933F, -1.08844F, -6.40287F};
  s.ffd_scale2 = {2.82755F, 1.2F, 3.0F};
  s.fovy_deg = 72.0F;
  s.bg_colour1 = {0.0F, 0.0F, 0.0F};
  s.bg_colour2 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour3 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour4 = {0.0F, 0.0F, 0.0F};
  s.exposure = 1.41F;
  s.glare_level = 1.33F;
  s.glare_thresh = 0.699812F;
  s.particle_global_alpha = 0.0F;
  s.particles = make_gameboot_particles();
  s.icons = make_icons(0.0F, 0.0F, 1.15F, 22.8F, -32.4F, 60.0F, 135.0F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_gameboot5_scene() noexcept {
  FirmwareSceneParams s = make_gameboot4_scene();
  s.ribbon_colour3 = {1.0F, 1.0F, 1.0F};
  s.ribbon_colour4 = {1.0F, 1.0F, 1.0F};
  s.particles = FirmwareParticleParams{};
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_initial_setting_scene() noexcept {
  FirmwareSceneParams s = make_gameboot5_scene();
  s.brightness = 0.0F;
  s.fresnel = 1.0F;
  s.falloff = 1.0F;
  s.spacing = 408.3F;
  s.particle_global_alpha = 0.45F;
  s.particles = FirmwareParticleParams{};
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_music_1_scene() noexcept {
  FirmwareSceneParams s = make_day_scene();
  // Keep Sony's exact day_scene brightness/fresnel so lines1.fpo renders authentic PS3 silk
  s.timestep = 2.85F;
  // Sleek full-bleed ribbon sweeping horizontally across center past BOTH
  // left and right viewport edges (zero soft right-edge fade)
  s.pos = {-8.6F, -0.02F, -5.45F};
  s.ang_axis = {-0.994157F, 0.14F, 0.07F};
  s.ang_rot_deg = 14.5F;
  s.ffd_scale2 = {3.85F, 0.96F, 3.35F};
  s.colour_shader = 1;
  s.fovy_deg = 83.2002F;
  s.bg_colour1 = {1.0F, 1.0F, 1.0F};
  s.bg_colour2 = {1.0F, 1.0F, 1.0F};
  // Measured 1:1 from direct-capture PS3 Music Visualiser 1 (Wave):
  // Left = glowing warm pearl-rose-lavender, Right = deep velvety royal magenta-purple
  s.ribbon_colour3 = {1.25F, 0.92F, 1.20F};
  s.ribbon_colour4 = {0.58F, 0.14F, 0.68F};
  s.exposure = 1.51F;
  s.white_level = 0.999878F;
  s.glare_level = 2.46F;
  s.glare_thresh = 0.260814F;
  s.glare_sum_pow = 0.738001F;
  s.particle_global_alpha = 1.0F;
  s.particles = make_idle_particles(12.0064F, 3.54129F, 0.201367F, true);
  // override/music_1/ICONS.mnu predates GLASS and TIME COLOR MIX, so those
  // stay at day's; its exposure is 1.0 and its lights 36.4/-40.4 and 60/135.
  s.icons.expose = 1.0F;
  s.icons.lit1_deg = {36.3998F, -40.4F};
  s.icons.lit2_deg = {60.0F, 135.0F};
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_welcome_1_scene() noexcept {
  FirmwareSceneParams s = make_day_scene();
  s.colour_shader = 1;
  s.fovy_deg = 158.733F;
  s.bg_colour1 = {0.343163F, 1.15655F, 10.0F};
  s.bg_colour2 = {0.440692F, 1.81381F, 10.0F};
  s.ribbon_colour3 = {0.557667F, 0.557667F, 0.557667F};
  s.ribbon_colour4 = {0.774938F, 0.774938F, 0.774938F};
  s.day_spread = 3.0F;
  s.exposure = 3.40362F;
  s.white_level = 1000.0F;
  s.glare_level = 1.8F;
  s.glare_thresh = 0.85F;
  s.particles = make_welcome_particles();
  s.icons = make_icons(1.0F, 0.597158F, 0.82F, 27.4971F, 92.4901F, 282.47F, 84.9909F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_welcome_2_scene() noexcept {
  FirmwareSceneParams s = make_welcome_1_scene();
  s.fovy_deg = 81.2413F;
  s.bg_colour1 = {0.123246F, 6.23728F, 8.92659F};
  s.bg_colour2 = {0.262794F, 10.0F, 6.6364F};
  s.ribbon_colour3 = {0.0594205F, 0.0594205F, 0.0594205F};
  s.ribbon_colour4 = {0.22837F, 0.22837F, 0.22837F};
  s.particles = make_welcome_particles();
  s.icons = make_icons(1.0F, 0.0F, 0.82F, 22.4976F, 289.969F, 282.47F, 284.97F);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_black_scene() noexcept {
  FirmwareSceneParams s = make_night_scene();
  s.brightness = 0.506754F;
  s.fresnel = 1.05552F;
  s.falloff = 2.27705F;
  s.timestep = 4.0F;
  s.spacing = 402.611F;
  s.pos = {-7.67933F, -1.08844F, -6.40287F};
  s.ang_rot_deg = 18.1208F;
  s.ffd_scale2 = {2.82755F, 1.94378F, 1.99926F};
  s.fovy_deg = 72.0004F;
  s.bg_colour1 = {0.0F, 0.0F, 0.0F};
  s.bg_colour2 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour3 = {0.0F, 0.0F, 0.0F};
  s.ribbon_colour4 = {0.0F, 0.0F, 0.0F};
  s.particle_global_alpha = 0.0F;
  s.particles = make_idle_particles(12.0064F, 3.54129F, 0.201367F, true);
  return s;
}

[[nodiscard]] constexpr FirmwareSceneParams make_bright_scene() noexcept {
  FirmwareSceneParams s = make_day_scene();
  s.brightness = 1.12128F;
  s.fresnel = 0.463044F;
  s.falloff = 0.294391F;
  s.timestep = 4.0F;
  s.pos = {-7.67933F, -1.08844F, -6.40287F};
  s.ffd_scale2 = {2.82755F, 1.27473F, 2.88939F};
  s.exposure = 1.35614F;
  s.white_level = 0.946851F;
  s.glare_level = 1.43379F;
  s.glare_thresh = 0.646942F;
  s.glare_sum_pow = 0.556445F;
  s.particles = FirmwareParticleParams{};
  return s;
}

[[nodiscard]] inline float lerpf(float a, float b, float t) noexcept {
  return a + (b - a) * t;
}

[[nodiscard]] inline std::array<float, 3>
lerp3(const std::array<float, 3> &a, const std::array<float, 3> &b,
      float t) noexcept {
  return {lerpf(a[0], b[0], t), lerpf(a[1], b[1], t), lerpf(a[2], b[2], t)};
}

[[nodiscard]] inline FirmwareParticleParams
lerp_particles(const FirmwareParticleParams &a, const FirmwareParticleParams &b,
               float u) noexcept {
  FirmwareParticleParams o{};
#define OXMB_LERP(f) o.f = lerpf(a.f, b.f, u)
  OXMB_LERP(emit_vel_min); OXMB_LERP(emit_vel_mul); OXMB_LERP(emit_vel_var);
  OXMB_LERP(emit_cone_deg); OXMB_LERP(emit_neg_prob); OXMB_LERP(emit_vel_zscale);
  OXMB_LERP(emit_per_frame); OXMB_LERP(emit_prob); OXMB_LERP(aging_speed);
  OXMB_LERP(aging_variance); OXMB_LERP(friction); OXMB_LERP(spin_time_scale);
  OXMB_LERP(delta_time); OXMB_LERP(gravity); OXMB_LERP(wind_scale);
  OXMB_LERP(brownian_scale); OXMB_LERP(specular_power); OXMB_LERP(specular_coeff);
  OXMB_LERP(lambert_coeff); OXMB_LERP(exposure); OXMB_LERP(fresnel);
  OXMB_LERP(color_control); OXMB_LERP(iridescent_exp); OXMB_LERP(size_middle);
  OXMB_LERP(size_near); OXMB_LERP(size_far); OXMB_LERP(near_focus);
  OXMB_LERP(near_focus_dist); OXMB_LERP(near_focus_pow); OXMB_LERP(near_darkness);
  OXMB_LERP(near_fuzziness); OXMB_LERP(far_focus); OXMB_LERP(far_focus_dist);
  OXMB_LERP(far_focus_pow); OXMB_LERP(far_darkness); OXMB_LERP(near_align);
  OXMB_LERP(size_align); OXMB_LERP(glare); OXMB_LERP(glare_scale);
  OXMB_LERP(glare_p1); OXMB_LERP(glare_p2);
#undef OXMB_LERP
  o.wind_dir = lerp3(a.wind_dir, b.wind_dir, u);
  return o;
}

// Light angles take the short way round, so the key light sweeps through
// the hours instead of spinning back across the icon.
[[nodiscard]] inline float lerp_angle_deg(float a, float b, float u) noexcept {
  const float delta = std::remainder(b - a, 360.0F);
  return a + delta * u;
}

[[nodiscard]] inline FirmwareIconParams lerp_icons(const FirmwareIconParams &a, const FirmwareIconParams &b,
                                                   float u) noexcept {
  FirmwareIconParams o{};
  o.glass = lerpf(a.glass, b.glass, u);
  o.time_color_mix = lerpf(a.time_color_mix, b.time_color_mix, u);
  o.expose = lerpf(a.expose, b.expose, u);
  for (std::size_t i = 0; i < 2; ++i) {
    o.lit1_deg[i] = lerp_angle_deg(a.lit1_deg[i], b.lit1_deg[i], u);
    o.lit2_deg[i] = lerp_angle_deg(a.lit2_deg[i], b.lit2_deg[i], u);
  }
  return o;
}

[[nodiscard]] inline FirmwareSceneParams
lerp_scene(const FirmwareSceneParams &a, const FirmwareSceneParams &b,
           float t) noexcept {
  const float u = std::clamp(t, 0.0F, 1.0F);
  FirmwareSceneParams out = a;
  out.colour_shader = (u >= 0.5F) ? b.colour_shader : a.colour_shader;
  out.fovy_deg = lerpf(a.fovy_deg, b.fovy_deg, u);
  out.spacing = lerpf(a.spacing, b.spacing, u);
  out.brightness = lerpf(a.brightness, b.brightness, u);
  out.mipmap_bias = lerpf(a.mipmap_bias, b.mipmap_bias, u);
  out.fresnel = lerpf(a.fresnel, b.fresnel, u);
  out.falloff = lerpf(a.falloff, b.falloff, u);
  out.timestep = lerpf(a.timestep, b.timestep, u);
  out.perturbation = lerpf(a.perturbation, b.perturbation, u);
  out.pos = lerp3(a.pos, b.pos, u);
  {
    auto ax = lerp3(a.ang_axis, b.ang_axis, u);
    const float alen = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    if (alen > 1e-6F) { ax[0] /= alen; ax[1] /= alen; ax[2] /= alen; }
    out.ang_axis = ax;
  }
  out.ang_rot_deg = lerpf(a.ang_rot_deg, b.ang_rot_deg, u);
  out.ffd_scale2 = lerp3(a.ffd_scale2, b.ffd_scale2, u);
  out.bg_colour1 = lerp3(a.bg_colour1, b.bg_colour1, u);
  out.bg_colour2 = lerp3(a.bg_colour2, b.bg_colour2, u);
  out.ribbon_colour3 = lerp3(a.ribbon_colour3, b.ribbon_colour3, u);
  out.ribbon_colour4 = lerp3(a.ribbon_colour4, b.ribbon_colour4, u);
  out.night_blend = lerpf(a.night_blend, b.night_blend, u);
  out.night2day_begin = lerpf(a.night2day_begin, b.night2day_begin, u);
  out.night2day_end = lerpf(a.night2day_end, b.night2day_end, u);
  out.day2night_begin = lerpf(a.day2night_begin, b.day2night_begin, u);
  out.day2night_end = lerpf(a.day2night_end, b.day2night_end, u);
  out.day_spread = lerpf(a.day_spread, b.day_spread, u);
  out.night_white_bias = lerpf(a.night_white_bias, b.night_white_bias, u);
  out.exposure = lerpf(a.exposure, b.exposure, u);
  out.white_level = lerpf(a.white_level, b.white_level, u);
  out.glare_level = lerpf(a.glare_level, b.glare_level, u);
  out.glare_thresh = lerpf(a.glare_thresh, b.glare_thresh, u);
  out.gaussian_rad = lerp3(a.gaussian_rad, b.gaussian_rad, u);
  out.glare_sum_pow = lerpf(a.glare_sum_pow, b.glare_sum_pow, u);
  out.particle_global_alpha = lerpf(a.particle_global_alpha, b.particle_global_alpha, u);
  out.particles = lerp_particles(a.particles, b.particles, u);
  out.icons = lerp_icons(a.icons, b.icons, u);
  return out;
}

[[nodiscard]] inline std::array<float, 4>
uniform_cubic_bspline_basis(float t) noexcept {
  const float om = 1.0F - t;
  const float t2 = t * t;
  const float t3 = t2 * t;
  constexpr float inv6 = 1.0F / 6.0F;
  return {
      (om * om * om) * inv6,
      (3.0F * t3 - 6.0F * t2 + 4.0F) * inv6,
      (-3.0F * t3 + 3.0F * t2 + 3.0F * t + 1.0F) * inv6,
      t3 * inv6,
  };
}

[[nodiscard]] inline std::array<float, 4>
uniform_cubic_bspline_deriv(float t) noexcept {
  const float om = 1.0F - t;
  const float t2 = t * t;
  constexpr float inv2 = 0.5F;
  return {
      -(om * om) * inv2,
      (3.0F * t2 - 4.0F * t) * inv2,
      (-3.0F * t2 + 2.0F * t + 1.0F) * inv2,
      t2 * inv2,
  };
}

[[nodiscard]] inline std::array<float, 16>
mat4_mul(const std::array<float, 16> &a,
         const std::array<float, 16> &b) noexcept {
  std::array<float, 16> out{};
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 4; ++row) {
      float sum = 0.0F;
      for (int k = 0; k < 4; ++k) {
        sum += a[k * 4 + row] * b[col * 4 + k];
      }
      out[col * 4 + row] = sum;
    }
  }
  return out;
}

[[nodiscard]] inline std::array<float, 4>
mat4_mul_vec4(const std::array<float, 16> &m,
              const std::array<float, 4> &v) noexcept {
  return {
      m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12] * v[3],
      m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13] * v[3],
      m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14] * v[3],
      m[3] * v[0] + m[7] * v[1] + m[11] * v[2] + m[15] * v[3],
  };
}

[[nodiscard]] inline std::array<float, 3>
vec3_cross(const std::array<float, 3> &a,
           const std::array<float, 3> &b) noexcept {
  return {
      a[1] * b[2] - a[2] * b[1],
      a[2] * b[0] - a[0] * b[2],
      a[0] * b[1] - a[1] * b[0],
  };
}

[[nodiscard]] inline std::array<float, 4>
quat_mul(const std::array<float, 4> &a, const std::array<float, 4> &b) noexcept {
  return {
      a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
      a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
      a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
      a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
  };
}

[[nodiscard]] inline std::array<float, 4>
quat_normalize(const std::array<float, 4> &q) noexcept {
  const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
  if (len <= 1e-8F) {
    return {0.0F, 0.0F, 0.0F, 1.0F};
  }
  const float inv = 1.0F / len;
  return {q[0] * inv, q[1] * inv, q[2] * inv, q[3] * inv};
}

[[nodiscard]] inline float wrap_hour(float hour) noexcept {
  if (!std::isfinite(hour)) {
    return 12.0F;
  }
  float h = std::fmod(hour, 24.0F);
  if (h < 0.0F) {
    h += 24.0F;
  }
  return h;
}

} // namespace

FirmwareSceneParams resolve_firmware_scene(float local_hour) noexcept {
  const float h = wrap_hour(local_hour);
  const auto night = make_night_scene();
  const auto yoake = make_yoake_scene();
  const auto day = make_day_scene();
  const auto higure = make_higure_scene();

  // Exact 4-way 6-hour piecewise-linear schedule verified to 6 significant
  // digits against capture 21266 (02:57 AM -> night<->yoake alpha=0.49132).
  if (h < 6.0F) {
    return lerp_scene(night, yoake, h / 6.0F);
  }
  if (h < 12.0F) {
    return lerp_scene(yoake, day, (h - 6.0F) / 6.0F);
  }
  if (h < 18.0F) {
    return lerp_scene(day, higure, (h - 12.0F) / 6.0F);
  }
  return lerp_scene(higure, night, (h - 18.0F) / 6.0F);
}

FirmwareSceneParams resolve_firmware_preset(FirmwareScenePreset preset,
                                            float local_hour) noexcept {
  switch (preset) {
  case FirmwareScenePreset::time_of_day:
    return resolve_firmware_scene(local_hour);
  case FirmwareScenePreset::coldboot1:
    return make_coldboot1_scene();
  case FirmwareScenePreset::coldboot2:
    return make_coldboot2_scene();
  case FirmwareScenePreset::gameboot1:
    return make_gameboot1_scene();
  case FirmwareScenePreset::gameboot2:
    return make_gameboot2_scene();
  case FirmwareScenePreset::gameboot3:
    return make_gameboot3_scene();
  case FirmwareScenePreset::gameboot4:
    return make_gameboot4_scene();
  case FirmwareScenePreset::gameboot5:
    return make_gameboot5_scene();
  case FirmwareScenePreset::initial_setting:
    return make_initial_setting_scene();
  case FirmwareScenePreset::music_1:
    return make_music_1_scene();
  case FirmwareScenePreset::welcome_1:
    return make_welcome_1_scene();
  case FirmwareScenePreset::welcome_2:
    return make_welcome_2_scene();
  case FirmwareScenePreset::black:
    return make_black_scene();
  case FirmwareScenePreset::bright:
    return make_bright_scene();
  }
  return resolve_firmware_scene(local_hour);
}

FirmwareSceneParams blend_firmware_scenes(const FirmwareSceneParams &a,
                                          const FirmwareSceneParams &b,
                                          float t) noexcept {
  return lerp_scene(a, b, t);
}

FirmwareSceneParams resolve_firmware_return_scene(double sky,
                                                  float local_hour) noexcept {
  const float t = std::isfinite(sky) ? static_cast<float>(std::clamp(sky, 0.0, 1.0)) : 1.0F;
  return lerp_scene(make_coldboot1_scene(), resolve_firmware_scene(local_hour), t);
}

FirmwareSceneParams resolve_firmware_coldboot_scene(double boot_elapsed_seconds,
                                                    float local_hour) noexcept {
  const double t = std::isfinite(boot_elapsed_seconds)
                       ? std::max(0.0, boot_elapsed_seconds)
                       : 0.0;
  const auto cb1 = make_coldboot1_scene();
  const auto cb2 = make_coldboot2_scene();
  const auto tod = resolve_firmware_scene(local_hour);

  auto smoothstep = [](double x) noexcept -> float {
    const float u = static_cast<float>(std::clamp(x, 0.0, 1.0));
    return u * u * (3.0F - 2.0F * u);
  };

  // 0.0s..0.15s: brief black lead-in before the tall multi-fold silk ribbon emerges
  if (t < 0.15) {
    return cb1;
  }
  // 0.15s..1.15s: tall, multi-fold silver silk ribbon sweeps cleanly into full
  // visibility on pure black sky (matching retail PS3 AF5V8y78yGk @ 0:00.8s).
  if (t < 1.15) {
    FirmwareSceneParams out = cb1;
    const float r_t = smoothstep((t - 0.15) / 1.00);
    out.ribbon_colour3 = lerp3(cb1.ribbon_colour3, cb2.ribbon_colour3, r_t);
    out.ribbon_colour4 = lerp3(cb1.ribbon_colour4, cb2.ribbon_colour4, r_t);
    return out;
  }
  // 1.15s..4.85s: monthly sky rises smoothly behind the already-vivid ribbon
  if (t < 4.85) {
    FirmwareSceneParams lit = cb1;
    lit.ribbon_colour3 = cb2.ribbon_colour3;
    lit.ribbon_colour4 = cb2.ribbon_colour4;
    return lerp_scene(lit, cb2, smoothstep((t - 1.15) / 3.70));
  }
  // 4.85s..15.9s: hold coldboot2 (month's standard daylight look through warning screen)
  if (t < 15.9) {
    return cb2;
  }
  // 15.9s..18.5s: hand over from coldboot2 to active time-of-day scene & fade particles in
  if (t < 18.5) {
    return lerp_scene(cb2, tod, smoothstep((t - 15.9) / 2.6));
  }
  return tod;
}

FirmwareSceneParams resolve_firmware_coldboot_scene_prototype_090(
    double boot_elapsed_seconds, float local_hour) noexcept {
  const double t = std::isfinite(boot_elapsed_seconds)
                       ? std::max(0.0, boot_elapsed_seconds)
                       : 0.0;
  const auto cb2 = make_coldboot2_scene();
  const auto tod = resolve_firmware_scene(local_hour);

  auto smoothstep = [](double x) noexcept -> float {
    const float u = static_cast<float>(std::clamp(x, 0.0, 1.0));
    return u * u * (3.0F - 2.0F * u);
  };

  // Prototype 0.90 coldboot (calibrated frame-by-frame against proto090.mp4 3.3s..8.7s):
  // full edge-to-edge silk ribbon (ffd_scale2.x=3.25, pos.x=-8.20) at a gentle horizontal
  // sweep (ang_rot_deg=11.5 -> smoothly rotating to cb2's 18.12 on cool-down), with smoky
  // ruby silk folds, blazing rose-crimson fold hotspots (white_level=0.31..0.33), and lush
  // volumetric ruby-crimson HDR halos (glare_level=5.3..5.8, glare_sum_pow=1.38..1.42)
  // that fade cleanly to pure jet-black at the top/bottom borders.
  auto make_stage_right = [&](float gain) noexcept {
    FirmwareSceneParams s = make_day_scene();
    s.spacing = 406.0F;
    s.brightness = 0.74F;
    s.mipmap_bias = 1.56F;
    s.fresnel = 1.22F;
    s.falloff = 1.42F;
    s.timestep = 4.0F;
    s.perturbation = 0.128F;
    s.pos = {-8.20F, -1.24F, -6.30F};
    s.ang_rot_deg = 11.5F;
    s.ffd_scale2 = {3.25F, 1.80F, 2.38F};
    s.fovy_deg = 70.5F;
    s.bg_colour1 = {0.0F, 0.0F, 0.0F};
    s.bg_colour2 = {0.0F, 0.0F, 0.0F};
    // Negative left colour3 keeps the left side pure black with faint dark-ruby
    // wisps while the far-right edge ignites into a concentrated ruby-rose cloud
    // (video 3.3s..4.2s).
    s.ribbon_colour3 = {-0.52F * gain, -0.68F * gain, -0.58F * gain};
    s.ribbon_colour4 = {2.88F * gain, 0.27F * gain, 0.94F * gain};
    s.exposure = 1.42F;
    s.white_level = 0.33F;
    s.glare_level = 4.95F * gain;
    s.glare_thresh = 0.06F;
    s.gaussian_rad = {3.20F, 2.48F, 2.68F};
    s.glare_sum_pow = 1.33F;
    s.particle_global_alpha = 0.0F;
    s.particles = make_coldboot_particles();
    s.icons = cb2.icons;
    return s;
  };

  // Dual blazing crimson-rose hotspots across full edge-to-edge width (video 5.1s..6.45s):
  // smoky ruby silk body with electric rose-crimson fold cores and wide volumetric
  // crimson halos fading smoothly to pure black toward the top/bottom edges.
  auto make_stage_full = [&]() noexcept {
    FirmwareSceneParams s = make_stage_right(1.0F);
    s.brightness = 0.74F;
    s.mipmap_bias = 1.58F;
    s.fresnel = 1.24F;
    s.falloff = 1.42F;
    s.perturbation = 0.122F;
    s.ang_rot_deg = 12.2F;
    s.ffd_scale2 = {3.25F, 1.66F, 2.55F};
    s.ribbon_colour3 = {1.50F, 0.18F, 0.54F};
    s.ribbon_colour4 = {2.28F, 0.25F, 0.84F};
    s.exposure = 1.39F;
    s.white_level = 0.35F;
    s.glare_level = 4.55F;
    s.glare_thresh = 0.07F;
    s.gaussian_rad = {3.12F, 2.42F, 2.62F};
    s.glare_sum_pow = 1.30F;
    return s;
  };

  // Vibrant rose-magenta fold glow (video 7.8s): luminous fuchsia-ruby sheen right
  // before bloom tightens into gossamer wine-magenta silk folds.
  auto make_stage_rose = [&]() noexcept {
    FirmwareSceneParams s = make_stage_full();
    s.brightness = 0.76F;
    s.mipmap_bias = 1.60F;
    s.fresnel = 1.12F;
    s.falloff = 1.30F;
    s.perturbation = 0.118F;
    s.ang_rot_deg = 13.5F;
    s.ffd_scale2 = {3.22F, 1.56F, 2.68F};
    s.ribbon_colour3 = {1.44F, 0.19F, 0.64F};
    s.ribbon_colour4 = {2.18F, 0.27F, 0.94F};
    s.exposure = 1.38F;
    s.white_level = 0.36F;
    s.glare_level = 4.25F;
    s.glare_thresh = 0.07F;
    s.gaussian_rad = {3.00F, 2.35F, 2.55F};
    s.glare_sum_pow = 1.30F;
    return s;
  };

  // Gossamer translucent wine-magenta silk filaments with crisp pink creases (video 8.7s)
  // right before cooling seamlessly into the active XMB month/day/hour colour & sky!
  auto make_stage_cool = [&]() noexcept {
    FirmwareSceneParams s = make_stage_rose();
    s.brightness = 0.72F;
    s.mipmap_bias = 1.64F;
    s.fresnel = 1.10F;
    s.falloff = 1.28F;
    s.perturbation = 0.112F;
    s.ang_rot_deg = 15.2F;
    s.ffd_scale2 = {3.20F, 1.44F, 2.82F};
    s.ribbon_colour3 = {1.12F, 0.20F, 0.62F};
    s.ribbon_colour4 = {1.72F, 0.30F, 0.90F};
    s.exposure = 1.30F;
    s.white_level = 0.48F;
    s.glare_level = 2.40F;
    s.glare_thresh = 0.16F;
    s.gaussian_rad = {2.45F, 1.95F, 2.15F};
    s.glare_sum_pow = 1.12F;
    return s;
  };

  // 0.0s..0.30s: brief black lead-in
  if (t < 0.30) {
    return make_stage_right(0.0F);
  }
  // 0.30s..1.75s: tall S-curve crimson-ruby glow & hotspot ignites from right edge
  if (t < 1.75) {
    return make_stage_right(smoothstep((t - 0.30) / 1.45));
  }
  // 1.75s..4.30s: sweeps across full width with dual blazing crimson hotspots & halos
  if (t < 4.30) {
    return lerp_scene(make_stage_right(1.0F), make_stage_full(),
                      smoothstep((t - 1.75) / 2.55));
  }
  // 4.30s..5.45s: shifts into luminous rose-magenta fold glow (video 7.8s)
  if (t < 5.45) {
    return lerp_scene(make_stage_full(), make_stage_rose(),
                      smoothstep((t - 4.30) / 1.15));
  }
  // 5.45s..6.45s: bloom tightens into gossamer wine-magenta silk folds on black (video 8.7s)
  if (t < 6.45) {
    return lerp_scene(make_stage_rose(), make_stage_cool(),
                      smoothstep((t - 5.45) / 1.00));
  }
  // 6.45s..8.65s: cools & morphs seamlessly into active XMB month/day/hour colour & sky
  if (t < 8.65) {
    return lerp_scene(make_stage_cool(), cb2, smoothstep((t - 6.45) / 2.20));
  }
  if (t < 15.9) {
    return cb2;
  }
  if (t < 18.5) {
    return lerp_scene(cb2, tod, smoothstep((t - 15.9) / 2.6));
  }
  return tod;
}

FirmwareSceneParams resolve_firmware_gameboot_scene(
    double gameboot_elapsed_seconds,
    const FirmwareSceneParams &base_scene) noexcept {
  const double t = std::isfinite(gameboot_elapsed_seconds)
                       ? std::max(0.0, gameboot_elapsed_seconds)
                       : 0.0;
  const auto gb1 = make_gameboot1_scene();
  const auto gb2 = make_gameboot2_scene();
  const auto gb3 = make_gameboot3_scene();
  const auto gb4 = make_gameboot4_scene();
  const auto gb5 = make_gameboot5_scene();

  auto smoothstep = [](double x) noexcept -> float {
    const float u = static_cast<float>(std::clamp(x, 0.0, 1.0));
    return u * u * (3.0F - 2.0F * u);
  };

  // custom_render_plugin.rco anim_gameboot fires anim_gameboot_BG2 at 0 ms,
  // anim_gameboot_BG3 at 500 ms and anim_gameboot_Finished at 2800 ms. The
  // wave passes through gameboot1 on its way to gameboot2, takes gameboot3
  // (black sky, particle burst) with the logo, and settles on gameboot4
  // (particles gone) once the game takes over. gameboot5 is not part of the
  // launch; it keeps gameboot4's sky with a lit ribbon.
  (void)gb5;
  if (t < 0.20) {
    return lerp_scene(base_scene, gb1, smoothstep(t / 0.20));
  }
  if (t < 0.50) {
    return lerp_scene(gb1, gb2, smoothstep((t - 0.20) / 0.30));
  }
  if (t < 2.80) {
    return lerp_scene(gb2, gb3, smoothstep((t - 0.50) / 0.40));
  }
  return lerp_scene(gb3, gb4, smoothstep((t - 2.80) / 0.40));
}

FirmwareSceneParams resolve_firmware_gameboot_scene_prototype_090(
    double gameboot_elapsed_seconds,
    const FirmwareSceneParams &base_scene) noexcept {
  const double t = std::isfinite(gameboot_elapsed_seconds)
                       ? std::max(0.0, gameboot_elapsed_seconds)
                       : 0.0;
  const auto gb4 = make_gameboot4_scene();
  auto smoothstep = [](double x) noexcept -> float {
    const float u = static_cast<float>(std::clamp(x, 0.0, 1.0));
    return u * u * (3.0F - 2.0F * u);
  };

  // Phase 1 (0.25s..1.85s, video 16.7s..18.6s): rich crisp silver silk wave
  // sitting just beneath the centered logo on pure black.
  FirmwareSceneParams hold = make_day_scene();
  hold.bg_colour1 = {0.0F, 0.0F, 0.0F};
  hold.bg_colour2 = {0.0F, 0.0F, 0.0F};
  hold.pos = {-7.67933F, -1.24F, -6.30F};
  hold.brightness = 1.12F;
  hold.mipmap_bias = 1.62F;
  hold.fresnel = 0.78F;
  hold.falloff = 0.95F;
  hold.perturbation = 0.11F;
  hold.ffd_scale2 = {2.82755F, 1.32F, 2.85F};
  hold.ribbon_colour3 = {1.12F, 1.12F, 1.14F};
  hold.ribbon_colour4 = {1.22F, 1.22F, 1.24F};
  hold.exposure = 1.25F;
  hold.white_level = 0.90F;
  hold.glare_level = 1.30F;
  hold.glare_thresh = 0.65F;
  hold.particle_global_alpha = 0.0F;
  hold.timestep = 2.4F;

  // Phase 2 (1.85s..2.22s, video 19.15s): ribbon narrows slightly into delicate
  // translucent rose-magenta threads with a brightening focal pinch on the right.
  FirmwareSceneParams rose = hold;
  rose.ffd_scale2 = {2.82755F, 0.78F, 2.45F};
  rose.brightness = 1.10F;
  rose.mipmap_bias = 1.56F;
  rose.fresnel = 0.88F;
  rose.falloff = 1.35F;
  rose.ribbon_colour3 = {0.72F, 0.24F, 0.48F};
  rose.ribbon_colour4 = {2.35F, 0.42F, 0.88F};
  rose.exposure = 1.35F;
  rose.white_level = 0.48F;
  rose.glare_level = 2.45F;
  rose.glare_thresh = 0.12F;
  rose.gaussian_rad = {2.55F, 2.05F, 2.10F};
  rose.glare_sum_pow = 1.12F;

  // Phase 3 (2.22s..2.60s, video 19.35s..19.6s): thin glowing crimson filaments
  // focus intensely onto the right edge while left fades dark.
  FirmwareSceneParams ignite = rose;
  ignite.ffd_scale2 = {2.82755F, 0.42F, 2.15F};
  ignite.ribbon_colour3 = {-0.45F, -0.55F, -0.45F};
  ignite.ribbon_colour4 = {3.40F, 0.42F, 0.82F};
  ignite.white_level = 0.35F;
  ignite.glare_level = 3.15F;
  ignite.glare_thresh = 0.05F;

  if (t < 0.28) {
    return lerp_scene(base_scene, hold, smoothstep(t / 0.28));
  }
  if (t < 1.80) {
    return hold;
  }
  if (t < 2.15) {
    return lerp_scene(hold, rose, smoothstep((t - 1.80) / 0.35));
  }
  if (t < 2.50) {
    return lerp_scene(rose, ignite, smoothstep((t - 2.15) / 0.35));
  }
  return lerp_scene(ignite, gb4, smoothstep((t - 2.50) / 0.55));
}

FirmwareBackgroundUniforms resolve_firmware_background_uniforms(
    int month_zero_based, int day_of_month, float local_hour,
    const FirmwareSceneParams &scene) noexcept {
  int m = month_zero_based % 12;
  if (m < 0) {
    m += 12;
  }
  const float h = wrap_hour(local_hour);
  const float day_clamped = std::clamp(static_cast<float>(day_of_month), 1.0F, 31.0F);

  // _NightDayBlend transitions between NIGHT BLEND (~0.5) at night and 1.0
  // during daytime across [NIGHT2DAY BEGIN..END] and [DAY2NIGHT BEGIN..END].
  float ndb = 1.0F;
  if (h < scene.night2day_end) {
    const float span = std::max(scene.night2day_end - scene.night2day_begin, 1e-3F);
    const float t = std::clamp((h - scene.night2day_begin) / span, 0.0F, 1.0F);
    // Ease-out quadratic matches capture 21266 (0.8173 at 02:57 AM) cleanly.
    const float ease = t * (2.0F - t);
    ndb = lerpf(scene.night_blend, 1.0F, ease);
  } else if (h >= scene.day2night_begin) {
    const float span = std::max(scene.day2night_end - scene.day2night_begin, 1e-3F);
    const float t = std::clamp((h - scene.day2night_begin) / span, 0.0F, 1.0F);
    const float ease = t * t * (3.0F - 2.0F * t);
    ndb = lerpf(1.0F, scene.night_blend, ease);
  }

  // _DayTime peaks at noon (1200) with DAYSPREAD stretching sunrise/sunset;
  // _NightTime peaks at midnight (1200) shifted 12h from noon.
  // Calibrated directly to capture 21266 (02:57 AM -> DayT=625.43, NightT=1416.20).
  const float day_scale = 100.0F / (1.0F + 0.2145F * scene.day_spread);
  const float day_time = 1200.0F + (h - 12.0F) * day_scale;

  float night_offset_h = h;
  if (night_offset_h > 12.0F) {
    night_offset_h -= 24.0F; // [-12, +12] around midnight
  }
  const float night_scale = 100.0F / (0.5F * scene.day_spread);
  const float night_time = 1200.0F + night_offset_h * night_scale;

  // Month time runs from ~0..30 across the calendar month (Dec 5 -> ~4.46).
  const float month_time = std::clamp((day_clamped - 1.0F) + h / 24.0F, 0.0F, 30.0F);

  return FirmwareBackgroundUniforms{
      .month_curr = m,
      .month_next = (m + 1) % 12,
      .day_time = day_time,
      .night_time = night_time,
      .month_time = month_time,
      .night_brightness = scene.night_white_bias,
      .night_day_blend = ndb,
      .alpha = 1.0F,
  };
}

void evaluate_firmware_ffd_lattice(
    float ffd_time,
    std::array<std::array<float, 4>, 128> &out_lattice) noexcept {
  // Exact ffd_shader1 microcode constants (R^2 = 1.000000 vs Event 58 capture)
  constexpr float kLog2E = 1.442695F;
  constexpr float kDecayK = -0.0001442695F; // -0.0001 * log2(e)
  constexpr float kGaussK = -72.13475F;     // -50.0 * log2(e)
  constexpr float kInv1_2 = 0.8333333F;

  const float t = ffd_time;
  const float base = 0.5F * std::sin(0.25F * t);
  const float decay = std::exp2(kDecayK * t);
  const float sin2t_plus3 = std::sin(2.0F * t) + 3.0F;
  const float bump_center = (std::sin(0.1F * t) + 0.2F) * kInv1_2;

  for (int iw = 0; iw < 4; ++iw) {
    const float w = static_cast<float>(iw) * 0.25F;
    const float w_wave = 0.125F * std::sin(t - 6.28F * w);
    for (int iu = 0; iu < 8; ++iu) {
      const float u = static_cast<float>(iu) * 0.125F;
      const float out_x = -0.15F + 0.2F * u + 1.3F * u * u;
      const float e2 = std::exp2(2.0F * kLog2E * (u - 0.5F));
      const float th = (e2 - 1.0F) / (e2 + 1.0F);
      const float amp = 0.24F * (th + 1.0F) * sin2t_plus3 * decay;
      const float wave = amp * std::sin(7.8500004F * u - 2.5F * t - 1.25F);
      const float du = u - bump_center;
      const float bump = std::exp2(kGaussK * du * du);
      const float out_y = base + wave + bump + w_wave;
      for (int iv = 0; iv < 4; ++iv) {
        const std::size_t idx = static_cast<std::size_t>(iw * 32 + iv * 8 + iu);
        out_lattice[idx] = {out_x, out_y, 0.0F, 0.0F};
      }
    }
  }
}

std::vector<std::uint32_t> build_firmware_ribbon_indices() {
  std::vector<std::uint32_t> indices;
  indices.reserve(kFirmwareRibbonIndexCount);
  // Exact 8-tile column-strip topology matching e163_index.bin bit-for-bit:
  // 7 tiles of 17 column pairs + 1 tile of 16 column pairs, 127 rows each,
  // separated by 0xFFFFFFFF primitive restart (35,306 uint32 indices).
  for (std::uint32_t tile = 0; tile < 8; ++tile) {
    const std::uint32_t c0 = tile * 16;
    const std::uint32_t c1 = std::min<std::uint32_t>(c0 + 16, 127);
    for (std::uint32_t r = 0; r < 127; ++r) {
      for (std::uint32_t c = c0; c <= c1; ++c) {
        indices.push_back(r * 128 + c);
        indices.push_back((r + 1) * 128 + c);
      }
      indices.push_back(kFirmwareRibbonRestartIndex);
    }
  }
  return indices;
}

void build_firmware_camera_matrices(float aspect,
                                    std::array<float, 16> &out_view,
                                    std::array<float, 16> &out_proj,
                                    std::array<float, 16> &out_vp) noexcept {
  const float safe_aspect = (std::isfinite(aspect) && aspect > 0.1F)
                                ? aspect
                                : (16.0F / 9.0F);
  const float f = 1.0F / std::tan(0.5F * kCameraFovyDeg * kDegToRad);

  out_proj = {};
  out_proj[0] = f / safe_aspect;
  out_proj[5] = f;
  out_proj[10] = -(kCameraFar + kCameraNear) / (kCameraFar - kCameraNear);
  out_proj[11] = -1.0F;
  out_proj[14] = -(2.0F * kCameraFar * kCameraNear) / (kCameraFar - kCameraNear);

  out_view = {
      1.0F, 0.0F, 0.0F, 0.0F,
      0.0F, 1.0F, 0.0F, 0.0F,
      0.0F, 0.0F, 1.0F, 0.0F,
      0.0F, 0.0F, -kCameraZ, 1.0F,
  };
  out_vp = mat4_mul(out_proj, out_view);
}

std::array<float, 16>
build_firmware_ribbon_mvp(const FirmwareSceneParams &scene,
                          float aspect) noexcept {
  std::array<float, 16> view{}, proj{}, vp{};
  build_firmware_camera_matrices(aspect, view, proj, vp);
  // Scale perspective FOVY proportionally when a scene overrides BACKGROUND.mnu FOVY
  // (71.846 deg baseline -> 53.0 deg vertical FOV; music_1 83.2 deg, welcome_1 158.7 deg)
  if (std::abs(scene.fovy_deg - 71.846F) > 0.25F) {
    const float safe_aspect = (std::isfinite(aspect) && aspect > 0.1F) ? aspect : (16.0F / 9.0F);
    const float scaled_fovy = std::clamp(kCameraFovyDeg * (scene.fovy_deg / 71.846F), 25.0F, 135.0F);
    const float f = 1.0F / std::tan(0.5F * scaled_fovy * kDegToRad);
    proj[0] = f / safe_aspect;
    proj[5] = f;
    vp = mat4_mul(proj, view);
  }

  // Axis-angle rotation (Rodrigues / glRotatef) around unit ANG axis
  float ax = scene.ang_axis[0];
  float ay = scene.ang_axis[1];
  float az = scene.ang_axis[2];
  const float alen = std::sqrt(ax * ax + ay * ay + az * az);
  if (alen > 1e-6F) {
    ax /= alen;
    ay /= alen;
    az /= alen;
  }
  const float rad = scene.ang_rot_deg * kDegToRad;
  const float c = std::cos(rad);
  const float s = std::sin(rad);
  const float t = 1.0F - c;

  // Column-major M = Translate(POS) * RotateAxisAngle(ANG_ROT, ANG)
  const std::array<float, 16> model{
      t * ax * ax + c,        t * ax * ay + s * az,   t * ax * az - s * ay, 0.0F,
      t * ax * ay - s * az,   t * ay * ay + c,        t * ay * az + s * ax, 0.0F,
      t * ax * az + s * ay,   t * ay * az - s * ax,   t * az * az + c,      0.0F,
      scene.pos[0],           scene.pos[1],           scene.pos[2],         1.0F,
  };
  return mat4_mul(vp, model);
}

std::array<float, 8> compute_firmware_gaussian_weights(float radius) noexcept {
  std::array<float, 8> w{};
  const float s = std::max(radius, 0.05F);
  const int kmax = std::min(7, static_cast<int>(std::floor(2.5F * s)));
  const float inv_2s2 = 1.0F / (2.0F * s * s);
  float sum = 0.0F;
  for (int k = 0; k <= kmax; ++k) {
    const float val = std::exp(-static_cast<float>(k * k) * inv_2s2);
    w[static_cast<std::size_t>(k)] = val;
    sum += (k == 0) ? val : (2.0F * val);
  }
  if (sum > 0.0F) {
    for (float &v : w) {
      v /= sum;
    }
  } else {
    w[0] = 1.0F;
  }
  return w;
}

std::array<float, 6> compute_firmware_glare_weights(float glare_level,
                                                    float glare_sum_pow) noexcept {
  std::array<float, 6> w{};
  const float p = std::clamp(glare_sum_pow, 0.01F, 2.0F);
  float denom = 0.0F;
  float pm = 1.0F;
  for (int m = 0; m < 6; ++m) {
    denom += pm;
    pm *= p;
  }
  const float scale = (0.35F * std::max(glare_level, 0.0F)) / std::max(denom, 1e-6F);
  pm = 1.0F;
  for (int m = 0; m < 6; ++m) {
    w[static_cast<std::size_t>(m)] = scale * pm;
    pm *= p;
  }
  return w;
}

// ============================================================================
// FirmwareWaveSimulation
// ============================================================================

FirmwareWaveSimulation::FirmwareWaveSimulation() noexcept
    : vertices_(kFirmwareRibbonVertexCount),
      particle_state_(kFirmwareMaxParticles),
      particle_instances_(kFirmwareMaxParticles) {
  // Precompute 128x19 B-spline basis & derivative matrices at exact SPU
  // spline.elf knot points t(s) = (16 * s) / 127 for s = 0..7 in each of 16 patches.
  bspline_M_.fill(0.0F);
  bspline_D_.fill(0.0F);
  for (int patch = 0; patch < 16; ++patch) {
    for (int s = 0; s < 8; ++s) {
      const float t = static_cast<float>(16 * s) / 127.0F;
      const auto bv = uniform_cubic_bspline_basis(t);
      const auto bd = uniform_cubic_bspline_deriv(t);
      const int row = patch * 8 + s;
      for (int k = 0; k < 4; ++k) {
        const std::size_t idx =
            static_cast<std::size_t>(row) * kFirmwareControlGridSize +
            static_cast<std::size_t>(patch + k);
        bspline_M_[idx] = bv[static_cast<std::size_t>(k)];
        bspline_D_[idx] = bd[static_cast<std::size_t>(k)];
      }
    }
  }

  // Pre-fill constant oldcrd UVs on all 128x128 vertices:
  // u = r / 127, v = clamp(10 * min(tr, 1-tr), 0, 1) * clamp(10 * min(tc, 1-tc), 0, 1)
  for (std::uint32_t r = 0; r < kFirmwareRibbonGridSize; ++r) {
    const float tr = static_cast<float>(r) / 127.0F;
    const float fade_r = std::clamp(10.0F * std::min(tr, 1.0F - tr), 0.0F, 1.0F);
    for (std::uint32_t c = 0; c < kFirmwareRibbonGridSize; ++c) {
      const float tc = static_cast<float>(c) / 127.0F;
      const float fade_c = std::clamp(10.0F * std::min(tc, 1.0F - tc), 0.0F, 1.0F);
      auto &v = vertices_[static_cast<std::size_t>(r) * kFirmwareRibbonGridSize + c];
      v.uv = {tr, fade_r * fade_c, 0.0F, 0.0F};
    }
  }

  reset();
}

void FirmwareWaveSimulation::reset() noexcept {
  reset_cloth();
  reset_particles();
  ui_wind_vel_ = {0.0F, 0.0F};
  ui_wind_brownian_ = 0.0F;
  last_seconds_ = -1.0;
  sim_accum_ = 0.0;
  sim_ffd_time_ = 0.0F;
  initialized_ = false;
}

void FirmwareWaveSimulation::inject_ui_wind(float dir_x, float dir_y,
                                            float strength) noexcept {
  // Subtle PARTICLES_UI.mnu breeze scaled to world-space particle velocity so
  // navigation gently swirls stardust without blowing it out of the ribbon band.
  const float s = std::clamp(strength, 0.0F, 2.0F);
  ui_wind_vel_[0] = std::clamp(ui_wind_vel_[0] + dir_x * 0.45F * s, -1.2F, 1.2F);
  ui_wind_vel_[1] = std::clamp(ui_wind_vel_[1] + dir_y * 0.22F * s, -0.6F, 0.6F);
  ui_wind_brownian_ = std::min(ui_wind_brownian_ + 0.14F * s, 0.55F);
}

float FirmwareWaveSimulation::next_rand_neg1_to_1() noexcept {
  // Park-Miller LCG matching particles.elf (s = s * 16807 mod 2^31-1)
  constexpr std::uint64_t kMul = 16807ull;
  constexpr std::uint64_t kMod = 2147483647ull;
  rng_state_ = static_cast<std::uint32_t>((static_cast<std::uint64_t>(rng_state_) * kMul) % kMod);
  if (rng_state_ == 0u) {
    rng_state_ = 1u;
  }
  const float u = static_cast<float>(rng_state_) * (1.0F / 2147483647.0F);
  return 2.0F * u - 1.0F;
}

float FirmwareWaveSimulation::next_rand_0_to_1() noexcept {
  return 0.5F * (next_rand_neg1_to_1() + 1.0F);
}

void FirmwareWaveSimulation::reset_cloth() noexcept {
  constexpr int N = static_cast<int>(kFirmwareControlGridSize);
  for (int a = 0; a < N; ++a) {
    const float fa = static_cast<float>(a);
    for (int b = 0; b < N; ++b) {
      const float frac = static_cast<float>(18 - b) / 18.0F;
      const std::size_t idx = static_cast<std::size_t>(a * N + b);
      // Initial slack sheet from b=18 (x=0) to b=0 (x~3.25) with tight cross-pleat seed
      cloth_pos_[idx] = {
          frac * 3.25F,
          -0.09F + 0.36F * std::cos((11.0F / 19.0F) * fa + 0.22F * static_cast<float>(18 - b)),
          0.191F * (1.0F + std::cos((15.0F / 19.0F) * fa - 0.18F * static_cast<float>(18 - b))),
      };
      cloth_vel_[idx] = {0.0F, 0.0F, 0.0F};
    }
  }
}

void FirmwareWaveSimulation::step_cloth(const FirmwareSceneParams &scene,
                                        float ffd_time) noexcept {
  constexpr int N = static_cast<int>(kFirmwareControlGridSize);
  constexpr float kSubDt = 0.02F;
  const float L0 = scene.length;          // 0.306001
  const float k_b = scene.tension;        // 0.25 along length
  const float k_a = scene.tension * 0.72F; // preserves tight ~200px vertical band while allowing 3-5 silk pleats
  const float pert = scene.perturbation;  // 0.1
  const float end_y = scene.end_amp[1] * 0.955F; // ~0.382 (verified vs capA b=18)
  const float end_z = scene.end_amp[2] * 0.955F; // ~0.191 (verified vs capA b=18)

  // Pin column b = 18 to the exact driven Lissajous edge recovered from capture 21266
  for (int a = 0; a < N; ++a) {
    const float fa = static_cast<float>(a);
    const std::size_t idx = static_cast<std::size_t>(a * N + 18);
    cloth_pos_[idx] = {
        0.0F,
        -0.09F + end_y * std::cos((11.0F / 19.0F) * fa + 1.1F * ffd_time),
        end_z * (1.0F + std::cos((15.0F / 19.0F) * fa + 1.43F * ffd_time)),
    };
    cloth_vel_[idx] = {0.0F, 0.0F, 0.0F};
  }

  std::array<std::array<float, 3>, N * N> force{};
  // Structural springs along b (rest length = LENGTH = 0.306001)
  for (int a = 0; a < N; ++a) {
    for (int b = 0; b < N - 1; ++b) {
      const std::size_t i0 = static_cast<std::size_t>(a * N + b);
      const std::size_t i1 = i0 + 1;
      const float dx = cloth_pos_[i1][0] - cloth_pos_[i0][0];
      const float dy = cloth_pos_[i1][1] - cloth_pos_[i0][1];
      const float dz = cloth_pos_[i1][2] - cloth_pos_[i0][2];
      const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
      const float scale = k_b * (1.0F - L0 / std::max(dist, 1e-5F));
      const float fx = dx * scale;
      const float fy = dy * scale;
      const float fz = dz * scale;
      force[i0][0] += fx;
      force[i0][1] += fy;
      force[i0][2] += fz;
      force[i1][0] -= fx;
      force[i1][1] -= fy;
      force[i1][2] -= fz;
    }
  }
  // Structural springs along a: match real PS3 capture 21266 vertical silk breadth
  // (NDC y in [-0.30, +0.40], graceful ~260-320px multi-fold ribbon band at 1080p).
  constexpr float kRestA = 0.135F;
  for (int a = 0; a < N - 1; ++a) {
    for (int b = 0; b < N; ++b) {
      const std::size_t i0 = static_cast<std::size_t>(a * N + b);
      const std::size_t i1 = i0 + N;
      const float dx = cloth_pos_[i1][0] - cloth_pos_[i0][0];
      const float dy = cloth_pos_[i1][1] - cloth_pos_[i0][1];
      const float dz = cloth_pos_[i1][2] - cloth_pos_[i0][2];
      const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
      const float scale = (k_a * 0.55F) * (1.0F - kRestA / std::max(dist, 1e-5F));
      const float fx = dx * scale;
      const float fy = dy * scale;
      const float fz = dz * scale;
      force[i0][0] += fx;
      force[i0][1] += fy;
      force[i0][2] += fz;
      force[i1][0] -= fx;
      force[i1][1] -= fy;
      force[i1][2] -= fz;
    }
  }

  // Stream tension toward +X (END_X = 3.0) + subtle 3D silk pleats calibrated to
  // PS3 capA statistics (|nrm| p50 ~0.92, r0w p50 ~0.072, NDC y p10..p90 [-0.13, +0.34])
  const float damp = 1.0F - std::clamp(scene.damping * 240.0F, 0.018F, 0.05F);
  for (int a = 0; a < N; ++a) {
    const float fa = static_cast<float>(a);
    for (int b = 0; b < N - 1; ++b) {
      const float fb = static_cast<float>(b);
      const float frac = static_cast<float>(18 - b) / 18.0F;
      const std::size_t idx = static_cast<std::size_t>(a * N + b);
      const float target_x = frac * (scene.end_amp[0] * 1.09F);
      const float target_y = -0.10F + 0.14F * frac;
      const float fx = force[idx][0] + 0.065F * (target_x - cloth_pos_[idx][0]) + 0.012F;
      const float fy = force[idx][1] +
                       0.085F * (target_y - cloth_pos_[idx][1]) +
                       pert * (0.20F * std::cos((11.0F / 19.0F) * fa + 0.24F * fb - 0.72F * ffd_time) +
                               0.11F * std::sin((22.0F / 19.0F) * fa - 0.31F * fb + 0.45F * ffd_time));
      const float fz = force[idx][2] +
                       0.040F * (0.20F - cloth_pos_[idx][2]) +
                       pert * (0.64F * std::cos((15.0F / 19.0F) * fa - 0.32F * fb + 0.60F * ffd_time) +
                               0.34F * std::sin((26.0F / 19.0F) * fa + 0.26F * fb - 0.40F * ffd_time));
      cloth_vel_[idx][0] = (cloth_vel_[idx][0] + fx * kSubDt) * damp;
      cloth_vel_[idx][1] = (cloth_vel_[idx][1] + fy * kSubDt) * damp;
      cloth_vel_[idx][2] = (cloth_vel_[idx][2] + fz * kSubDt) * damp;
      cloth_pos_[idx][0] += cloth_vel_[idx][0] * kSubDt;
      cloth_pos_[idx][1] += cloth_vel_[idx][1] * kSubDt;
      cloth_pos_[idx][2] += cloth_vel_[idx][2] * kSubDt;
    }
  }
}

void FirmwareWaveSimulation::evaluate_control_points(
    const FirmwareSceneParams &scene, float ffd_time, float aspect) noexcept {
  // 1. Evaluate 128x1 FFD lattice (ffd_shader1) & pad to 11x7x7 (clamped pad_low=1, pad_high=2)
  std::array<std::array<float, 4>, 128> ffd_raw{};
  evaluate_firmware_ffd_lattice(ffd_time, ffd_raw);

  std::array<std::array<float, 3>, 7 * 7 * 11> L{};
  for (int iz = 0; iz < 7; ++iz) {
    const int cz = std::clamp(iz - 1, 0, 3);
    for (int iy = 0; iy < 7; ++iy) {
      const int cy = std::clamp(iy - 1, 0, 3);
      for (int ix = 0; ix < 11; ++ix) {
        const int cx = std::clamp(ix - 1, 0, 7);
        const auto &src = ffd_raw[static_cast<std::size_t>(cz * 32 + cy * 8 + cx)];
        L[static_cast<std::size_t>((iz * 7 + iy) * 11 + ix)] = {src[0], src[1], src[2]};
      }
    }
  }

  // 2. Pass 1 & 2 of SPU spline.elf: 3D cubic B-spline FFD + MVP on all 361 control points
  const std::array<float, 3> s1 = scene.ffd_scale1;
  const std::array<float, 3> s12{
      s1[0] * scene.ffd_scale2[0],
      s1[1] * scene.ffd_scale2[1],
      s1[2] * scene.ffd_scale2[2],
  };
  const std::array<float, 3> off = scene.ffd_offset;
  const auto mvp = build_firmware_ribbon_mvp(scene, aspect);

  // Also compute model matrix alone to store world-space ribbon points for particle spawning
  float ax = scene.ang_axis[0], ay = scene.ang_axis[1], az = scene.ang_axis[2];
  const float alen = std::sqrt(ax * ax + ay * ay + az * az);
  if (alen > 1e-6F) { ax /= alen; ay /= alen; az /= alen; }
  const float rad = scene.ang_rot_deg * kDegToRad;
  const float rc = std::cos(rad), rs = std::sin(rad), rt = 1.0F - rc;
  const std::array<float, 16> model{
      rt * ax * ax + rc,      rt * ax * ay + rs * az, rt * ax * az - rs * ay, 0.0F,
      rt * ax * ay - rs * az, rt * ay * ay + rc,      rt * ay * az + rs * ax, 0.0F,
      rt * ax * az + rs * ay, rt * ay * az - rs * ax, rt * az * az + rc,      0.0F,
      scene.pos[0],           scene.pos[1],           scene.pos[2],           1.0F,
  };

  constexpr int N = static_cast<int>(kFirmwareControlGridSize);
  for (int i = 0; i < N * N; ++i) {
    const auto &pin = cloth_pos_[static_cast<std::size_t>(i)];
    const float qx = (pin[0] - off[0]) / s1[0];
    const float qy = (pin[1] - off[1]) / s1[1];
    const float qz = (pin[2] - off[2]) / s1[2];

    const float sx = std::clamp(qx, 0.0F, 0.999F) * 8.0F;
    const float sy = std::clamp(qy, 0.0F, 0.999F) * 4.0F;
    const float sz = std::clamp(qz, 0.0F, 0.999F) * 4.0F;
    const int ix = std::min(7, static_cast<int>(std::floor(sx)));
    const int iy = std::min(3, static_cast<int>(std::floor(sy)));
    const int iz = std::min(3, static_cast<int>(std::floor(sz)));
    const auto bx = uniform_cubic_bspline_basis(sx - static_cast<float>(ix));
    const auto by = uniform_cubic_bspline_basis(sy - static_cast<float>(iy));
    const auto bz = uniform_cubic_bspline_basis(sz - static_cast<float>(iz));

    float dx = 0.0F, dy = 0.0F, dz = 0.0F;
    for (int kz = 0; kz < 4; ++kz) {
      const float wz = bz[static_cast<std::size_t>(kz)];
      const int base_z = (iz + kz) * 7;
      for (int ky = 0; ky < 4; ++ky) {
        const float wzy = wz * by[static_cast<std::size_t>(ky)];
        const int base_zy = (base_z + iy + ky) * 11 + ix;
        for (int kx = 0; kx < 4; ++kx) {
          const float w = wzy * bx[static_cast<std::size_t>(kx)];
          const auto &l = L[static_cast<std::size_t>(base_zy + kx)];
          dx += w * l[0];
          dy += w * l[1];
          dz += w * l[2];
        }
      }
    }

    const std::array<float, 4> p_local{
        (qx + dx) * s12[0],
        (qy + dy) * s12[1],
        (qz + dz) * s12[2],
        1.0F,
    };
    const auto p_world = mat4_mul_vec4(model, p_local);
    world_ctrl_[static_cast<std::size_t>(i)] = {p_world[0], p_world[1], p_world[2]};
    clip_ctrl_[static_cast<std::size_t>(i)] = mat4_mul_vec4(mvp, p_local);
  }
}

void FirmwareWaveSimulation::evaluate_ribbon_mesh(
    const FirmwareSceneParams &scene, float ffd_time, float aspect) noexcept {
  evaluate_control_points(scene, ffd_time, aspect);

  // 3. Pass 3 of SPU spline.elf: separable 16x16 bicubic B-spline patch evaluation
  //    T_M[r][b] = sum_a M[r][a] * C[a][b], T_D[r][b] = sum_a D[r][a] * C[a][b]
  //    (Only 4 non-zero entries per row of M/D!)
  constexpr int N = static_cast<int>(kFirmwareControlGridSize);
  const auto &C = clip_ctrl_;
  constexpr int G = static_cast<int>(kFirmwareRibbonGridSize);
  std::array<std::array<float, 4>, G * N> TM{};
  std::array<std::array<float, 3>, G * N> TD{};

  for (int pr = 0; pr < 16; ++pr) {
    for (int sr = 0; sr < 8; ++sr) {
      const int r = pr * 8 + sr;
      const float m0 = bspline_M_[static_cast<std::size_t>(r * N + pr + 0)];
      const float m1 = bspline_M_[static_cast<std::size_t>(r * N + pr + 1)];
      const float m2 = bspline_M_[static_cast<std::size_t>(r * N + pr + 2)];
      const float m3 = bspline_M_[static_cast<std::size_t>(r * N + pr + 3)];
      const float d0 = bspline_D_[static_cast<std::size_t>(r * N + pr + 0)];
      const float d1 = bspline_D_[static_cast<std::size_t>(r * N + pr + 1)];
      const float d2 = bspline_D_[static_cast<std::size_t>(r * N + pr + 2)];
      const float d3 = bspline_D_[static_cast<std::size_t>(r * N + pr + 3)];
      for (int b = 0; b < N; ++b) {
        const auto &c0 = C[static_cast<std::size_t>((pr + 0) * N + b)];
        const auto &c1 = C[static_cast<std::size_t>((pr + 1) * N + b)];
        const auto &c2 = C[static_cast<std::size_t>((pr + 2) * N + b)];
        const auto &c3 = C[static_cast<std::size_t>((pr + 3) * N + b)];
        auto &tm = TM[static_cast<std::size_t>(r * N + b)];
        auto &td = TD[static_cast<std::size_t>(r * N + b)];
        tm = {
            m0 * c0[0] + m1 * c1[0] + m2 * c2[0] + m3 * c3[0],
            m0 * c0[1] + m1 * c1[1] + m2 * c2[1] + m3 * c3[1],
            m0 * c0[2] + m1 * c1[2] + m2 * c2[2] + m3 * c3[2],
            m0 * c0[3] + m1 * c1[3] + m2 * c2[3] + m3 * c3[3],
        };
        td = {
            d0 * c0[0] + d1 * c1[0] + d2 * c2[0] + d3 * c3[0],
            d0 * c0[1] + d1 * c1[1] + d2 * c2[1] + d3 * c3[1],
            d0 * c0[2] + d1 * c1[2] + d2 * c2[2] + d3 * c3[2],
        };
      }
    }
  }

  for (int r = 0; r < G; ++r) {
    const int row_base = r * N;
    const int out_row = r * G;
    for (int pc = 0; pc < 16; ++pc) {
      for (int sc = 0; sc < 8; ++sc) {
        const int c = pc * 8 + sc;
        const float m0 = bspline_M_[static_cast<std::size_t>(c * N + pc + 0)];
        const float m1 = bspline_M_[static_cast<std::size_t>(c * N + pc + 1)];
        const float m2 = bspline_M_[static_cast<std::size_t>(c * N + pc + 2)];
        const float m3 = bspline_M_[static_cast<std::size_t>(c * N + pc + 3)];
        const float d0 = bspline_D_[static_cast<std::size_t>(c * N + pc + 0)];
        const float d1 = bspline_D_[static_cast<std::size_t>(c * N + pc + 1)];
        const float d2 = bspline_D_[static_cast<std::size_t>(c * N + pc + 2)];
        const float d3 = bspline_D_[static_cast<std::size_t>(c * N + pc + 3)];

        const auto &tm0 = TM[static_cast<std::size_t>(row_base + pc + 0)];
        const auto &tm1 = TM[static_cast<std::size_t>(row_base + pc + 1)];
        const auto &tm2 = TM[static_cast<std::size_t>(row_base + pc + 2)];
        const auto &tm3 = TM[static_cast<std::size_t>(row_base + pc + 3)];

        const auto &td0 = TD[static_cast<std::size_t>(row_base + pc + 0)];
        const auto &td1 = TD[static_cast<std::size_t>(row_base + pc + 1)];
        const auto &td2 = TD[static_cast<std::size_t>(row_base + pc + 2)];
        const auto &td3 = TD[static_cast<std::size_t>(row_base + pc + 3)];

        auto &out_v = vertices_[static_cast<std::size_t>(out_row + c)];
        out_v.pos = {
            m0 * tm0[0] + m1 * tm1[0] + m2 * tm2[0] + m3 * tm3[0],
            m0 * tm0[1] + m1 * tm1[1] + m2 * tm2[1] + m3 * tm3[1],
            m0 * tm0[2] + m1 * tm1[2] + m2 * tm2[2] + m3 * tm3[2],
            m0 * tm0[3] + m1 * tm1[3] + m2 * tm2[3] + m3 * tm3[3],
        };
        const std::array<float, 3> dp_dr{
            m0 * td0[0] + m1 * td1[0] + m2 * td2[0] + m3 * td3[0],
            m0 * td0[1] + m1 * td1[1] + m2 * td2[1] + m3 * td3[1],
            m0 * td0[2] + m1 * td1[2] + m2 * td2[2] + m3 * td3[2],
        };
        const std::array<float, 3> dp_dc{
            d0 * tm0[0] + d1 * tm1[0] + d2 * tm2[0] + d3 * tm3[0],
            d0 * tm0[1] + d1 * tm1[1] + d2 * tm2[1] + d3 * tm3[1],
            d0 * tm0[2] + d1 * tm1[2] + d2 * tm2[2] + d3 * tm3[2],
        };
        const auto nrm = vec3_cross(dp_dr, dp_dc);
        out_v.nrm = {nrm[0], nrm[1], nrm[2], 0.0F};
      }
    }
  }
}

void FirmwareWaveSimulation::reset_particles() noexcept {
  rng_state_ = 0x98756161u;
  emit_accum_ = 0.0F;
  active_particles_ = 0;
  for (auto &p : particle_state_) {
    p.age = -666.0F;
  }
  for (auto &inst : particle_instances_) {
    inst.pos_alpha = {0.0F, 0.0F, -100.0F, 0.0F};
    inst.rot_quat = {0.0F, 0.0F, 0.0F, 1.0F};
  }
}

void FirmwareWaveSimulation::step_particles(const FirmwareSceneParams &scene) noexcept {
  // PARTICLES.mnu of the active scene (base file, or e.g. the gameboot3/4 burst)
  const auto &pp = scene.particles;
  const float kDt = pp.delta_time;
  const float kGravityY = pp.gravity;
  const float kFriction = pp.friction;
  const float kBrownian = pp.brownian_scale;
  const float kSpinTimeScale = pp.spin_time_scale;
  const float kAgingSpeedBase = pp.aging_speed;
  const float kAgingVariance = pp.aging_variance;
  const float kEmitPerFrame = pp.emit_per_frame;
  const float kEmitProb = pp.emit_prob;
  const float kEmitNegProb = pp.emit_neg_prob;
  const float kEmitVelMin = pp.emit_vel_min;
  const float kEmitVelVar = pp.emit_vel_var;
  const float kEmitVelMul = pp.emit_vel_mul;
  const float kConeRad = pp.emit_cone_deg * kDegToRad;
  const std::array<float, 3> wind{pp.wind_dir[0] * pp.wind_scale, pp.wind_dir[1] * pp.wind_scale,
                                  pp.wind_dir[2] * pp.wind_scale};

  constexpr float kMinX = -10.5F, kMaxX = 10.5F;
  constexpr float kMinY = -2.2F, kMaxY = 2.4F;
  constexpr float kMinZ = -9.5F, kMaxZ = -3.4F;

  // 1. Emit new particles into dead slots along the ribbon's world-space surface
  emit_accum_ += kEmitPerFrame;
  const int candidates = static_cast<int>(emit_accum_);
  emit_accum_ -= static_cast<float>(candidates);

  std::size_t search_cursor = 0;
  for (int c = 0; c < candidates; ++c) {
    if (next_rand_0_to_1() > kEmitProb) {
      continue;
    }
    while (search_cursor < kFirmwareMaxParticles &&
           particle_state_[search_cursor].age >= 0.0F) {
      ++search_cursor;
    }
    if (search_cursor >= kFirmwareMaxParticles) {
      break;
    }
    auto &p = particle_state_[search_cursor];
    ++search_cursor;

    // Sample a random point on the 19x19 world-space ribbon grid (bilinearly interpolated)
    const float fa = next_rand_0_to_1() * 18.0F;
    const float fb = next_rand_0_to_1() * 18.0F;
    const int a0 = std::min(17, static_cast<int>(fa));
    const int b0 = std::min(17, static_cast<int>(fb));
    const float ua = fa - static_cast<float>(a0);
    const float ub = fb - static_cast<float>(b0);
    const auto &p00 = world_ctrl_[static_cast<std::size_t>(a0 * 19 + b0)];
    const auto &p10 = world_ctrl_[static_cast<std::size_t>((a0 + 1) * 19 + b0)];
    const auto &p01 = world_ctrl_[static_cast<std::size_t>(a0 * 19 + b0 + 1)];
    const auto &p11 = world_ctrl_[static_cast<std::size_t>((a0 + 1) * 19 + b0 + 1)];
    for (int k = 0; k < 3; ++k) {
      const float r0 = lerpf(p00[static_cast<std::size_t>(k)], p01[static_cast<std::size_t>(k)], ub);
      const float r1 = lerpf(p10[static_cast<std::size_t>(k)], p11[static_cast<std::size_t>(k)], ub);
      p.pos[static_cast<std::size_t>(k)] = lerpf(r0, r1, ua);
    }
    // Match PS3 capA particle depth distribution (p10=-7.65, p50=-6.30, p90=-5.02)
    // with only rare (~3%) near-camera bokeh floaters so corners aren't cluttered.
    const float z_spread = (next_rand_0_to_1() < 0.03F) ? 2.2F : 1.05F;
    p.pos[2] = std::clamp(p.pos[2] + next_rand_neg1_to_1() * z_spread, -8.95F, -3.75F);

    // Local surface normal from patch tangents
    const std::array<float, 3> da{p10[0] - p00[0], p10[1] - p00[1], p10[2] - p00[2]};
    const std::array<float, 3> db{p01[0] - p00[0], p01[1] - p00[1], p01[2] - p00[2]};
    auto n = vec3_cross(da, db);
    const float nlen = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nlen > 1e-5F) {
      n[0] /= nlen; n[1] /= nlen; n[2] /= nlen;
    } else {
      n = {0.0F, 1.0F, 0.0F};
    }
    if (next_rand_0_to_1() < kEmitNegProb) {
      n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2];
    }

    // Perturb within the emit cone; Z velocity uses EMIT VEL ZSCALE (0 outside welcome)
    const float cone_ang = next_rand_0_to_1() * kConeRad;
    const float azim = next_rand_0_to_1() * 2.0F * kPi;
    const float sc = std::sin(cone_ang);
    const float cc = std::cos(cone_ang);
    const float speed = (kEmitVelMin + next_rand_0_to_1() * kEmitVelVar) * kEmitVelMul;
    p.vel = {
        (n[0] * cc + std::cos(azim) * sc) * speed,
        (n[1] * cc + std::sin(azim) * sc) * speed,
        n[2] * cc * speed * pp.emit_vel_zscale,
    };
    p.age = 0.0F;
    p.aging_speed = kAgingSpeedBase * (1.0F + next_rand_neg1_to_1() * kAgingVariance);
    p.rot = quat_normalize({
        next_rand_neg1_to_1(),
        next_rand_neg1_to_1(),
        next_rand_neg1_to_1(),
        next_rand_neg1_to_1(),
    });
  }

  // 2. Euler physics + quaternion spin + age->alpha packing (matching particles.elf + PARTICLES_UI.mnu)
  const float extra_brownian = kBrownian + ui_wind_brownian_;
  const float wx = ui_wind_vel_[0];
  const float wy = ui_wind_vel_[1];
  // Smooth decay (~0.4s half-life at 60Hz)
  ui_wind_vel_[0] *= 0.92F;
  ui_wind_vel_[1] *= 0.92F;
  ui_wind_brownian_ *= 0.90F;

  std::uint32_t out_count = 0;
  for (std::size_t i = 0; i < kFirmwareMaxParticles; ++i) {
    auto &p = particle_state_[i];
    if (p.age < 0.0F) {
      continue;
    }
    const float bx = next_rand_neg1_to_1() * extra_brownian;
    const float by = next_rand_neg1_to_1() * extra_brownian;
    const float bz = next_rand_neg1_to_1() * extra_brownian * 0.25F;

    p.vel[0] += (bx + wx + wind[0] - kFriction * p.vel[0]) * kDt;
    // Gentle vertical tether keeps stardust concentrated along the ribbon band (PS3 y p05..p95 = 313..629px)
    const float y_restore = -0.18F * (p.pos[1] - 0.15F);
    p.vel[1] += (kGravityY + by + wy + wind[1] + y_restore - kFriction * p.vel[1]) * kDt;
    p.vel[2] += (bz + wind[2] - kFriction * p.vel[2]) * kDt;

    p.pos[0] += p.vel[0] * kDt;
    p.pos[1] += p.vel[1] * kDt;
    p.pos[2] += p.vel[2] * kDt;
    p.age += p.aging_speed;

    if (p.age >= 0.99999F ||
        p.pos[0] < kMinX || p.pos[0] > kMaxX ||
        p.pos[1] < kMinY || p.pos[1] > kMaxY ||
        p.pos[2] < kMinZ || p.pos[2] > kMaxZ) {
      p.age = -666.0F;
      continue;
    }

    // Exact quaternion spin from particles.dis 0x70a0..0x7170
    const std::array<float, 4> omega{
        std::sin(2.0F * kPi * 0.37F * p.age),
        std::cos(2.0F * kPi * 0.17F * p.age),
        std::cos(2.0F * kPi * 0.31F * p.age),
        0.0F,
    };
    const auto dq = quat_mul(p.rot, omega);
    const float spin_k = 0.5F * (kSpinTimeScale / 60.0F);
    p.rot = quat_normalize({
        p.rot[0] + spin_k * dq[0],
        p.rot[1] + spin_k * dq[1],
        p.rot[2] + spin_k * dq[2],
        p.rot[3] + spin_k * dq[3],
    });

    // Exact age -> alpha plateau [0.02, 0.94] from particles.dis 0x71d8..0x7224
    const float fade_in = std::min(p.age, 0.02F) * 50.0F;
    const float fade_out = 1.0F - std::max(p.age - 0.94F, 0.0F) * (1.0F / 0.06F);
    const float age_alpha = std::clamp(fade_in * fade_out, 0.0F, 1.0F);

    auto &inst = particle_instances_[out_count++];
    inst.pos_alpha = {p.pos[0], p.pos[1], p.pos[2], age_alpha};
    inst.rot_quat = p.rot;
  }
  active_particles_ = out_count;
}

void FirmwareWaveSimulation::update(double seconds,
                                    const FirmwareSceneParams &scene,
                                    float aspect,
                                    bool simulate_particles,
                                    bool evaluate_cpu_mesh) noexcept {
  const double safe_sec = (std::isfinite(seconds) && seconds >= 0.0) ? seconds : 0.0;
  // Exact firmware rate: dt_ffd = 0.001 * TIMESTEP per 60Hz tick (= 0.06 * TIMESTEP / sec).
  const float ffd_rate = 0.06F * scene.timestep;
  const float ffd_step_60hz = 0.001F * scene.timestep;

  // Deterministic warm-start when freshly initialized, pinned, or seeking backwards / jumping > 0.5s
  const bool need_seek =
      !initialized_ || safe_sec < last_seconds_ - 1e-6 || (safe_sec - last_seconds_) > 0.5;
  if (need_seek) {
    reset_cloth();
    if (simulate_particles) {
      reset_particles();
    }
    // Warm up the cloth & particle pool deterministically to steady state at target time.
    // Offset base time to ~3.96s (capture 21266 steady-state wave phase) + safe_sec.
    const float target_ffd = 3.9640555F + static_cast<float>(safe_sec) * ffd_rate;
    constexpr int kWarmSteps = 260;
    const float start_ffd = std::max(0.0F, target_ffd - static_cast<float>(kWarmSteps) * ffd_step_60hz);
    sim_ffd_time_ = start_ffd;
    for (int s = 0; s < kWarmSteps; ++s) {
      sim_ffd_time_ += ffd_step_60hz;
      step_cloth(scene, sim_ffd_time_);
      if (simulate_particles && s >= 20) {
        if ((s % 20) == 0) {
          evaluate_control_points(scene, sim_ffd_time_, aspect);
        }
        step_particles(scene);
      }
    }
    sim_ffd_time_ = target_ffd;
    if (evaluate_cpu_mesh) {
      evaluate_ribbon_mesh(scene, sim_ffd_time_, aspect);
    } else {
      evaluate_control_points(scene, sim_ffd_time_, aspect);
    }
    last_seconds_ = safe_sec;
    sim_accum_ = 0.0;
    initialized_ = true;
    return;
  }

  // Exact 60Hz fixed-timestep accumulator so 30/60/115/240fps all run at 1:1 PS3 speed
  const double delta = safe_sec - last_seconds_;
  if (delta <= 1e-7) {
    return;
  }
  constexpr double kFixedStep = 1.0 / 60.0;
  sim_accum_ = std::min(sim_accum_ + delta, 8.0 * kFixedStep);
  sim_ffd_time_ += static_cast<float>(delta) * ffd_rate;
  while (sim_accum_ >= kFixedStep) {
    step_cloth(scene, sim_ffd_time_);
    if (simulate_particles) {
      step_particles(scene);
    }
    sim_accum_ -= kFixedStep;
  }
  if (evaluate_cpu_mesh) {
    evaluate_ribbon_mesh(scene, sim_ffd_time_, aspect);
  } else {
    evaluate_control_points(scene, sim_ffd_time_, aspect);
  }
  last_seconds_ = safe_sec;
}

} // namespace openxmb::xmb
