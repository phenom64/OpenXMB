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
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "openxmb/xmb/firmware_wave.hpp"

export module openxmb.xmb.firmware_wave_renderer;

import auroreengine;

export namespace openxmb::xmb {

struct FirmwareWaveRenderInput {
  int month_zero_based{5}; // 0..11 (default June)
  int day_of_month{15};    // 1..31
  float local_hour{12.0F}; // 0..24
  double wave_seconds{0.0};
  bool waves_enabled{true};
  bool particles_enabled{true};
  bool use_custom_colour{false};
  std::array<float, 3> custom_colour{0.2F, 0.4F, 0.7F};
  float ribbon_gain{1.0F};
  float particle_gain{1.0F};
  bool boot_active{false};
  float boot_exposure_top{1.0F};
  float boot_exposure_bottom{1.0F};
  bool use_scene_override{false};
  FirmwareSceneParams scene_override{};
  // Classic background: shade the ribbon as one soft sheet (lines2) instead
  // of the Original's fine silk lines (lines1).
  bool sheet_shading{false};
  // Continuous [0..1] blend into back_colours1 (negative = derive from scene.colour_shader)
  float bg1_blend{-1.0F};
  // Optional radial corner underglow/flare (used by retail gameboot bottom-right
  // XMB colour underglow and Prototype 0.90 gameboot crimson flare).
  std::array<float, 4> corner_glow{0.0F, 0.0F, 0.0F, 0.0F};
  std::array<float, 4> corner_geom{0.82F, 0.95F, 1.35F, 1.85F};
};

class FirmwareWaveRenderer {
public:
  explicit FirmwareWaveRenderer(auroreengine::rhi::Device &device) : device_(&device) {}
  ~FirmwareWaveRenderer() = default;

  // `present_passes` are the host passes render() draws into.
  void preload(std::span<const auroreengine::rhi::PassRef> present_passes);

  // (Re)creates screen-sized targets when the framebuffer extent changes.
  void prepare(auroreengine::rhi::Extent2D framebuffer_extent);

  // Records all offscreen passes (64x32 background, full-res R16F ribbon,
  // full-res RGBA8 composite, 6-mip HDR glare pyramid + separable 15-tap RGB
  // Gaussian + additive AccGlare). Call outside any render pass, BEFORE
  // beginning backgroundRenderPass.
  void prerender(auroreengine::rhi::CommandList &cmd, const FirmwareWaveRenderInput &input);

  // Draws ToneApplyDisplay (scene + glare + dither) and both additive particle
  // passes (particles_quads + particles_second) INSIDE backgroundRenderPass.
  void render(auroreengine::rhi::CommandList &cmd, const FirmwareWaveRenderInput &input);

  [[nodiscard]] bool ready() const noexcept { return ready_; }

  void reset_simulation() noexcept { sim_.reset(); }

  void inject_ui_wind(float dir_x, float dir_y, float strength = 1.0F) noexcept {
    sim_.inject_ui_wind(dir_x, dir_y, strength);
  }

private:
  struct StagingTexture {
    auroreengine::rhi::Texture texture;
    auroreengine::rhi::Buffer staging;
    bool dirty{true};
  };

  struct ParticleUbo {
    std::array<float, 16> modelview{};
    std::array<float, 16> mvp{};
    std::array<float, 16> light_pack{};
    std::array<float, 4> front_facing_quat{0.0F, 0.0F, 0.0F, 1.0F};
    std::array<float, 4> particle_size{0.0464771F, 0.0772033F, 0.874062F, 0.0F};
    std::array<float, 4> focus{4.80505F, 6.12435F, 12.8327F, 16.37399F};
    std::array<float, 4> focus_curves{2.47206F, 1.83324F, 71.846F * 3.14159265359F / 180.0F, 0.0F};
    std::array<float, 4> near_control{13.19F, 3.79F, 0.722F, 0.0F};
    std::array<float, 4> transparency{1.33319F, 1.0F, 0.0F, 0.0F};
    std::array<float, 4> darkness{6.24028F, 13.9F, 0.0F, 0.0F};
    std::array<float, 4> glare{0.159705F, 5.44386F, 0.99F, 4.44F};
    std::array<float, 4> life_bounds_min{-10.5F, -3.8F, -12.0F, 0.0F};
    std::array<float, 4> life_bounds_max{10.5F, 3.8F, -2.0F, 0.0F};
    std::array<float, 4> color_gamma{1.0F, 0.96F, 0.91F, 0.72F};
    std::array<float, 4> pass_params{1.0F, 0.0F, 1.0F, 0.0F};
  };

  static constexpr std::size_t kGlareMipCount = 6;
  static constexpr std::array<auroreengine::rhi::Extent2D, kGlareMipCount> kGlareMipExtents{{
      {128, 64}, {64, 32}, {32, 16}, {16, 8}, {8, 4}, {4, 2},
  }};

