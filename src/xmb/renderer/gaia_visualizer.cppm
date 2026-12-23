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

#include <SDL2/SDL_image.h>
#include <SDL2/SDL_surface.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

export module openxmb.xmb.gaia_visualizer;

import auroreengine;

export namespace openxmb::xmb {

// A fixed, real Earth for the Time Zone list: no spin, the camera over
// `focus`, and sunlight from `sun` (the subsolar point), so the place shows
// in daylight or at night as it is now. Directions are in the ground
// cubemap's frame (see openxmb::xmb::earth_direction).
struct GaiaGeoView {
  std::array<float, 3> focus{0.0F, 0.0F, 1.0F};
  std::array<float, 3> sun{0.0F, 0.0F, 1.0F};
  // Camera distance from the Earth's centre, in Earth radii.
  float distance{3.3F};
  // Where the focused place sits across the screen, -1 left edge .. 1 right.
  float screen_x{0.0F};
};

struct GaiaRenderInput {
  double time_seconds{0.0};
  float bass{0.0F};
  float mid{0.0F};
  float treble{0.0F};
  int preset_index{0}; // 0..5 orbital views
  float orbit_yaw_offset{0.0F};
  float orbit_pitch_offset{0.0F};
  float fade_alpha{1.0F};
  // Scales the scene's light: 0 draws black at fade_alpha, so the view can
  // fade through black (the wave out, then the Earth in).
  float exposure_scale{1.0F};
  std::optional<GaiaGeoView> geo;
};

class GaiaVisualizer {
public:
  GaiaVisualizer(auroreengine::rhi::Device &device, std::filesystem::path asset_dir)
      : device_(&device), asset_dir_(std::move(asset_dir)) {}
  ~GaiaVisualizer() = default;

  void preload(std::span<const auroreengine::rhi::PassRef> passes);

  // Uploads cubemap textures once, outside a render pass.
  void ensure_uploaded(auroreengine::rhi::CommandList &cmd);

  // Renders full-screen Earth-from-space scene inside backgroundRenderPass.
  void render(auroreengine::rhi::CommandList &cmd, const GaiaRenderInput &input);

  // Releases cubemap VRAM (~48 MiB) safely via deferred GPU retirement when
  // Gaia/Globe is no longer displayed; next preload() reloads on demand.
  void unload(auroreengine::window *win);

  // Caps each cubemap face's longer edge on load (0: full resolution).
  void set_max_face_dimension(std::uint32_t dim) noexcept { max_face_dimension_ = dim; }

  [[nodiscard]] bool ready() const noexcept { return static_cast<bool>(pipeline_) && textures_ready_; }
  static constexpr int preset_count = 6;

private:
  void render_geo(auroreengine::rhi::CommandList &cmd, const GaiaRenderInput &input,
                  const GaiaGeoView &geo, float t, float aspect);
  struct CubemapTexture {
    auroreengine::rhi::Texture texture;
    auroreengine::rhi::Buffer staging;
    bool uploaded{false};
  };

  struct PushConstants {
    std::array<float, 4> cam_pos_fov{};
    std::array<float, 4> cam_fwd_aspect{};
    std::array<float, 4> cam_right_time{};
    std::array<float, 4> sun_dir_cloud_rot{};
    std::array<float, 4> audio_spin{};
    std::array<float, 4> atm_params{};
  };
  static_assert(sizeof(PushConstants) == 96);

  bool load_cubemap_from_disk(const std::string &prefix, CubemapTexture &out, bool single_channel = false);
  void bind_and_draw(auroreengine::rhi::CommandList &cmd, const PushConstants &pc);

  auroreengine::rhi::Device *device_;
  std::filesystem::path asset_dir_;

  auroreengine::rhi::Sampler cubemap_sampler_;
  auroreengine::rhi::Pipeline pipeline_;

  CubemapTexture ground_;
  CubemapTexture clouds_;
  CubemapTexture specular_;

  bool textures_ready_{false};
  std::uint32_t staging_retire_countdown_{0};
  std::uint32_t max_face_dimension_{0};
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kGaiaVertBytes[] = {
#embed "shaders/firmware_fullscreen.vert.blob"
};
constexpr char kGaiaFragBytes[] = {
#embed "shaders/gaia_earth.frag.blob"
};
#pragma clang diagnostic pop

struct Vec3 {
  float x, y, z;
};
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float vdot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vcross(Vec3 a, Vec3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 vnorm(Vec3 a) {
  const float len = std::sqrt(vdot(a, a));
  return len > 1e-6F ? Vec3{a.x / len, a.y / len, a.z / len} : Vec3{0.0F, 0.0F, 1.0F};
}

struct OrbitalPreset {
  Vec3 cam_pos;
  Vec3 look_target;
  Vec3 sun_dir;
  float fovy_deg;
  float spin_offset;
  float glare_boost;
};

// 6 iconic PS3 Gaia camera views modeled on earth.qrc presets & INTERACT.mnu
constexpr std::array<OrbitalPreset, GaiaVisualizer::preset_count> kGaiaPresets{{
    // 0: Orbital Crescent Horizon (iconic PS3 Gaia hero view: Earth sweeping bottom-right, blazing cobalt limb)
    {{-0.58F, 0.34F, 1.56F}, {0.18F, -0.22F, 0.0F}, {0.82F, 0.24F, 0.52F}, 42.5F, -0.35F, 1.15F},
    // 1: Full Blue Marble (classic Apollo view over Africa/Europe/Atlantic)
    {{0.0F, 0.24F, 3.05F}, {0.0F, 0.0F, 0.0F}, {0.72F, 0.26F, 0.64F}, 40.0F, -0.20F, 0.90F},
    // 2: Sunset Terminator (sweeping along the golden dusk line with night city lights)
    {{-1.35F, 0.28F, 1.48F}, {0.08F, -0.06F, 0.0F}, {0.92F, 0.16F, -0.36F}, 42.5F, 0.65F, 1.25F},
    // 3: Polar Aurora Orbit (high-latitude sweep across northern hemisphere)
    {{0.42F, 1.38F, 1.52F}, {0.0F, -0.10F, 0.0F}, {-0.62F, 0.34F, 0.71F}, 44.0F, 1.15F, 1.00F},
    // 4: Asahi Eclipse Rim (backlit Earth silhouette with blazing sapphire-gold solar limb)
    {{0.24F, 0.16F, 2.38F}, {0.04F, -0.04F, 0.0F}, {-0.54F, 0.22F, -0.81F}, 41.0F, 2.10F, 1.65F},
    // 5: Deep Space Drift (majestic wide orbit in deep starfield)
    {{0.85F, -0.32F, 3.35F}, {-0.14F, 0.06F, 0.0F}, {-0.78F, 0.30F, 0.55F}, 42.5F, -1.60F, 1.00F},
}};

} // namespace

bool GaiaVisualizer::load_cubemap_from_disk(const std::string &prefix,
                                            CubemapTexture &out,
                                            bool single_channel) {
  namespace rhi = auroreengine::rhi;
  const std::uint32_t bpp = single_channel ? 1u : 4u;
  std::uint32_t src_w = 0;
  std::uint32_t src_h = 0;
  std::uint32_t face_w = 0;
  std::uint32_t face_h = 0;
  rhi::Buffer staging;
  std::uint8_t *dst = nullptr;
  std::size_t face_size = 0;

  for (int face = 0; face < 6; ++face) {
    const auto path = asset_dir_ / (prefix + "_" + std::to_string(face) + ".jpg");
    if (!std::filesystem::exists(path)) {
      spdlog::warn("GaiaVisualizer: missing cubemap face {}", path.string());
      return false;
    }
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> raw{
        IMG_Load(path.string().c_str()), SDL_FreeSurface};
    if (!raw) {
      spdlog::warn("GaiaVisualizer: failed to load {}: {}", path.string(), IMG_GetError());
      return false;
    }
    std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> rgba{
        SDL_ConvertSurfaceFormat(raw.get(), SDL_PIXELFORMAT_RGBA32, 0), SDL_FreeSurface};
    raw.reset();
    if (!rgba) {
      spdlog::warn("GaiaVisualizer: failed to convert {} to RGBA32", path.string());
      return false;
    }
    if (face == 0) {
      src_w = static_cast<std::uint32_t>(rgba->w);
      src_h = static_cast<std::uint32_t>(rgba->h);
      face_w = src_w;
      face_h = src_h;
      if (max_face_dimension_ > 0u && std::max(src_w, src_h) > max_face_dimension_) {
        const double ratio = static_cast<double>(max_face_dimension_) / static_cast<double>(std::max(src_w, src_h));
        face_w = std::max(1u, static_cast<std::uint32_t>(std::lround(src_w * ratio)));
        face_h = std::max(1u, static_cast<std::uint32_t>(std::lround(src_h * ratio)));
      }
      face_size = static_cast<std::size_t>(face_w) * face_h * bpp;
      staging = device_->create_buffer(face_size * 6u, rhi::BufferUsage::TransferSrc,
                                       rhi::MemoryHint::CpuToGpuMapped, "Gaia " + prefix + " Staging");
      dst = static_cast<std::uint8_t *>(staging.mapped());
    } else if (static_cast<std::uint32_t>(rgba->w) != src_w ||
               static_cast<std::uint32_t>(rgba->h) != src_h) {
      spdlog::warn("GaiaVisualizer: mismatched face dimensions in {}", path.string());
      return false;
    }
    std::uint8_t *face_dst = dst + static_cast<std::size_t>(face) * static_cast<std::size_t>(face_size);
    const auto *src = static_cast<const std::uint8_t *>(rgba->pixels);
    const bool downscale = (face_w != src_w || face_h != src_h);
    if (!downscale) {
      if (single_channel) {
        for (std::uint32_t y = 0; y < face_h; ++y) {
          const auto *row = src + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch);
          auto *out_row = face_dst + static_cast<std::size_t>(y) * face_w;
          for (std::uint32_t x = 0; x < face_w; ++x) {
            out_row[x] = row[x * 4u];
          }
        }
      } else {
        const std::size_t row_bytes = static_cast<std::size_t>(face_w) * 4u;
        for (std::uint32_t y = 0; y < face_h; ++y) {
          std::memcpy(face_dst + y * row_bytes,
                      src + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch),
                      row_bytes);
        }
      }
    } else {
      for (std::uint32_t y = 0; y < face_h; ++y) {
        const std::uint32_t sy0 = (y * src_h) / face_h;
        const std::uint32_t sy1 = std::max(sy0 + 1u, ((y + 1u) * src_h) / face_h);
        for (std::uint32_t x = 0; x < face_w; ++x) {
          const std::uint32_t sx0 = (x * src_w) / face_w;
          const std::uint32_t sx1 = std::max(sx0 + 1u, ((x + 1u) * src_w) / face_w);
          const std::uint32_t count = (sy1 - sy0) * (sx1 - sx0);
          if (single_channel) {
            std::uint32_t sum = 0;
            for (std::uint32_t sy = sy0; sy < sy1; ++sy) {
              const auto *row = src + static_cast<std::size_t>(sy) * static_cast<std::size_t>(rgba->pitch);
              for (std::uint32_t sx = sx0; sx < sx1; ++sx) sum += row[sx * 4u];
            }
            face_dst[static_cast<std::size_t>(y) * face_w + x] = static_cast<std::uint8_t>((sum + count / 2u) / count);
          } else {
            std::uint32_t sum[4]{0, 0, 0, 0};
            for (std::uint32_t sy = sy0; sy < sy1; ++sy) {
              const auto *row = src + static_cast<std::size_t>(sy) * static_cast<std::size_t>(rgba->pitch);
              for (std::uint32_t sx = sx0; sx < sx1; ++sx) {
                for (std::uint32_t c = 0; c < 4u; ++c) sum[c] += row[sx * 4u + c];
              }
            }
            auto *out_px = face_dst + (static_cast<std::size_t>(y) * face_w + x) * 4u;
            for (std::uint32_t c = 0; c < 4u; ++c) {
              out_px[c] = static_cast<std::uint8_t>((sum[c] + count / 2u) / count);
            }
          }
        }
      }
    }
  }