  void create_pipelines();
  void create_static_resources();
  void create_glare_targets();
  void create_screen_sized_targets(auroreengine::rhi::Extent2D extent);
  void update_month_palettes_if_needed(int month_curr, int month_next);
  void flush_dirty_textures(auroreengine::rhi::CommandList &cmd);
  auroreengine::rhi::RenderTarget make_target(auroreengine::rhi::Extent2D extent,
                                              auroreengine::rhi::PixelFormat format,
                                              const char *name);
  StagingTexture make_staging_texture(auroreengine::rhi::Extent2D extent,
                                      auroreengine::rhi::PixelFormat format, const char *name);

  auroreengine::rhi::Device *device_;
  auroreengine::rhi::Extent2D extent_{};
  bool ready_{false};

  auroreengine::rhi::Sampler linear_clamp_sampler_;
  auroreengine::rhi::Sampler linear_repeat_sampler_;

  auroreengine::rhi::Pipeline pipe_bg_;
  auroreengine::rhi::Pipeline pipe_ribbon_;
  auroreengine::rhi::Pipeline pipe_composite_;
  auroreengine::rhi::Pipeline pipe_glare_pre_;
  auroreengine::rhi::Pipeline pipe_glare_blur_;
  auroreengine::rhi::Pipeline pipe_glare_acc_;
  auroreengine::rhi::Pipeline pipe_present_;
  auroreengine::rhi::Pipeline pipe_particles_;

  // Static index buffer (35,306 uint32 indices)
  auroreengine::rhi::Buffer ribbon_ib_;

  // Palette textures (4 active 64x32 RGBA16F) + 128x128 procedural iridescent texture
  std::array<StagingTexture, 4> palette_tex_{}; // day1, day2, night1, night2
  StagingTexture iridescent_tex_{};
  int uploaded_month_curr_{-1};
  int uploaded_month_next_{-1};

  // Offscreen render targets
  auroreengine::rhi::RenderTarget bg_rt_;        // 64x32 RGBA16F
  auroreengine::rhi::RenderTarget ribbon_rt_;    // full-res R16F
  auroreengine::rhi::RenderTarget composite_rt_; // full-res RGBA8_UNORM
  auroreengine::rhi::RenderTarget glare_pre_rt_; // 128x540 RGBA16F
  std::array<auroreengine::rhi::RenderTarget, kGlareMipCount> glare_mip_rt_{};
  std::array<auroreengine::rhi::RenderTarget, kGlareMipCount> glare_h_rt_{};
  std::array<auroreengine::rhi::RenderTarget, kGlareMipCount> glare_v_rt_{};
  auroreengine::rhi::RenderTarget glare_acc_rt_; // 128x64 RGBA16F