  out.texture = device_->create_texture({
      .extent = {face_w, face_h},
      .format = single_channel ? rhi::PixelFormat::R8Unorm : rhi::PixelFormat::RGBA8Unorm,
      .mip_levels = 0,
      .cube = true,
      .swizzle = single_channel ? rhi::Swizzle::RRR1 : rhi::Swizzle::Identity,
      .debug_name = "Gaia " + prefix,
  });
  out.staging = std::move(staging);
  out.uploaded = false;
  return true;
}

void GaiaVisualizer::preload(std::span<const auroreengine::rhi::PassRef> passes) {
  namespace rhi = auroreengine::rhi;
  if (passes.empty()) return;

  if (!textures_ready_) {
    if (!load_cubemap_from_disk("ground", ground_, false) ||
        !load_cubemap_from_disk("clouds", clouds_, true) ||
        !load_cubemap_from_disk("specular", specular_, true)) {
      spdlog::warn("GaiaVisualizer: cubemap textures not found in {}", asset_dir_.string());
      textures_ready_ = false;
      return;
    }
    if (!cubemap_sampler_) {
      auto desc = rhi::SamplerDesc::linear_clamp();
      desc.max_lod = 12.0F;
      cubemap_sampler_ = device_->create_sampler(desc);
    }
    textures_ready_ = true;
  }

  if (!pipeline_) {
    rhi::PipelineDesc desc{
        .vertex = rhi::shader<std::to_array(kGaiaVertBytes)>(),
        .fragment = rhi::shader<std::to_array(kGaiaFragBytes)>(),
        .push_constant_size = sizeof(PushConstants),
        .push_constant_stages = rhi::ShaderStage::Fragment,
        .blend = {true, rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::OneMinusSrcAlpha, rhi::BlendOp::Add,
                  rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendOp::Add},
        .debug_name = "OpenXMB Gaia Earth",
    };
    for (std::uint32_t i = 0; i < 3; ++i)
      desc.bindings.push_back({.binding = i, .type = rhi::BindingType::Texture, .stages = rhi::ShaderStage::Fragment});
    pipeline_ = device_->create_pipeline(std::move(desc));
  }
  pipeline_.prepare(passes);
}

void GaiaVisualizer::ensure_uploaded(auroreengine::rhi::CommandList &cmd) {
  if (!textures_ready_) return;
  const auto upload = [&cmd](CubemapTexture &t) {
    if (t.uploaded || !t.staging) return false;
    const auto e = t.texture.extent();
    const std::size_t face_bytes = static_cast<std::size_t>(e.width) * e.height *
                                   auroreengine::rhi::bytes_per_pixel(t.texture.format());
    std::array<auroreengine::rhi::TextureUpload, 6> faces{};
    for (std::uint32_t face = 0; face < 6; ++face)
      faces[face] = {.buffer_offset = face_bytes * face, .layer = face};
    cmd.upload(t.texture, t.staging, faces, true);
    t.uploaded = true;
    return true;
  };
  bool had_pending = upload(ground_);
  had_pending = upload(clouds_) || had_pending;
  had_pending = upload(specular_) || had_pending;
  if (had_pending) {
    // Wait a few frames so all in-flight command buffers finish reading the
    // staging buffers before freeing ~72 MiB of host-mapped memory.
    staging_retire_countdown_ = 4;
  } else if (staging_retire_countdown_ > 0) {
    --staging_retire_countdown_;
    if (staging_retire_countdown_ == 0) {
      auto release_staging = [](CubemapTexture &t) { t.staging.reset(); };
      release_staging(ground_);
      release_staging(clouds_);
      release_staging(specular_);
    }
  }
}

void GaiaVisualizer::unload(auroreengine::window *win) {
  if (!textures_ready_) return;
  struct RetiredCubemaps {
    CubemapTexture ground, clouds, specular;
  };
  auto retired = std::make_shared<RetiredCubemaps>();
  retired->ground = std::move(ground_);
  retired->clouds = std::move(clouds_);
  retired->specular = std::move(specular_);
  textures_ready_ = false;
  staging_retire_countdown_ = 0;
  if (win) {
    win->retire_after_flight(std::move(retired));
  }
}

void GaiaVisualizer::bind_and_draw(auroreengine::rhi::CommandList &cmd, const PushConstants &pc) {
  cmd.bind_pipeline(pipeline_);
  cmd.bind_texture(0, ground_.texture.ref(), cubemap_sampler_);
  cmd.bind_texture(1, clouds_.texture.ref(), cubemap_sampler_);
  cmd.bind_texture(2, specular_.texture.ref(), cubemap_sampler_);
  cmd.push_constants(pc);
  cmd.draw(3);
}