  ParticleUbo particle_ubo_{};
  FirmwareWaveSimulation sim_;
  float last_particle_alpha_{1.0F};
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kFullscreenVertBytes[] = {
#embed "shaders/firmware_fullscreen.vert.spv"
};
constexpr char kBgFragBytes[] = {
#embed "shaders/firmware_bg.frag.spv"
};
constexpr char kRibbonVertBytes[] = {
#embed "shaders/firmware_ribbon.vert.spv"
};
constexpr char kRibbonFragBytes[] = {
#embed "shaders/firmware_ribbon.frag.spv"
};
constexpr char kCompositeFragBytes[] = {
#embed "shaders/firmware_composite.frag.spv"
};
constexpr char kGlarePreFragBytes[] = {
#embed "shaders/firmware_glare_pre.frag.spv"
};
constexpr char kGlareBlurFragBytes[] = {
#embed "shaders/firmware_glare_blur.frag.spv"
};
constexpr char kGlareAccFragBytes[] = {
#embed "shaders/firmware_glare_acc.frag.spv"
};
constexpr char kPresentFragBytes[] = {
#embed "shaders/firmware_present.frag.spv"
};
constexpr char kParticlesVertBytes[] = {
#embed "shaders/firmware_particles.vert.spv"
};
constexpr char kParticlesFragBytes[] = {
#embed "shaders/firmware_particles.frag.spv"
};
#pragma clang diagnostic pop

constexpr auto kFullscreenVertSpv = auroreengine::convert<std::to_array(kFullscreenVertBytes), std::uint32_t>();
constexpr auto kBgFragSpv = auroreengine::convert<std::to_array(kBgFragBytes), std::uint32_t>();
constexpr auto kRibbonVertSpv = auroreengine::convert<std::to_array(kRibbonVertBytes), std::uint32_t>();
constexpr auto kRibbonFragSpv = auroreengine::convert<std::to_array(kRibbonFragBytes), std::uint32_t>();
constexpr auto kCompositeFragSpv = auroreengine::convert<std::to_array(kCompositeFragBytes), std::uint32_t>();
constexpr auto kGlarePreFragSpv = auroreengine::convert<std::to_array(kGlarePreFragBytes), std::uint32_t>();
constexpr auto kGlareBlurFragSpv = auroreengine::convert<std::to_array(kGlareBlurFragBytes), std::uint32_t>();
constexpr auto kGlareAccFragSpv = auroreengine::convert<std::to_array(kGlareAccFragBytes), std::uint32_t>();
constexpr auto kPresentFragSpv = auroreengine::convert<std::to_array(kPresentFragBytes), std::uint32_t>();
constexpr auto kParticlesVertSpv = auroreengine::convert<std::to_array(kParticlesVertBytes), std::uint32_t>();
constexpr auto kParticlesFragSpv = auroreengine::convert<std::to_array(kParticlesFragBytes), std::uint32_t>();

struct BgPush {
  std::array<float, 4> times{};
  std::array<float, 4> blends{};
  std::array<float, 4> custom_color{};
};

struct RibbonPush {
  std::array<float, 4> line_params{};
  std::array<float, 4> extra{};
};

struct CompositePush {
  std::array<float, 4> colour1{};
  std::array<float, 4> colour2{};
  std::array<float, 4> colour3{};
  std::array<float, 4> colour4{};
  std::array<float, 4> hdr{};
  std::array<float, 4> resolution{};
};

struct GlarePrePush {
  std::array<float, 4> hdr{};
};

struct GlareBlurPush {
  std::array<float, 4> offset_lod{};
  std::array<float, 4> wR0{};
  std::array<float, 4> wR1{};
  std::array<float, 4> wG0{};
  std::array<float, 4> wG1{};
  std::array<float, 4> wB0{};
  std::array<float, 4> wB1{};
};

struct GlareAccPush {
  std::array<float, 4> params{};
};

struct PresentPush {
  std::array<float, 4> glare_params{};
  std::array<float, 4> corner_glow{};
  std::array<float, 4> corner_geom{};
};

struct ParticlePush {
  std::array<float, 4> pass_override{};
};

// Clean IEEE-754 float32 -> float16 converter for [0, 1] palette upload
[[nodiscard]] std::uint16_t float_to_f16(float value) noexcept {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  const std::uint32_t sign = (bits >> 16) & 0x8000u;
  int exp = static_cast<int>((bits >> 23) & 0xFFu) - 127 + 15;
  std::uint32_t mant = bits & 0x007FFFFFu;
  if (exp <= 0) {
    if (exp < -10) return static_cast<std::uint16_t>(sign);
    mant = (mant | 0x00800000u) >> static_cast<unsigned>(1 - exp);
    return static_cast<std::uint16_t>(sign | ((mant + 0x00001000u) >> 13));
  }
  if (exp >= 31) {
    return static_cast<std::uint16_t>(sign | 0x7C00u);
  }
  return static_cast<std::uint16_t>(sign | (static_cast<std::uint32_t>(exp) << 10) | ((mant + 0x00001000u) >> 13));
}

// Smooth procedural pastel marble iridescent texture (128x128 RGBA8, mean RGB ~ (0.67, 0.54, 0.67))
void generate_iridescent_128x128(std::vector<std::uint8_t> &out_rgba) {
  constexpr int W = 128;
  out_rgba.resize(W * W * 4);
  constexpr float kTau = 6.28318530718F;
  for (int y = 0; y < W; ++y) {
    const float v = static_cast<float>(y) / static_cast<float>(W);
    for (int x = 0; x < W; ++x) {
      const float u = static_cast<float>(x) / static_cast<float>(W);
      const float warp_x = 0.22F * std::sin(kTau * (u * 2.0F + v * 1.0F) + 0.4F) +
                           0.11F * std::cos(kTau * (u * 3.0F - v * 2.0F) + 1.7F);
      const float warp_y = 0.22F * std::cos(kTau * (u * 1.0F - v * 2.0F) + 2.1F) +
                           0.11F * std::sin(kTau * (u * 2.0F + v * 3.0F) + 0.9F);
      const float p = u + warp_x;
      const float q = v + warp_y;
      const float r = 0.67F + 0.28F * std::sin(kTau * (p * 1.0F + q * 1.0F) + 0.3F) +
                      0.10F * std::cos(kTau * (p * 2.0F - q * 1.0F));
      const float g = 0.54F + 0.22F * std::sin(kTau * (p * 1.0F - q * 1.0F) + 2.2F) +
                      0.09F * std::sin(kTau * (p * 2.0F + q * 2.0F));
      const float b = 0.67F + 0.25F * std::cos(kTau * (p * 1.0F + q * 2.0F) + 4.1F) +
                      0.10F * std::sin(kTau * (p * 1.0F - q * 2.0F));
      const std::size_t idx = static_cast<std::size_t>(y * W + x) * 4;
      out_rgba[idx + 0] = static_cast<std::uint8_t>(std::clamp(r, 0.0F, 1.0F) * 255.0F + 0.5F);
      out_rgba[idx + 1] = static_cast<std::uint8_t>(std::clamp(g, 0.0F, 1.0F) * 255.0F + 0.5F);
      out_rgba[idx + 2] = static_cast<std::uint8_t>(std::clamp(b, 0.0F, 1.0F) * 255.0F + 0.5F);
      out_rgba[idx + 3] = 255u;
    }
  }
}

} // namespace

void FirmwareWaveRenderer::preload(std::span<const auroreengine::rhi::PassRef> present_passes) {
  namespace rhi = auroreengine::rhi;
  if (present_passes.empty()) {
    throw std::invalid_argument("FirmwareWaveRenderer requires a render pass");
  }
  if (!ready_) {
    // Nearest mip, base level only: the targets carry a single level.
    auto clamp = rhi::SamplerDesc::linear_clamp();
    clamp.mipmap_mode = rhi::MipmapMode::Nearest;
    clamp.max_lod = 0.0F;
    linear_clamp_sampler_ = device_->create_sampler(clamp);
    auto repeat = rhi::SamplerDesc::linear_repeat();
    repeat.mipmap_mode = rhi::MipmapMode::Nearest;
    repeat.max_lod = 0.0F;
    linear_repeat_sampler_ = device_->create_sampler(repeat);

    create_pipelines();
    create_static_resources();
    create_glare_targets();
    ready_ = true;
  }
  pipe_present_.prepare(present_passes);
  pipe_particles_.prepare(present_passes);
}

void FirmwareWaveRenderer::create_pipelines() {
  namespace rhi = auroreengine::rhi;
  const auto tex = [](std::uint32_t binding, rhi::ShaderStageFlags stages = rhi::ShaderStage::Fragment) {
    return rhi::BindingDesc{.binding = binding, .type = rhi::BindingType::Texture, .stages = stages};
  };
  constexpr auto additive = rhi::BlendState::additive();
  const auto fullscreen = [&](std::span<const std::uint32_t> frag, std::vector<rhi::BindingDesc> bindings,
                              std::uint32_t push_size, bool blend, const char *name) {
    return device_->create_pipeline({
        .vertex = {.spirv = kFullscreenVertSpv},
        .fragment = {.spirv = frag},
        .bindings = std::move(bindings),
        .push_constant_size = push_size,
        .push_constant_stages = rhi::ShaderStage::Fragment,
        .blend = blend ? additive : rhi::BlendState::opaque(),
        .debug_name = name,
    });
  };
  pipe_bg_ = fullscreen(kBgFragSpv, {tex(0), tex(1), tex(2), tex(3)}, sizeof(BgPush), false, "Firmware Wave Background");
  pipe_composite_ = fullscreen(kCompositeFragSpv, {tex(0), tex(1)}, sizeof(CompositePush), false, "Firmware Wave Composite");
  pipe_glare_pre_ = fullscreen(kGlarePreFragSpv, {tex(0)}, sizeof(GlarePrePush), false, "Firmware Glare Source");
  pipe_glare_blur_ = fullscreen(kGlareBlurFragSpv, {tex(0)}, sizeof(GlareBlurPush), false, "Firmware Glare Blur");
  pipe_glare_acc_ = fullscreen(kGlareAccFragSpv, {tex(0)}, sizeof(GlareAccPush), true, "Firmware Glare Accumulate");
  pipe_present_ = fullscreen(kPresentFragSpv, {tex(0), tex(1)}, sizeof(PresentPush), false, "Firmware Wave Present");

  // Ribbon: TriangleStrip + primitive restart + additive ONE+ONE into R only.
  auto ribbon_blend = additive;
  ribbon_blend.write_mask = rhi::ColorWrite::R;
  pipe_ribbon_ = device_->create_pipeline({
      .vertex = {.spirv = kRibbonVertSpv},
      .fragment = {.spirv = kRibbonFragSpv},
      .bindings = {{.binding = 0, .type = rhi::BindingType::UniformBuffer, .stages = rhi::ShaderStage::Vertex}},
      .push_constant_size = sizeof(RibbonPush),
      .topology = rhi::Topology::TriangleStrip,
      .primitive_restart = true,
      .blend = ribbon_blend,
      .debug_name = "Firmware Wave Ribbon",
  });
  pipe_particles_ = device_->create_pipeline({
      .vertex = {.spirv = kParticlesVertSpv},
      .fragment = {.spirv = kParticlesFragSpv},
      .vertex_bindings = {{.binding = 0, .stride = sizeof(FirmwareParticleInstance), .per_instance = true}},
      .vertex_attributes = {{.location = 0, .binding = 0, .format = rhi::VertexFormat::Float4,
                             .offset = offsetof(FirmwareParticleInstance, pos_alpha)},
                            {.location = 1, .binding = 0, .format = rhi::VertexFormat::Float4,
                             .offset = offsetof(FirmwareParticleInstance, rot_quat)}},
      .bindings = {{.binding = 1, .type = rhi::BindingType::UniformBuffer},
                   tex(2)},
      .push_constant_size = sizeof(ParticlePush),
      .blend = additive,
      .debug_name = "Firmware Wave Particles",
  });
}

auroreengine::rhi::RenderTarget FirmwareWaveRenderer::make_target(
    auroreengine::rhi::Extent2D extent, auroreengine::rhi::PixelFormat format, const char *name) {
  return device_->create_render_target({.extent = extent, .color_format = format, .debug_name = name});
}

FirmwareWaveRenderer::StagingTexture FirmwareWaveRenderer::make_staging_texture(
    auroreengine::rhi::Extent2D extent, auroreengine::rhi::PixelFormat format, const char *name) {
  namespace rhi = auroreengine::rhi;
  StagingTexture tex{};
  tex.texture = device_->create_texture({.extent = extent, .format = format, .debug_name = name});
  tex.staging = device_->create_buffer(static_cast<std::size_t>(extent.width) * extent.height * rhi::bytes_per_pixel(format),
                                       rhi::BufferUsage::TransferSrc, rhi::MemoryHint::CpuToGpuMapped,
                                       std::string(name) + " Staging");
  return tex;
}

void FirmwareWaveRenderer::create_static_resources() {
  namespace rhi = auroreengine::rhi;
  // Static 35,306-index uint32 ribbon strip index buffer
  const auto indices = build_firmware_ribbon_indices();
  const std::size_t ib_bytes = indices.size() * sizeof(std::uint32_t);
  ribbon_ib_ = device_->create_buffer(ib_bytes, rhi::BufferUsage::Index, rhi::MemoryHint::CpuToGpuMapped,
                                      "Firmware Ribbon Indices");
  ribbon_ib_.write(0, indices.data(), ib_bytes);

  // 4 active 64x32 RGBA16F palette textures (day1, day2, night1, night2)
  for (auto &pt : palette_tex_) {
    pt = make_staging_texture({kFirmwarePaletteWidth, kFirmwarePaletteHeight}, rhi::PixelFormat::RGBA16F,
                              "Firmware Palette");
  }
  uploaded_month_curr_ = -1;
  uploaded_month_next_ = -1;

  // 128x128 RGBA8 procedural pastel iridescent texture
  iridescent_tex_ = make_staging_texture({128, 128}, rhi::PixelFormat::RGBA8Unorm, "Firmware Iridescent");
  std::vector<std::uint8_t> iri_bytes;
  generate_iridescent_128x128(iri_bytes);
  iridescent_tex_.staging.write(0, iri_bytes.data(), iri_bytes.size());
  iridescent_tex_.dirty = true;
}

void FirmwareWaveRenderer::create_glare_targets() {
  using auroreengine::rhi::PixelFormat;
  bg_rt_ = make_target({64, 32}, PixelFormat::RGBA16F, "Firmware Background");
  glare_pre_rt_ = make_target({128, 540}, PixelFormat::RGBA16F, "Firmware Glare Source");
  for (std::size_t m = 0; m < kGlareMipCount; ++m) {
    glare_mip_rt_[m] = make_target(kGlareMipExtents[m], PixelFormat::RGBA16F, "Firmware Glare Mip");
    glare_h_rt_[m] = make_target(kGlareMipExtents[m], PixelFormat::RGBA16F, "Firmware Glare H");
    glare_v_rt_[m] = make_target(kGlareMipExtents[m], PixelFormat::RGBA16F, "Firmware Glare V");
  }
  glare_acc_rt_ = make_target({128, 64}, PixelFormat::RGBA16F, "Firmware Glare Accumulation");
}

void FirmwareWaveRenderer::create_screen_sized_targets(auroreengine::rhi::Extent2D extent) {
  using auroreengine::rhi::PixelFormat;
  extent_ = extent;
  ribbon_rt_ = make_target(extent, PixelFormat::R16F, "Firmware Ribbon");
  composite_rt_ = make_target(extent, PixelFormat::RGBA8Unorm, "Firmware Composite");
}

void FirmwareWaveRenderer::prepare(auroreengine::rhi::Extent2D framebuffer_extent) {
  if (!ready_) {
    return;
  }
  if (framebuffer_extent.width > 0 && framebuffer_extent.height > 0 &&
      (framebuffer_extent != extent_ || !ribbon_rt_)) {
    create_screen_sized_targets(framebuffer_extent);
  }
}

void FirmwareWaveRenderer::update_month_palettes_if_needed(int month_curr,
                                                           int month_next) {
  if (month_curr == uploaded_month_curr_ && month_next == uploaded_month_next_) {
    return;
  }
  const std::array<std::pair<int, bool>, 4> specs{{
      {month_curr, false},
      {month_next, false},
      {month_curr, true},
      {month_next, true},
  }};
  std::array<float, kFirmwarePaletteWidth * kFirmwarePaletteHeight * 4> rgba_f32{};
  std::array<std::uint16_t, kFirmwarePaletteWidth * kFirmwarePaletteHeight * 4> rgba_f16{};
  for (std::size_t i = 0; i < 4; ++i) {
    evaluate_firmware_palette_64x32(specs[i].first, specs[i].second, rgba_f32);
    for (std::size_t k = 0; k < rgba_f32.size(); ++k) {
      rgba_f16[k] = float_to_f16(rgba_f32[k]);
    }
    const std::size_t bytes = rgba_f16.size() * sizeof(std::uint16_t);
    palette_tex_[i].staging.write(0, rgba_f16.data(), bytes);
    palette_tex_[i].dirty = true;
  }
  uploaded_month_curr_ = month_curr;
  uploaded_month_next_ = month_next;
}

void FirmwareWaveRenderer::flush_dirty_textures(auroreengine::rhi::CommandList &cmd) {
  auto upload_one = [&](StagingTexture &t) {
    if (!t.dirty) return;
    cmd.upload(t.texture, t.staging, {auroreengine::rhi::TextureUpload{}});
    t.dirty = false;
  };
  for (auto &pt : palette_tex_) {
    upload_one(pt);
  }
  upload_one(iridescent_tex_);
}

void FirmwareWaveRenderer::prerender(auroreengine::rhi::CommandList &cmd,
                                     const FirmwareWaveRenderInput &input) {
  using auroreengine::rhi::ClearValue;
  if (!ready_ || !ribbon_rt_ || extent_.width == 0 || extent_.height == 0) {
    return;
  }
  const float aspect = static_cast<float>(extent_.width) / static_cast<float>(extent_.height);

  // 1. Resolve exact firmware scene & background parameters
  const auto scene = input.use_scene_override
                         ? input.scene_override
                         : resolve_firmware_scene(input.local_hour);
  last_particle_alpha_ = std::clamp(scene.particle_global_alpha, 0.0F, 1.0F);
  const auto bg_u = resolve_firmware_background_uniforms(
      input.month_zero_based, input.day_of_month, input.local_hour, scene);

  update_month_palettes_if_needed(bg_u.month_curr, bg_u.month_next);
  flush_dirty_textures(cmd);

  // 2. Step deterministic ribbon/FFD + particle simulation (the 5.6 KiB
  // control grid and the particles are bound from the frame ring below).
  sim_.update(input.wave_seconds, scene, aspect, input.particles_enabled, false);
  if (input.particles_enabled) {
    ParticleUbo ubo{};
    std::array<float, 16> proj{};
    build_firmware_camera_matrices(aspect, ubo.modelview, proj, ubo.mvp);
    // Every value below comes from the active scene's PARTICLES.mnu.
    const auto &pp = scene.particles;
    ubo.light_pack = {
        0.0F, 0.0F, 2.0F, pp.lambert_coeff,          // col0: camPos, lambert_coeff
        4.16F, 2.63F, -7.6F, pp.specular_coeff,      // col1: spotPos, spec_coeff
        1.0F, 0.0F, 0.0F, pp.exposure,               // col2: spotAttn, exposure
        0.0F, pp.specular_power, 0.0F, pp.color_control, // col3: 0, spec_pow, 0, color_control
    };
    ubo.particle_size = {pp.size_middle, pp.size_near, pp.size_far, 0.0F};
    ubo.focus = {pp.near_focus - pp.near_focus_dist, pp.near_focus, pp.far_focus,
                 pp.far_focus + pp.far_focus_dist};
    ubo.focus_curves = {pp.near_focus_pow, pp.far_focus_pow,
                        71.846F * 3.14159265359F / 180.0F, 0.0F};
    ubo.near_control = {pp.size_align, pp.near_fuzziness, pp.near_align, 0.0F};
    ubo.transparency = {pp.fresnel, 1.0F, 0.0F, 0.0F};
    ubo.darkness = {pp.near_darkness, pp.far_darkness, 0.0F, 0.0F};
    ubo.glare = {pp.glare, pp.glare_scale, pp.glare_p1, pp.glare_p2};
    ubo.pass_params[0] = pp.iridescent_exp;
    particle_ubo_ = ubo;
  }

  const std::array clear_zero{ClearValue::rgba(0.0F, 0.0F, 0.0F, 0.0F)};
  const auto fullscreen = [&](auroreengine::rhi::RenderTarget &target, auroreengine::rhi::Pipeline &pipe) {
    cmd.begin_pass(target, clear_zero);
    cmd.bind_pipeline(pipe);
  };

  // 3. Pass 1: 64x32 RGBA16F Background (back_colours0)
  {
    fullscreen(bg_rt_, pipe_bg_);
    for (std::uint32_t i = 0; i < 4; ++i) cmd.bind_texture(i, palette_tex_[i].texture.ref(), linear_clamp_sampler_);
    const float bg1_blend = input.bg1_blend >= 0.0F
        ? std::clamp(input.bg1_blend, 0.0F, 1.0F)
        : (scene.colour_shader > 0 ? 1.0F : 0.0F);
    // Always keep real civil day_time in times.x so back_colours0 NEVER snaps to
    // midnight mid-crossfade when bg1_blend crosses 0.5; pass music pulse time in custom_color.w.
    const float music_pulse_time = static_cast<float>(input.wave_seconds) * 0.85F;
    const BgPush push{
        .times = {bg_u.day_time, bg_u.night_time, bg_u.month_time, bg_u.night_brightness},
        .blends = {bg_u.night_day_blend, bg_u.alpha, input.use_custom_colour ? 1.0F : 0.0F,
                   bg1_blend},
        .custom_color = {input.custom_colour[0], input.custom_colour[1], input.custom_colour[2], music_pulse_time},
    };
    cmd.push_constants(push);
    cmd.draw(3);
    cmd.end_pass();
  }

  // 4. Pass 2: Full-res R16F Additive Ribbon (lines1)
  {
    cmd.begin_pass(ribbon_rt_, clear_zero);
    if (input.waves_enabled && input.ribbon_gain > 0.001F) {
      cmd.bind_pipeline(pipe_ribbon_);
      cmd.bind_uniform_data(0, sim_.control_grid());
      const RibbonPush push{
          .line_params = {scene.mipmap_bias, scene.brightness, scene.fresnel, scene.thinness},
          .extra = {scene.spacing, input.ribbon_gain, scene.falloff, input.sheet_shading ? 1.0F : 0.0F},
      };
      cmd.push_constants(push);
      cmd.bind_index_buffer(ribbon_ib_, auroreengine::rhi::IndexType::UInt32);
      cmd.draw_indexed(kFirmwareRibbonIndexCount);
    }
    cmd.end_pass();
  }

  // 5. Pass 3: Full-res RGBA8 Composite + Extended Reinhard Pre-Expose (LinesController)
  const float white_sqr_rcp = 1.0F / std::max(scene.white_level * scene.white_level, 1e-4F);
  {
    fullscreen(composite_rt_, pipe_composite_);
    cmd.bind_texture(0, ribbon_rt_.color(), linear_clamp_sampler_);
    cmd.bind_texture(1, bg_rt_.color(), linear_clamp_sampler_);
    const CompositePush push{
        .colour1 = {scene.bg_colour1[0], scene.bg_colour1[1], scene.bg_colour1[2], 1.0F},
        .colour2 = {scene.bg_colour2[0], scene.bg_colour2[1], scene.bg_colour2[2], 1.0F},
        .colour3 = {scene.ribbon_colour3[0], scene.ribbon_colour3[1], scene.ribbon_colour3[2], 1.0F},
        .colour4 = {scene.ribbon_colour4[0], scene.ribbon_colour4[1], scene.ribbon_colour4[2], 1.0F},
        .hdr = {scene.exposure, white_sqr_rcp, scene.glare_thresh, input.waves_enabled ? 1.0F : 0.0F},
        .resolution = {static_cast<float>(extent_.width), static_cast<float>(extent_.height),
                       1.0F / static_cast<float>(extent_.width), 1.0F / static_cast<float>(extent_.height)},
    };
    cmd.push_constants(push);
    cmd.draw(3);
    cmd.end_pass();
  }

  // 6. Pass 4: HDR Glare Extraction -> 6-Mip Pyramid -> Separable 15-Tap RGB Gaussian -> AccGlare
  {
    // 4a. GlareSourcePre (1920x1080 -> 128x540)
    fullscreen(glare_pre_rt_, pipe_glare_pre_);
    cmd.bind_texture(0, composite_rt_.color(), linear_clamp_sampler_);
    const GlarePrePush gpre{.hdr = {scene.exposure, white_sqr_rcp, 0.0F, 0.0F}};
    cmd.push_constants(gpre);
    cmd.draw(3);
    cmd.end_pass();

    // 4b. Downsample pyramid: 128x540 -> 128x64 -> 64x32 -> ... -> 4x2
    for (std::size_t m = 0; m < kGlareMipCount; ++m) {
      fullscreen(glare_mip_rt_[m], pipe_glare_blur_);
      cmd.bind_texture(0, m == 0 ? glare_pre_rt_.color() : glare_mip_rt_[m - 1].color(), linear_clamp_sampler_);
      GlareBlurPush copy_push{};
      copy_push.offset_lod = {0.0F, 0.0F, 0.0F, 0.0F}; // mode=0 copy
      cmd.push_constants(copy_push);
      cmd.draw(3);
      cmd.end_pass();
    }

    // 4c. Separable 15-tap per-channel RGB Gaussian across all 6 mips (H then V)
    const auto wR = compute_firmware_gaussian_weights(scene.gaussian_rad[0]);
    const auto wG = compute_firmware_gaussian_weights(scene.gaussian_rad[1]);
    const auto wB = compute_firmware_gaussian_weights(scene.gaussian_rad[2]);
    GlareBlurPush gpush{};
    gpush.wR0 = {wR[0], wR[1], wR[2], wR[3]};
    gpush.wR1 = {wR[4], wR[5], wR[6], wR[7]};
    gpush.wG0 = {wG[0], wG[1], wG[2], wG[3]};
    gpush.wG1 = {wG[4], wG[5], wG[6], wG[7]};
    gpush.wB0 = {wB[0], wB[1], wB[2], wB[3]};
    gpush.wB1 = {wB[4], wB[5], wB[6], wB[7]};

    for (std::size_t m = 0; m < kGlareMipCount; ++m) {
      const auto ext = kGlareMipExtents[m];
      // Horizontal
      fullscreen(glare_h_rt_[m], pipe_glare_blur_);
      cmd.bind_texture(0, glare_mip_rt_[m].color(), linear_clamp_sampler_);
      gpush.offset_lod = {1.0F / static_cast<float>(ext.width), 0.0F, 0.0F, 1.0F};
      cmd.push_constants(gpush);
      cmd.draw(3);
      cmd.end_pass();

      // Vertical
      fullscreen(glare_v_rt_[m], pipe_glare_blur_);
      cmd.bind_texture(0, glare_h_rt_[m].color(), linear_clamp_sampler_);
      gpush.offset_lod = {0.0F, 1.0F / static_cast<float>(ext.height), 0.0F, 1.0F};
      cmd.push_constants(gpush);
      cmd.draw(3);
      cmd.end_pass();
    }

    // 4d. Clear glare_acc_rt_ and additively accumulate all 6 blurred mips (AccGlare)
    {
      const auto weights = compute_firmware_glare_weights(scene.glare_level, scene.glare_sum_pow);
      fullscreen(glare_acc_rt_, pipe_glare_acc_);
      for (std::size_t m = 0; m < kGlareMipCount; ++m) {
        cmd.bind_texture(0, glare_v_rt_[m].color(), linear_clamp_sampler_);
        const GlareAccPush apush{.params = {weights[m], 0.0F, 0.0F, 0.0F}};
        cmd.push_constants(apush);
        cmd.draw(3);
      }
      cmd.end_pass();
    }
  }
}

void FirmwareWaveRenderer::render(auroreengine::rhi::CommandList &cmd,
                                  const FirmwareWaveRenderInput &input) {
  if (!ready_ || !composite_rt_ || extent_.width == 0 || extent_.height == 0) {
    return;
  }
  cmd.set_viewport_scissor(extent_);

  // 1. ToneApplyDisplay: composite scene + glare + dither -> backgroundRenderPass
  cmd.bind_pipeline(pipe_present_);
  cmd.bind_texture(0, composite_rt_.color(), linear_clamp_sampler_);
  cmd.bind_texture(1, glare_acc_rt_.color(), linear_clamp_sampler_);
  const PresentPush ppush{
      .glare_params = {
          1.0F,
          input.boot_active ? 1.0F : 0.0F,
          input.boot_exposure_top,
          input.boot_exposure_bottom,
      },
      .corner_glow = input.corner_glow,
      .corner_geom = input.corner_geom,
  };
  cmd.push_constants(ppush);
  cmd.draw(3);

  // 2. Two-pass additive particles: Pass 1 (particles_quads) + Pass 2 (particles_second)
  const std::uint32_t pcount = sim_.active_particle_count();
  const float effective_particle_gain = input.particle_gain * last_particle_alpha_;
  if (input.particles_enabled && effective_particle_gain > 0.001F && pcount > 0) {
    const auto &parts = sim_.particles();
    cmd.bind_pipeline(pipe_particles_);
    cmd.bind_vertex_data(0, parts.data(), sizeof(FirmwareParticleInstance) * pcount);
    cmd.bind_uniform_data(1, particle_ubo_);
    cmd.bind_texture(2, iridescent_tex_.texture.ref(), linear_repeat_sampler_);

    // Pass 1: Bokeh discs (Event 643)
    const ParticlePush p1{.pass_override = {0.0F, effective_particle_gain, 0.0F, 0.0F}};
    cmd.push_constants(p1);
    cmd.draw(6, pcount);

    // Pass 2: Specular glare halos (Event 649)
    const ParticlePush p2{.pass_override = {1.0F, effective_particle_gain, 0.0F, 0.0F}};
    cmd.push_constants(p2);
    cmd.draw(6, pcount);
  }
}

} // namespace openxmb::xmb