void GaiaVisualizer::render(auroreengine::rhi::CommandList &cmd, const GaiaRenderInput &input) {
  if (!ready()) return;
  const auto extent = cmd.extent();

  const float t = static_cast<float>(input.time_seconds);
  const float aspect_ratio =
      static_cast<float>(std::max(1u, extent.width)) /
      static_cast<float>(std::max(1u, extent.height));
  if (input.geo) {
    render_geo(cmd, input, *input.geo, t, aspect_ratio);
    return;
  }
  const int idx = ((input.preset_index % preset_count) + preset_count) % preset_count;
  const auto &preset = kGaiaPresets[static_cast<std::size_t>(idx)];

  // Gentle orbital drift + user right-stick orbit offset
  const float drift_yaw = std::sin(t * 0.045F) * 0.16F + input.orbit_yaw_offset;
  const float drift_pitch = std::cos(t * 0.032F) * 0.07F + input.orbit_pitch_offset;

  const auto rot_y = [](const Vec3 &v, float a) {
    const float c = std::cos(a), s = std::sin(a);
    return Vec3{c * v.x + s * v.z, v.y, -s * v.x + c * v.z};
  };
  const auto rot_x = [](const Vec3 &v, float a) {
    const float c = std::cos(a), s = std::sin(a);
    return Vec3{v.x, c * v.y - s * v.z, s * v.y + c * v.z};
  };

  // Subtle bass breathing on camera altitude
  const float dist_scale = 1.0F - std::clamp(input.bass, 0.0F, 1.0F) * 0.025F;
  Vec3 cam_pos = rot_y(rot_x(preset.cam_pos * dist_scale, drift_pitch), drift_yaw);
  Vec3 look_target = rot_y(preset.look_target, drift_yaw * 0.45F);
  Vec3 fwd = vnorm(look_target - cam_pos);
  Vec3 world_up{0.0F, 1.0F, 0.0F};
  if (std::abs(vdot(fwd, world_up)) > 0.98F) world_up = {0.0F, 0.0F, 1.0F};
  Vec3 right = vnorm(vcross(fwd, world_up));

  // Slow realistic Earth rotation + independent faster cloud drift
  const float planet_spin = preset.spin_offset + t * 0.038F;
  const float cloud_drift = t * 0.011F;
  const float sun_drift = std::sin(t * 0.018F) * 0.12F;
  Vec3 sun_dir = vnorm(rot_y(preset.sun_dir, sun_drift));

  const float aspect = aspect_ratio;
  constexpr float kDegToRad = 3.14159265359F / 180.0F;
  const float tan_half_fov = std::tan(preset.fovy_deg * 0.5F * kDegToRad);

  PushConstants pc{};
  pc.cam_pos_fov = {cam_pos.x, cam_pos.y, cam_pos.z, tan_half_fov};
  pc.cam_fwd_aspect = {fwd.x, fwd.y, fwd.z, aspect};
  pc.cam_right_time = {right.x, right.y, right.z, t};
  pc.sun_dir_cloud_rot = {sun_dir.x, sun_dir.y, sun_dir.z, cloud_drift};
  pc.audio_spin = {
      std::clamp(input.bass, 0.0F, 1.5F),
      std::clamp(input.mid, 0.0F, 1.5F),
      std::clamp(input.treble, 0.0F, 1.5F),
      planet_spin,
  };
  pc.atm_params = {0.86F * std::max(input.exposure_scale, 0.0F), preset.glare_boost, 1.05F,
                   std::clamp(input.fade_alpha, 0.0F, 1.0F)};
  bind_and_draw(cmd, pc);
}

void GaiaVisualizer::render_geo(auroreengine::rhi::CommandList &cmd,
                                const GaiaRenderInput &input, const GaiaGeoView &geo,
                                float t, float aspect) {
  constexpr float kFovyDegrees = 40.0F;
  constexpr float kDegToRad = 3.14159265359F / 180.0F;
  const float tan_half_fov = std::tan(kFovyDegrees * 0.5F * kDegToRad);
  const Vec3 focus = vnorm({geo.focus[0], geo.focus[1], geo.focus[2]});
  const Vec3 cam_pos = focus * std::max(geo.distance, 1.2F);
  // North stays up on screen: the camera's right is east at the focus.
  Vec3 world_up{0.0F, 1.0F, 0.0F};
  if (std::abs(vdot(focus, world_up)) > 0.98F) world_up = {0.0F, 0.0F, 1.0F};
  const Vec3 toward = focus * -1.0F;
  const Vec3 east = vnorm(vcross(toward, world_up));
  // Turning the view right moves the focused place left on screen; aim so
  // it lands at screen_x.
  const float turn = std::atan(-geo.screen_x * tan_half_fov * aspect);
  const Vec3 fwd = vnorm(Vec3{toward.x * std::cos(turn) + east.x * std::sin(turn),
                              toward.y * std::cos(turn) + east.y * std::sin(turn),
                              toward.z * std::cos(turn) + east.z * std::sin(turn)});
  const Vec3 right = vnorm(vcross(fwd, world_up));
  const Vec3 sun = vnorm({geo.sun[0], geo.sun[1], geo.sun[2]});

  PushConstants pc{};
  pc.cam_pos_fov = {cam_pos.x, cam_pos.y, cam_pos.z, tan_half_fov};
  pc.cam_fwd_aspect = {fwd.x, fwd.y, fwd.z, aspect};
  pc.cam_right_time = {right.x, right.y, right.z, t};
  // The ground is not spun (it is sampled in its own frame); only the
  // clouds drift.
  pc.sun_dir_cloud_rot = {sun.x, sun.y, sun.z, t * 0.004F};
  pc.audio_spin = {0.0F, 0.0F, 0.0F, 0.0F};
  pc.atm_params = {0.86F * std::max(input.exposure_scale, 0.0F), 1.0F, 1.05F,
                   std::clamp(input.fade_alpha, 0.0F, 1.0F)};
  bind_and_draw(cmd, pc);
}

} // namespace openxmb::xmb
