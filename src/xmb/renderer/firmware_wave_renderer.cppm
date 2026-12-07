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
#include <stdexcept>
#include <tuple>
#include <vector>

#include "openxmb/xmb/firmware_wave.hpp"

export module openxmb.xmb.firmware_wave_renderer;

import auroreengine;
import vulkan_hpp;
import vma;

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
  FirmwareWaveRenderer(vk::Device device, vma::Allocator allocator,
                       vk::Extent2D framebuffer_extent);
  ~FirmwareWaveRenderer() = default;

  void preload(const std::vector<vk::RenderPass> &present_render_passes,
               vk::SampleCountFlagBits sample_count,
               vk::PipelineCache pipeline_cache = {});

  void prepare(int image_count, vk::Extent2D framebuffer_extent);

  // Records all offscreen passes (64x32 background, full-res R16F ribbon,
  // full-res RGBA8 composite, 6-mip HDR glare pyramid + separable 15-tap RGB
  // Gaussian + additive AccGlare). Call BEFORE beginning backgroundRenderPass.
  void prerender(vk::CommandBuffer cmd, int frame_index,
                 const FirmwareWaveRenderInput &input);

  // Draws ToneApplyDisplay (scene + glare + dither) and both additive particle
  // passes (particles_quads + particles_second) INSIDE backgroundRenderPass.
  void render(vk::CommandBuffer cmd, int frame_index,
              vk::RenderPass render_pass,
              const FirmwareWaveRenderInput &input);

  [[nodiscard]] bool ready() const noexcept { return ready_; }

  void reset_simulation() noexcept { sim_.reset(); }

  void inject_ui_wind(float dir_x, float dir_y, float strength = 1.0F) noexcept {
    sim_.inject_ui_wind(dir_x, dir_y, strength);
  }

private:
  struct OffscreenImage {
    vma::UniqueImage image;
    vma::UniqueAllocation allocation;
    vk::UniqueImageView view;
    vk::UniqueFramebuffer framebuffer;
    vk::Extent2D extent{};
    vk::ImageLayout layout{vk::ImageLayout::eUndefined};
  };

  struct StagingTexture {
    vma::UniqueImage image;
    vma::UniqueAllocation allocation;
    vk::UniqueImageView view;
    vma::UniqueBuffer staging_buf;
    vma::UniqueAllocation staging_alloc;
    vk::Extent2D extent{};
    vk::Format format{vk::Format::eUndefined};
    vk::ImageLayout layout{vk::ImageLayout::eUndefined};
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

  struct FrameBuffers {
    vma::UniqueBuffer ribbon_vb;
    vma::UniqueAllocation ribbon_alloc;
    vma::UniqueBuffer particle_sb;
    vma::UniqueAllocation particle_alloc;
    vma::UniqueBuffer particle_ubo;
    vma::UniqueAllocation particle_ubo_alloc;
    vk::DescriptorSet ribbon_set;
    vk::DescriptorSet particle_set;
  };

  static constexpr std::size_t kGlareMipCount = 6;
  static constexpr std::array<vk::Extent2D, kGlareMipCount> kGlareMipExtents{{
      {128, 64}, {64, 32}, {32, 16}, {16, 8}, {8, 4}, {4, 2},
  }};

  void create_offscreen_render_passes();
  void create_offscreen_pipelines(vk::PipelineCache cache);
  void create_static_resources();
  void create_screen_sized_targets(vk::Extent2D extent);
  void create_glare_targets();
  void create_static_descriptor_sets();
  void update_month_palettes_if_needed(int month_curr, int month_next);
  void flush_dirty_textures(vk::CommandBuffer cmd);

  OffscreenImage create_offscreen_target(vk::Extent2D extent, vk::Format format,
                                         vk::RenderPass rp);
  StagingTexture create_staging_texture(vk::Extent2D extent, vk::Format format,
                                        std::size_t bytes_per_pixel);
  void transition_image(vk::CommandBuffer cmd, vk::Image img,
                        vk::ImageLayout &current_layout,
                        vk::ImageLayout new_layout);

  vk::Device device_;
  vma::Allocator allocator_;
  vk::Extent2D extent_;
  vk::PipelineCache pipeline_cache_{};
  bool ready_{false};

  // Samplers
  vk::UniqueSampler linear_clamp_sampler_;
  vk::UniqueSampler linear_repeat_sampler_;

  // Offscreen render passes
  vk::UniqueRenderPass rp_bg_;          // 64x32 RGBA16F (clear->shader read)
  vk::UniqueRenderPass rp_ribbon_;      // full-res R16F (clear->shader read)
  vk::UniqueRenderPass rp_composite_;   // full-res RGBA8 (clear->shader read)
  vk::UniqueRenderPass rp_glare_clear_; // RGBA16F (clear->shader read)
  vk::UniqueRenderPass rp_glare_load_;  // RGBA16F (load->shader read, for additive AccGlare)

  // Descriptor set layouts & pipeline layouts
  vk::UniqueDescriptorSetLayout dsl_bg_;          // 4 combined samplers
  vk::UniqueDescriptorSetLayout dsl_ribbon_;      // 1 SSBO
  vk::UniqueDescriptorSetLayout dsl_composite_;   // 2 combined samplers
  vk::UniqueDescriptorSetLayout dsl_single_tex_;  // 1 combined sampler
  vk::UniqueDescriptorSetLayout dsl_particles_;   // 1 SSBO + 1 UBO + 1 sampler

  vk::UniquePipelineLayout pl_bg_;
  vk::UniquePipelineLayout pl_ribbon_;
  vk::UniquePipelineLayout pl_composite_;
  vk::UniquePipelineLayout pl_glare_pre_;
  vk::UniquePipelineLayout pl_glare_blur_;
  vk::UniquePipelineLayout pl_glare_acc_;
  vk::UniquePipelineLayout pl_present_;
  vk::UniquePipelineLayout pl_particles_;

  // Pipelines
  vk::UniquePipeline pipe_bg_;
  vk::UniquePipeline pipe_ribbon_;
  vk::UniquePipeline pipe_composite_;
  vk::UniquePipeline pipe_glare_pre_;
  vk::UniquePipeline pipe_glare_blur_;
  vk::UniquePipeline pipe_glare_acc_;
  auroreengine::UniquePipelineMap present_pipelines_;
  auroreengine::UniquePipelineMap particle_pipelines_;

  // Static index buffer (35,306 uint32 indices)
  vma::UniqueBuffer ribbon_ib_;
  vma::UniqueAllocation ribbon_ib_alloc_;

  // Palette textures (4 active 64x32 RGBA16F) + 128x128 procedural iridescent texture
  std::array<StagingTexture, 4> palette_tex_{}; // day1, day2, night1, night2
  StagingTexture iridescent_tex_{};
  int uploaded_month_curr_{-1};
  int uploaded_month_next_{-1};

  // Offscreen render targets
  OffscreenImage bg_rt_{};        // 64x32 RGBA16F
  OffscreenImage ribbon_rt_{};    // full-res R16F
  OffscreenImage composite_rt_{}; // full-res RGBA8_UNORM
  OffscreenImage glare_pre_rt_{}; // 128x540 RGBA16F
  std::array<OffscreenImage, kGlareMipCount> glare_mip_rt_{};
  std::array<OffscreenImage, kGlareMipCount> glare_h_rt_{};
  std::array<OffscreenImage, kGlareMipCount> glare_v_rt_{};
  OffscreenImage glare_acc_rt_{}; // 128x64 RGBA16F

  // Descriptor pools & sets
  vk::UniqueDescriptorPool static_pool_;
  vk::UniqueDescriptorPool frame_pool_;
  vk::DescriptorSet ds_bg_;
  vk::DescriptorSet ds_composite_;
  vk::DescriptorSet ds_present_;
  vk::DescriptorSet ds_glare_pre_src_;
  vk::DescriptorSet ds_glare_down0_;
  std::array<vk::DescriptorSet, kGlareMipCount> ds_glare_mip_{};
  std::array<vk::DescriptorSet, kGlareMipCount> ds_glare_h_{};
  std::array<vk::DescriptorSet, kGlareMipCount> ds_glare_v_{};

  std::vector<FrameBuffers> frames_;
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

vk::UniqueRenderPass make_color_rp(vk::Device device, vk::Format format,
                                   vk::AttachmentLoadOp load_op) {
  const vk::ImageLayout init_layout = (load_op == vk::AttachmentLoadOp::eLoad)
                                          ? vk::ImageLayout::eColorAttachmentOptimal
                                          : vk::ImageLayout::eUndefined;
  const vk::AttachmentDescription att(
      {}, format, vk::SampleCountFlagBits::e1, load_op,
      vk::AttachmentStoreOp::eStore, vk::AttachmentLoadOp::eDontCare,
      vk::AttachmentStoreOp::eDontCare, init_layout,
      vk::ImageLayout::eShaderReadOnlyOptimal);
  const vk::AttachmentReference ref(0, vk::ImageLayout::eColorAttachmentOptimal);
  const vk::SubpassDescription subpass({}, vk::PipelineBindPoint::eGraphics, {}, ref);
  const std::array deps{
      vk::SubpassDependency(
          vk::SubpassExternal, 0,
          vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eColorAttachmentOutput,
          vk::PipelineStageFlagBits::eColorAttachmentOutput,
          vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eColorAttachmentWrite,
          vk::AccessFlagBits::eColorAttachmentWrite),
      vk::SubpassDependency(
          0, vk::SubpassExternal,
          vk::PipelineStageFlagBits::eColorAttachmentOutput,
          vk::PipelineStageFlagBits::eFragmentShader,
          vk::AccessFlagBits::eColorAttachmentWrite,
          vk::AccessFlagBits::eShaderRead),
  };
  return device.createRenderPassUnique(
      vk::RenderPassCreateInfo({}, att, subpass, deps));
}

vk::UniquePipeline make_fullscreen_pipe(
    vk::Device device, vk::PipelineCache cache, vk::PipelineLayout layout,
    vk::RenderPass rp, vk::ShaderModule vs, vk::ShaderModule fs,
    bool additive) {
  const std::array stages{
      vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, vs, "main"),
      vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, fs, "main"),
  };
  const vk::PipelineVertexInputStateCreateInfo vi{};
  const vk::PipelineInputAssemblyStateCreateInfo ia({}, vk::PrimitiveTopology::eTriangleList);
  const vk::Viewport vp{};
  const vk::Rect2D sc{};
  const vk::PipelineViewportStateCreateInfo vps({}, vp, sc);
  const vk::PipelineRasterizationStateCreateInfo rs(
      {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
      vk::FrontFace::eCounterClockwise, false, 0.0F, 0.0F, 0.0F, 1.0F);
  const vk::PipelineMultisampleStateCreateInfo ms({}, vk::SampleCountFlagBits::e1);
  const vk::PipelineDepthStencilStateCreateInfo ds({}, false, false);
  vk::PipelineColorBlendAttachmentState att{};
  att.blendEnable = additive;
  att.srcColorBlendFactor = vk::BlendFactor::eOne;
  att.dstColorBlendFactor = vk::BlendFactor::eOne;
  att.colorBlendOp = vk::BlendOp::eAdd;
  att.srcAlphaBlendFactor = vk::BlendFactor::eOne;
  att.dstAlphaBlendFactor = vk::BlendFactor::eOne;
  att.alphaBlendOp = vk::BlendOp::eAdd;
  att.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                       vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
  const vk::PipelineColorBlendStateCreateInfo cb({}, false, vk::LogicOp::eClear, att);
  const std::array dyn{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
  const vk::PipelineDynamicStateCreateInfo dyns({}, dyn);
  const vk::GraphicsPipelineCreateInfo info(
      {}, stages, &vi, &ia, nullptr, &vps, &rs, &ms, &ds, &cb, &dyns, layout, rp, 0);
  auto res = device.createGraphicsPipelineUnique(cache, info);
  return std::move(res.value);
}

} // namespace

FirmwareWaveRenderer::FirmwareWaveRenderer(vk::Device device,
                                           vma::Allocator allocator,
                                           vk::Extent2D framebuffer_extent)
    : device_(device), allocator_(allocator), extent_(framebuffer_extent) {}

void FirmwareWaveRenderer::preload(
    const std::vector<vk::RenderPass> &present_render_passes,
    vk::SampleCountFlagBits sample_count, vk::PipelineCache pipeline_cache) {
  if (present_render_passes.empty()) {
    throw std::invalid_argument("FirmwareWaveRenderer requires a render pass");
  }
  pipeline_cache_ = pipeline_cache;

  // Samplers
  linear_clamp_sampler_ = device_.createSamplerUnique(vk::SamplerCreateInfo(
      {}, vk::Filter::eLinear, vk::Filter::eLinear, vk::SamplerMipmapMode::eNearest,
      vk::SamplerAddressMode::eClampToEdge, vk::SamplerAddressMode::eClampToEdge,
      vk::SamplerAddressMode::eClampToEdge));
  linear_repeat_sampler_ = device_.createSamplerUnique(vk::SamplerCreateInfo(
      {}, vk::Filter::eLinear, vk::Filter::eLinear, vk::SamplerMipmapMode::eNearest,
      vk::SamplerAddressMode::eRepeat, vk::SamplerAddressMode::eRepeat,
      vk::SamplerAddressMode::eRepeat));

  create_offscreen_render_passes();
  create_offscreen_pipelines(pipeline_cache);

  // Create present & particle pipelines for the host's backgroundRenderPass(es)
  {
    auto vs = auroreengine::createShader(device_, kFullscreenVertSpv);
    auto fs = auroreengine::createShader(device_, kPresentFragSpv);
    const std::array stages{
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, vs.get(), "main"),
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, fs.get(), "main"),
    };
    const vk::PipelineVertexInputStateCreateInfo vi{};
    const vk::PipelineInputAssemblyStateCreateInfo ia({}, vk::PrimitiveTopology::eTriangleList);
    const vk::Viewport vp{};
    const vk::Rect2D sc{};
    const vk::PipelineViewportStateCreateInfo vps({}, vp, sc);
    const vk::PipelineRasterizationStateCreateInfo rs(
        {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
        vk::FrontFace::eCounterClockwise, false, 0.0F, 0.0F, 0.0F, 1.0F);
    const vk::PipelineMultisampleStateCreateInfo ms({}, sample_count);
    const vk::PipelineDepthStencilStateCreateInfo ds({}, false, false);
    vk::PipelineColorBlendAttachmentState att{};
    att.blendEnable = false;
    att.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                         vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
    const vk::PipelineColorBlendStateCreateInfo cb({}, false, vk::LogicOp::eClear, att);
    const std::array dyn{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dyns({}, dyn);
    const vk::GraphicsPipelineCreateInfo info(
        {}, stages, &vi, &ia, nullptr, &vps, &rs, &ms, &ds, &cb, &dyns, pl_present_.get(), {});
    present_pipelines_ = auroreengine::createPipelines(
        device_, pipeline_cache, info, present_render_passes, "Firmware Wave Present");
  }
  {
    auto vs = auroreengine::createShader(device_, kParticlesVertSpv);
    auto fs = auroreengine::createShader(device_, kParticlesFragSpv);
    const std::array stages{
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, vs.get(), "main"),
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, fs.get(), "main"),
    };
    const vk::PipelineVertexInputStateCreateInfo vi{};
    const vk::PipelineInputAssemblyStateCreateInfo ia({}, vk::PrimitiveTopology::eTriangleList);
    const vk::Viewport vp{};
    const vk::Rect2D sc{};
    const vk::PipelineViewportStateCreateInfo vps({}, vp, sc);
    const vk::PipelineRasterizationStateCreateInfo rs(
        {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
        vk::FrontFace::eCounterClockwise, false, 0.0F, 0.0F, 0.0F, 1.0F);
    const vk::PipelineMultisampleStateCreateInfo ms({}, sample_count);
    const vk::PipelineDepthStencilStateCreateInfo ds({}, false, false);
    vk::PipelineColorBlendAttachmentState att{};
    att.blendEnable = true;
    att.srcColorBlendFactor = vk::BlendFactor::eOne;
    att.dstColorBlendFactor = vk::BlendFactor::eOne;
    att.colorBlendOp = vk::BlendOp::eAdd;
    att.srcAlphaBlendFactor = vk::BlendFactor::eOne;
    att.dstAlphaBlendFactor = vk::BlendFactor::eOne;
    att.alphaBlendOp = vk::BlendOp::eAdd;
    att.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                         vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
    const vk::PipelineColorBlendStateCreateInfo cb({}, false, vk::LogicOp::eClear, att);
    const std::array dyn{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dyns({}, dyn);
    const vk::GraphicsPipelineCreateInfo info(
        {}, stages, &vi, &ia, nullptr, &vps, &rs, &ms, &ds, &cb, &dyns, pl_particles_.get(), {});
    particle_pipelines_ = auroreengine::createPipelines(
        device_, pipeline_cache, info, present_render_passes, "Firmware Wave Particles");
  }

  create_static_resources();
  create_glare_targets();
  if (extent_.width > 0 && extent_.height > 0) {
    create_screen_sized_targets(extent_);
    create_static_descriptor_sets();
  }
  ready_ = true;
}

void FirmwareWaveRenderer::create_offscreen_render_passes() {
  rp_bg_ = make_color_rp(device_, vk::Format::eR16G16B16A16Sfloat, vk::AttachmentLoadOp::eClear);
  rp_ribbon_ = make_color_rp(device_, vk::Format::eR16Sfloat, vk::AttachmentLoadOp::eClear);
  rp_composite_ = make_color_rp(device_, vk::Format::eR8G8B8A8Unorm, vk::AttachmentLoadOp::eClear);
  rp_glare_clear_ = make_color_rp(device_, vk::Format::eR16G16B16A16Sfloat, vk::AttachmentLoadOp::eClear);
  rp_glare_load_ = make_color_rp(device_, vk::Format::eR16G16B16A16Sfloat, vk::AttachmentLoadOp::eLoad);
}

void FirmwareWaveRenderer::create_offscreen_pipelines(vk::PipelineCache cache) {
  // Descriptor set layouts
  {
    const std::array b{
        vk::DescriptorSetLayoutBinding(0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
        vk::DescriptorSetLayoutBinding(1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
        vk::DescriptorSetLayoutBinding(2, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
        vk::DescriptorSetLayoutBinding(3, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
    };
    dsl_bg_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, b));
  }
  {
    const vk::DescriptorSetLayoutBinding b(0, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eVertex);
    dsl_ribbon_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, b));
  }
  {
    const std::array b{
        vk::DescriptorSetLayoutBinding(0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
        vk::DescriptorSetLayoutBinding(1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
    };
    dsl_composite_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, b));
  }
  {
    const vk::DescriptorSetLayoutBinding b(0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment);
    dsl_single_tex_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, b));
  }
  {
    const std::array b{
        vk::DescriptorSetLayoutBinding(0, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eVertex),
        vk::DescriptorSetLayoutBinding(1, vk::DescriptorType::eUniformBuffer, 1,
                                       vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment),
        vk::DescriptorSetLayoutBinding(2, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
    };
    dsl_particles_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, b));
  }

  // Pipeline layouts
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eFragment, 0, sizeof(BgPush));
    pl_bg_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_bg_.get(), r));
  }
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(RibbonPush));
    pl_ribbon_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_ribbon_.get(), r));
  }
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eFragment, 0, sizeof(CompositePush));
    pl_composite_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_composite_.get(), r));
  }
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eFragment, 0, sizeof(GlarePrePush));
    pl_glare_pre_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_single_tex_.get(), r));
  }
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eFragment, 0, sizeof(GlareBlurPush));
    pl_glare_blur_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_single_tex_.get(), r));
  }
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eFragment, 0, sizeof(GlareAccPush));
    pl_glare_acc_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_single_tex_.get(), r));
  }
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eFragment, 0, sizeof(PresentPush));
    pl_present_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_composite_.get(), r));
  }
  {
    const vk::PushConstantRange r(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(ParticlePush));
    pl_particles_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_particles_.get(), r));
  }

  // Shader modules & offscreen pipelines
  auto fs_vs = auroreengine::createShader(device_, kFullscreenVertSpv);
  auto bg_fs = auroreengine::createShader(device_, kBgFragSpv);
  auto comp_fs = auroreengine::createShader(device_, kCompositeFragSpv);
  auto gpre_fs = auroreengine::createShader(device_, kGlarePreFragSpv);
  auto gblur_fs = auroreengine::createShader(device_, kGlareBlurFragSpv);
  auto gacc_fs = auroreengine::createShader(device_, kGlareAccFragSpv);

  pipe_bg_ = make_fullscreen_pipe(device_, cache, pl_bg_.get(), rp_bg_.get(), fs_vs.get(), bg_fs.get(), false);
  pipe_composite_ = make_fullscreen_pipe(device_, cache, pl_composite_.get(), rp_composite_.get(), fs_vs.get(), comp_fs.get(), false);
  pipe_glare_pre_ = make_fullscreen_pipe(device_, cache, pl_glare_pre_.get(), rp_glare_clear_.get(), fs_vs.get(), gpre_fs.get(), false);
  pipe_glare_blur_ = make_fullscreen_pipe(device_, cache, pl_glare_blur_.get(), rp_glare_clear_.get(), fs_vs.get(), gblur_fs.get(), false);
  pipe_glare_acc_ = make_fullscreen_pipe(device_, cache, pl_glare_acc_.get(), rp_glare_clear_.get(), fs_vs.get(), gacc_fs.get(), true);

  // Ribbon pipeline: TriangleStrip + primitiveRestartEnable + additive ONE+ONE + cull NONE
  {
    auto rib_vs = auroreengine::createShader(device_, kRibbonVertSpv);
    auto rib_fs = auroreengine::createShader(device_, kRibbonFragSpv);
    const std::array stages{
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, rib_vs.get(), "main"),
        vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, rib_fs.get(), "main"),
    };
    const vk::PipelineVertexInputStateCreateInfo vi{};
    const vk::PipelineInputAssemblyStateCreateInfo ia({}, vk::PrimitiveTopology::eTriangleStrip, true);
    const vk::Viewport vp{};
    const vk::Rect2D sc{};
    const vk::PipelineViewportStateCreateInfo vps({}, vp, sc);
    const vk::PipelineRasterizationStateCreateInfo rs(
        {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
        vk::FrontFace::eCounterClockwise, false, 0.0F, 0.0F, 0.0F, 1.0F);
    const vk::PipelineMultisampleStateCreateInfo ms({}, vk::SampleCountFlagBits::e1);
    const vk::PipelineDepthStencilStateCreateInfo ds({}, false, false);
    vk::PipelineColorBlendAttachmentState att{};
    att.blendEnable = true;
    att.srcColorBlendFactor = vk::BlendFactor::eOne;
    att.dstColorBlendFactor = vk::BlendFactor::eOne;
    att.colorBlendOp = vk::BlendOp::eAdd;
    att.srcAlphaBlendFactor = vk::BlendFactor::eOne;
    att.dstAlphaBlendFactor = vk::BlendFactor::eOne;
    att.alphaBlendOp = vk::BlendOp::eAdd;
    att.colorWriteMask = vk::ColorComponentFlagBits::eR;
    const vk::PipelineColorBlendStateCreateInfo cb({}, false, vk::LogicOp::eClear, att);
    const std::array dyn{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dyns({}, dyn);
    const vk::GraphicsPipelineCreateInfo info(
        {}, stages, &vi, &ia, nullptr, &vps, &rs, &ms, &ds, &cb, &dyns,
        pl_ribbon_.get(), rp_ribbon_.get(), 0);
    auto res = device_.createGraphicsPipelineUnique(cache, info);
    pipe_ribbon_ = std::move(res.value);
  }
}

FirmwareWaveRenderer::OffscreenImage FirmwareWaveRenderer::create_offscreen_target(
    vk::Extent2D extent, vk::Format format, vk::RenderPass rp) {
  OffscreenImage img{};
  img.extent = extent;
  const vk::ImageCreateInfo ici(
      {}, vk::ImageType::e2D, format, vk::Extent3D(extent.width, extent.height, 1),
      1, 1, vk::SampleCountFlagBits::e1, vk::ImageTiling::eOptimal,
      vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled);
  std::tie(img.image, img.allocation) = allocator_.createImageUnique(
      ici, vma::AllocationCreateInfo({}, vma::MemoryUsage::eGpuOnly));
  img.view = device_.createImageViewUnique(vk::ImageViewCreateInfo(
      {}, img.image.get(), vk::ImageViewType::e2D, format, {},
      vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1)));
  const vk::ImageView att = img.view.get();
  img.framebuffer = device_.createFramebufferUnique(
      vk::FramebufferCreateInfo({}, rp, att, extent.width, extent.height, 1));
  return img;
}

FirmwareWaveRenderer::StagingTexture FirmwareWaveRenderer::create_staging_texture(
    vk::Extent2D extent, vk::Format format, std::size_t bytes_per_pixel) {
  StagingTexture tex{};
  tex.extent = extent;
  tex.format = format;
  const vk::ImageCreateInfo ici(
      {}, vk::ImageType::e2D, format, vk::Extent3D(extent.width, extent.height, 1),
      1, 1, vk::SampleCountFlagBits::e1, vk::ImageTiling::eOptimal,
      vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled);
  std::tie(tex.image, tex.allocation) = allocator_.createImageUnique(
      ici, vma::AllocationCreateInfo({}, vma::MemoryUsage::eGpuOnly));
  tex.view = device_.createImageViewUnique(vk::ImageViewCreateInfo(
      {}, tex.image.get(), vk::ImageViewType::e2D, format, {},
      vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1)));
  const std::size_t byte_size = static_cast<std::size_t>(extent.width) * extent.height * bytes_per_pixel;
  std::tie(tex.staging_buf, tex.staging_alloc) = allocator_.createBufferUnique(
      vk::BufferCreateInfo({}, byte_size, vk::BufferUsageFlagBits::eTransferSrc),
      vma::AllocationCreateInfo({}, vma::MemoryUsage::eCpuToGpu));
  return tex;
}

void FirmwareWaveRenderer::create_static_resources() {
  // Static 35,306-index uint32 ribbon strip index buffer
  const auto indices = build_firmware_ribbon_indices();
  const std::size_t ib_bytes = indices.size() * sizeof(std::uint32_t);
  std::tie(ribbon_ib_, ribbon_ib_alloc_) = allocator_.createBufferUnique(
      vk::BufferCreateInfo({}, ib_bytes, vk::BufferUsageFlagBits::eIndexBuffer),
      vma::AllocationCreateInfo({}, vma::MemoryUsage::eCpuToGpu));
  allocator_.copyMemoryToAllocation(indices.data(), ribbon_ib_alloc_.get(), 0, ib_bytes);
  allocator_.flushAllocation(ribbon_ib_alloc_.get(), 0, ib_bytes);

  // 4 active 64x32 RGBA16F palette textures (day1, day2, night1, night2)
  for (auto &pt : palette_tex_) {
    pt = create_staging_texture({kFirmwarePaletteWidth, kFirmwarePaletteHeight},
                                vk::Format::eR16G16B16A16Sfloat, 8);
  }
  uploaded_month_curr_ = -1;
  uploaded_month_next_ = -1;

  // 128x128 RGBA8 procedural pastel iridescent texture
  iridescent_tex_ = create_staging_texture({128, 128}, vk::Format::eR8G8B8A8Unorm, 4);
  std::vector<std::uint8_t> iri_bytes;
  generate_iridescent_128x128(iri_bytes);
  allocator_.copyMemoryToAllocation(iri_bytes.data(), iridescent_tex_.staging_alloc.get(),
                                    0, iri_bytes.size());
  allocator_.flushAllocation(iridescent_tex_.staging_alloc.get(), 0, iri_bytes.size());
  iridescent_tex_.dirty = true;
}

void FirmwareWaveRenderer::create_glare_targets() {
  bg_rt_ = create_offscreen_target({64, 32}, vk::Format::eR16G16B16A16Sfloat, rp_bg_.get());
  glare_pre_rt_ = create_offscreen_target({128, 540}, vk::Format::eR16G16B16A16Sfloat, rp_glare_clear_.get());
  for (std::size_t m = 0; m < kGlareMipCount; ++m) {
    glare_mip_rt_[m] = create_offscreen_target(kGlareMipExtents[m], vk::Format::eR16G16B16A16Sfloat, rp_glare_clear_.get());
    glare_h_rt_[m] = create_offscreen_target(kGlareMipExtents[m], vk::Format::eR16G16B16A16Sfloat, rp_glare_clear_.get());
    glare_v_rt_[m] = create_offscreen_target(kGlareMipExtents[m], vk::Format::eR16G16B16A16Sfloat, rp_glare_clear_.get());
  }
  glare_acc_rt_ = create_offscreen_target({128, 64}, vk::Format::eR16G16B16A16Sfloat, rp_glare_clear_.get());
}

void FirmwareWaveRenderer::create_screen_sized_targets(vk::Extent2D extent) {
  extent_ = extent;
  ribbon_rt_ = create_offscreen_target(extent, vk::Format::eR16Sfloat, rp_ribbon_.get());
  composite_rt_ = create_offscreen_target(extent, vk::Format::eR8G8B8A8Unorm, rp_composite_.get());
}

void FirmwareWaveRenderer::create_static_descriptor_sets() {
  static_pool_.reset();
  // Sets needed: ds_bg (4), ds_composite (2), ds_present (2), ds_glare_pre_src (1),
  // ds_glare_down0 (1), ds_glare_mip[6] (6), ds_glare_h[6] (6), ds_glare_v[6] (6) -> 23 sets, 28 samplers
  const vk::DescriptorPoolSize pool_size(vk::DescriptorType::eCombinedImageSampler, 32);
  static_pool_ = device_.createDescriptorPoolUnique(
      vk::DescriptorPoolCreateInfo({}, 26, pool_size));

  std::vector<vk::DescriptorSetLayout> layouts;
  layouts.push_back(dsl_bg_.get());         // 0: bg
  layouts.push_back(dsl_composite_.get());  // 1: composite
  layouts.push_back(dsl_composite_.get());  // 2: present
  layouts.push_back(dsl_single_tex_.get()); // 3: glare_pre_src (composite_rt)
  layouts.push_back(dsl_single_tex_.get()); // 4: glare_down0 (glare_pre_rt)
  for (std::size_t m = 0; m < kGlareMipCount; ++m) layouts.push_back(dsl_single_tex_.get()); // 5..10
  for (std::size_t m = 0; m < kGlareMipCount; ++m) layouts.push_back(dsl_single_tex_.get()); // 11..16
  for (std::size_t m = 0; m < kGlareMipCount; ++m) layouts.push_back(dsl_single_tex_.get()); // 17..22

  const auto sets = device_.allocateDescriptorSets(
      vk::DescriptorSetAllocateInfo(static_pool_.get(), layouts));
  ds_bg_ = sets[0];
  ds_composite_ = sets[1];
  ds_present_ = sets[2];
  ds_glare_pre_src_ = sets[3];
  ds_glare_down0_ = sets[4];
  for (std::size_t m = 0; m < kGlareMipCount; ++m) {
    ds_glare_mip_[m] = sets[5 + m];
    ds_glare_h_[m] = sets[11 + m];
    ds_glare_v_[m] = sets[17 + m];
  }

  std::vector<vk::DescriptorImageInfo> infos;
  infos.reserve(32);
  std::vector<vk::WriteDescriptorSet> writes;
  writes.reserve(32);

  auto add_img = [&](vk::DescriptorSet set, std::uint32_t binding, vk::ImageView view) {
    infos.emplace_back(linear_clamp_sampler_.get(), view, vk::ImageLayout::eShaderReadOnlyOptimal);
    writes.emplace_back(set, binding, 0, vk::DescriptorType::eCombinedImageSampler, infos.back());
  };

  for (std::uint32_t i = 0; i < 4; ++i) {
    add_img(ds_bg_, i, palette_tex_[i].view.get());
  }
  add_img(ds_composite_, 0, ribbon_rt_.view.get());
  add_img(ds_composite_, 1, bg_rt_.view.get());
  add_img(ds_present_, 0, composite_rt_.view.get());
  add_img(ds_present_, 1, glare_acc_rt_.view.get());
  add_img(ds_glare_pre_src_, 0, composite_rt_.view.get());
  add_img(ds_glare_down0_, 0, glare_pre_rt_.view.get());
  for (std::size_t m = 0; m < kGlareMipCount; ++m) {
    add_img(ds_glare_mip_[m], 0, glare_mip_rt_[m].view.get());
    add_img(ds_glare_h_[m], 0, glare_h_rt_[m].view.get());
    add_img(ds_glare_v_[m], 0, glare_v_rt_[m].view.get());
  }

  device_.updateDescriptorSets(writes, {});
}

void FirmwareWaveRenderer::prepare(int image_count, vk::Extent2D framebuffer_extent) {
  if (!ready_ || image_count <= 0) {
    return;
  }
  if (framebuffer_extent.width > 0 && framebuffer_extent.height > 0 &&
      (framebuffer_extent.width != extent_.width ||
       framebuffer_extent.height != extent_.height || !ribbon_rt_.image)) {
    create_screen_sized_targets(framebuffer_extent);
    create_static_descriptor_sets();
  }

  frames_.clear();
  frame_pool_.reset();

  const auto count = static_cast<std::uint32_t>(image_count);
  const std::array pool_sizes{
      vk::DescriptorPoolSize(vk::DescriptorType::eStorageBuffer, count * 2),
      vk::DescriptorPoolSize(vk::DescriptorType::eUniformBuffer, count),
      vk::DescriptorPoolSize(vk::DescriptorType::eCombinedImageSampler, count),
  };
  frame_pool_ = device_.createDescriptorPoolUnique(
      vk::DescriptorPoolCreateInfo({}, count * 2, pool_sizes));

  std::vector<vk::DescriptorSetLayout> layouts;
  layouts.reserve(count * 2);
  for (std::uint32_t i = 0; i < count; ++i) {
    layouts.push_back(dsl_ribbon_.get());
    layouts.push_back(dsl_particles_.get());
  }
  const auto sets = device_.allocateDescriptorSets(
      vk::DescriptorSetAllocateInfo(frame_pool_.get(), layouts));

  frames_.resize(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    auto &f = frames_[i];
    f.ribbon_set = sets[i * 2 + 0];
    f.particle_set = sets[i * 2 + 1];

    const std::size_t vb_bytes = sizeof(FirmwareRibbonVertex) * kFirmwareRibbonVertexCount;
    std::tie(f.ribbon_vb, f.ribbon_alloc) = allocator_.createBufferUnique(
        vk::BufferCreateInfo({}, vb_bytes, vk::BufferUsageFlagBits::eStorageBuffer),
        vma::AllocationCreateInfo({}, vma::MemoryUsage::eCpuToGpu));

    const std::size_t pb_bytes = sizeof(FirmwareParticleInstance) * kFirmwareMaxParticles;
    std::tie(f.particle_sb, f.particle_alloc) = allocator_.createBufferUnique(
        vk::BufferCreateInfo({}, pb_bytes, vk::BufferUsageFlagBits::eStorageBuffer),
        vma::AllocationCreateInfo({}, vma::MemoryUsage::eCpuToGpu));

    std::tie(f.particle_ubo, f.particle_ubo_alloc) = allocator_.createBufferUnique(
        vk::BufferCreateInfo({}, sizeof(ParticleUbo), vk::BufferUsageFlagBits::eUniformBuffer),
        vma::AllocationCreateInfo({}, vma::MemoryUsage::eCpuToGpu));

    const vk::DescriptorBufferInfo rib_bi(f.ribbon_vb.get(), 0, vb_bytes);
    const vk::DescriptorBufferInfo part_bi(f.particle_sb.get(), 0, pb_bytes);
    const vk::DescriptorBufferInfo ubo_bi(f.particle_ubo.get(), 0, sizeof(ParticleUbo));
    const vk::DescriptorImageInfo iri_ii(linear_repeat_sampler_.get(), iridescent_tex_.view.get(),
                                         vk::ImageLayout::eShaderReadOnlyOptimal);
    const std::array writes{
        vk::WriteDescriptorSet(f.ribbon_set, 0, 0, vk::DescriptorType::eStorageBuffer, {}, rib_bi),
        vk::WriteDescriptorSet(f.particle_set, 0, 0, vk::DescriptorType::eStorageBuffer, {}, part_bi),
        vk::WriteDescriptorSet(f.particle_set, 1, 0, vk::DescriptorType::eUniformBuffer, {}, ubo_bi),
        vk::WriteDescriptorSet(f.particle_set, 2, 0, vk::DescriptorType::eCombinedImageSampler, iri_ii),
    };
    device_.updateDescriptorSets(writes, {});
  }
}

void FirmwareWaveRenderer::transition_image(vk::CommandBuffer cmd, vk::Image img,
                                            vk::ImageLayout &current_layout,
                                            vk::ImageLayout new_layout) {
  if (current_layout == new_layout) {
    return;
  }
  vk::PipelineStageFlags src_stage = vk::PipelineStageFlagBits::eTopOfPipe;
  vk::PipelineStageFlags dst_stage = vk::PipelineStageFlagBits::eTransfer;
  vk::AccessFlags src_access{};
  vk::AccessFlags dst_access{};

  if (current_layout == vk::ImageLayout::eShaderReadOnlyOptimal) {
    src_stage = vk::PipelineStageFlagBits::eFragmentShader;
    src_access = vk::AccessFlagBits::eShaderRead;
  } else if (current_layout == vk::ImageLayout::eTransferDstOptimal) {
    src_stage = vk::PipelineStageFlagBits::eTransfer;
    src_access = vk::AccessFlagBits::eTransferWrite;
  } else if (current_layout == vk::ImageLayout::eColorAttachmentOptimal) {
    src_stage = vk::PipelineStageFlagBits::eColorAttachmentOutput;
    src_access = vk::AccessFlagBits::eColorAttachmentWrite;
  }

  if (new_layout == vk::ImageLayout::eTransferDstOptimal) {
    dst_stage = vk::PipelineStageFlagBits::eTransfer;
    dst_access = vk::AccessFlagBits::eTransferWrite;
  } else if (new_layout == vk::ImageLayout::eShaderReadOnlyOptimal) {
    dst_stage = vk::PipelineStageFlagBits::eFragmentShader;
    dst_access = vk::AccessFlagBits::eShaderRead;
  } else if (new_layout == vk::ImageLayout::eColorAttachmentOptimal) {
    dst_stage = vk::PipelineStageFlagBits::eColorAttachmentOutput;
    dst_access = vk::AccessFlagBits::eColorAttachmentWrite;
  }

  const vk::ImageMemoryBarrier barrier(
      src_access, dst_access, current_layout, new_layout,
      vk::QueueFamilyIgnored, vk::QueueFamilyIgnored, img,
      vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
  cmd.pipelineBarrier(src_stage, dst_stage, {}, {}, {}, barrier);
  current_layout = new_layout;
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
    allocator_.copyMemoryToAllocation(rgba_f16.data(), palette_tex_[i].staging_alloc.get(), 0, bytes);
    allocator_.flushAllocation(palette_tex_[i].staging_alloc.get(), 0, bytes);
    palette_tex_[i].dirty = true;
  }
  uploaded_month_curr_ = month_curr;
  uploaded_month_next_ = month_next;
}

void FirmwareWaveRenderer::flush_dirty_textures(vk::CommandBuffer cmd) {
  auto upload_one = [&](StagingTexture &t) {
    if (!t.dirty) return;
    transition_image(cmd, t.image.get(), t.layout, vk::ImageLayout::eTransferDstOptimal);
    const vk::BufferImageCopy region(
        0, 0, 0, vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor, 0, 0, 1),
        {0, 0, 0}, vk::Extent3D(t.extent.width, t.extent.height, 1));
    cmd.copyBufferToImage(t.staging_buf.get(), t.image.get(),
                          vk::ImageLayout::eTransferDstOptimal, region);
    transition_image(cmd, t.image.get(), t.layout, vk::ImageLayout::eShaderReadOnlyOptimal);
    t.dirty = false;
  };
  for (auto &pt : palette_tex_) {
    upload_one(pt);
  }
  upload_one(iridescent_tex_);
}

void FirmwareWaveRenderer::prerender(vk::CommandBuffer cmd, int frame_index,
                                     const FirmwareWaveRenderInput &input) {
  if (!ready_ || frames_.empty() || frame_index < 0 ||
      extent_.width == 0 || extent_.height == 0) {
    return;
  }
  auto &f = frames_[static_cast<std::size_t>(frame_index) % frames_.size()];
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

  // 2. Step deterministic ribbon/FFD + particle simulation and upload to frame SSBOs
  sim_.update(input.wave_seconds, scene, aspect, input.particles_enabled);
  {
    const auto &verts = sim_.ribbon_vertices();
    const std::size_t vb_bytes = sizeof(FirmwareRibbonVertex) * verts.size();
    allocator_.copyMemoryToAllocation(verts.data(), f.ribbon_alloc.get(), 0, vb_bytes);
    allocator_.flushAllocation(f.ribbon_alloc.get(), 0, vb_bytes);
  }
  if (input.particles_enabled) {
    const auto &parts = sim_.particles();
    const std::size_t pb_bytes = sizeof(FirmwareParticleInstance) * parts.size();
    allocator_.copyMemoryToAllocation(parts.data(), f.particle_alloc.get(), 0, pb_bytes);
    allocator_.flushAllocation(f.particle_alloc.get(), 0, pb_bytes);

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
    allocator_.copyMemoryToAllocation(&ubo, f.particle_ubo_alloc.get(), 0, sizeof(ubo));
    allocator_.flushAllocation(f.particle_ubo_alloc.get(), 0, sizeof(ubo));
  }

  auto set_vp = [&](vk::Extent2D ext) {
    cmd.setViewport(0, vk::Viewport(0.0F, 0.0F, static_cast<float>(ext.width),
                                    static_cast<float>(ext.height), 0.0F, 1.0F));
    cmd.setScissor(0, vk::Rect2D({0, 0}, ext));
  };
  const vk::ClearValue clear_zero(std::array<float, 4>{0.0F, 0.0F, 0.0F, 0.0F});

  // 3. Pass 1: 64x32 RGBA16F Background (back_colours0)
  {
    cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_bg_.get(), bg_rt_.framebuffer.get(),
                                                vk::Rect2D({0, 0}, bg_rt_.extent), 1, &clear_zero),
                        vk::SubpassContents::eInline);
    set_vp(bg_rt_.extent);
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_bg_.get());
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_bg_.get(), 0, ds_bg_, {});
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
    cmd.pushConstants(pl_bg_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(push), &push);
    cmd.draw(3, 1, 0, 0);
    cmd.endRenderPass();
  }

  // 4. Pass 2: Full-res R16F Additive Ribbon (lines1)
  {
    cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_ribbon_.get(), ribbon_rt_.framebuffer.get(),
                                                vk::Rect2D({0, 0}, ribbon_rt_.extent), 1, &clear_zero),
                        vk::SubpassContents::eInline);
    if (input.waves_enabled && input.ribbon_gain > 0.001F) {
      set_vp(ribbon_rt_.extent);
      cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_ribbon_.get());
      cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_ribbon_.get(), 0, f.ribbon_set, {});
      const RibbonPush push{
          .line_params = {scene.mipmap_bias, scene.brightness, scene.fresnel, scene.thinness},
          .extra = {scene.spacing, input.ribbon_gain, scene.falloff, input.sheet_shading ? 1.0F : 0.0F},
      };
      cmd.pushConstants(pl_ribbon_.get(),
                        vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                        0, sizeof(push), &push);
      cmd.bindIndexBuffer(ribbon_ib_.get(), 0, vk::IndexType::eUint32);
      cmd.drawIndexed(kFirmwareRibbonIndexCount, 1, 0, 0, 0);
    }
    cmd.endRenderPass();
  }

  // 5. Pass 3: Full-res RGBA8 Composite + Extended Reinhard Pre-Expose (LinesController)
  const float white_sqr_rcp = 1.0F / std::max(scene.white_level * scene.white_level, 1e-4F);
  {
    cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_composite_.get(), composite_rt_.framebuffer.get(),
                                                vk::Rect2D({0, 0}, composite_rt_.extent), 1, &clear_zero),
                        vk::SubpassContents::eInline);
    set_vp(composite_rt_.extent);
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_composite_.get());
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_composite_.get(), 0, ds_composite_, {});
    const CompositePush push{
        .colour1 = {scene.bg_colour1[0], scene.bg_colour1[1], scene.bg_colour1[2], 1.0F},
        .colour2 = {scene.bg_colour2[0], scene.bg_colour2[1], scene.bg_colour2[2], 1.0F},
        .colour3 = {scene.ribbon_colour3[0], scene.ribbon_colour3[1], scene.ribbon_colour3[2], 1.0F},
        .colour4 = {scene.ribbon_colour4[0], scene.ribbon_colour4[1], scene.ribbon_colour4[2], 1.0F},
        .hdr = {scene.exposure, white_sqr_rcp, scene.glare_thresh, input.waves_enabled ? 1.0F : 0.0F},
        .resolution = {static_cast<float>(extent_.width), static_cast<float>(extent_.height),
                       1.0F / static_cast<float>(extent_.width), 1.0F / static_cast<float>(extent_.height)},
    };
    cmd.pushConstants(pl_composite_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(push), &push);
    cmd.draw(3, 1, 0, 0);
    cmd.endRenderPass();
  }

  // 6. Pass 4: HDR Glare Extraction -> 6-Mip Pyramid -> Separable 15-Tap RGB Gaussian -> AccGlare
  {
    // 4a. GlareSourcePre (1920x1080 -> 128x540)
    cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_glare_clear_.get(), glare_pre_rt_.framebuffer.get(),
                                                vk::Rect2D({0, 0}, glare_pre_rt_.extent), 1, &clear_zero),
                        vk::SubpassContents::eInline);
    set_vp(glare_pre_rt_.extent);
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_glare_pre_.get());
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_glare_pre_.get(), 0, ds_glare_pre_src_, {});
    const GlarePrePush gpre{.hdr = {scene.exposure, white_sqr_rcp, 0.0F, 0.0F}};
    cmd.pushConstants(pl_glare_pre_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(gpre), &gpre);
    cmd.draw(3, 1, 0, 0);
    cmd.endRenderPass();

    // 4b. Downsample pyramid: 128x540 -> 128x64 -> 64x32 -> ... -> 4x2
    for (std::size_t m = 0; m < kGlareMipCount; ++m) {
      cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_glare_clear_.get(), glare_mip_rt_[m].framebuffer.get(),
                                                  vk::Rect2D({0, 0}, glare_mip_rt_[m].extent), 1, &clear_zero),
                          vk::SubpassContents::eInline);
      set_vp(glare_mip_rt_[m].extent);
      cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_glare_blur_.get());
      const vk::DescriptorSet src_ds = (m == 0) ? ds_glare_down0_ : ds_glare_mip_[m - 1];
      cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_glare_blur_.get(), 0, src_ds, {});
      GlareBlurPush copy_push{};
      copy_push.offset_lod = {0.0F, 0.0F, 0.0F, 0.0F}; // mode=0 copy
      cmd.pushConstants(pl_glare_blur_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(copy_push), &copy_push);
      cmd.draw(3, 1, 0, 0);
      cmd.endRenderPass();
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
      cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_glare_clear_.get(), glare_h_rt_[m].framebuffer.get(),
                                                  vk::Rect2D({0, 0}, ext), 1, &clear_zero),
                          vk::SubpassContents::eInline);
      set_vp(ext);
      cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_glare_blur_.get());
      cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_glare_blur_.get(), 0, ds_glare_mip_[m], {});
      gpush.offset_lod = {1.0F / static_cast<float>(ext.width), 0.0F, 0.0F, 1.0F};
      cmd.pushConstants(pl_glare_blur_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(gpush), &gpush);
      cmd.draw(3, 1, 0, 0);
      cmd.endRenderPass();

      // Vertical
      cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_glare_clear_.get(), glare_v_rt_[m].framebuffer.get(),
                                                  vk::Rect2D({0, 0}, ext), 1, &clear_zero),
                          vk::SubpassContents::eInline);
      set_vp(ext);
      cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_glare_blur_.get());
      cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_glare_blur_.get(), 0, ds_glare_h_[m], {});
      gpush.offset_lod = {0.0F, 1.0F / static_cast<float>(ext.height), 0.0F, 1.0F};
      cmd.pushConstants(pl_glare_blur_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(gpush), &gpush);
      cmd.draw(3, 1, 0, 0);
      cmd.endRenderPass();
    }

    // 4d. Clear glare_acc_rt_ and additively accumulate all 6 blurred mips (AccGlare)
    {
      const auto weights = compute_firmware_glare_weights(scene.glare_level, scene.glare_sum_pow);
      cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_glare_clear_.get(), glare_acc_rt_.framebuffer.get(),
                                                  vk::Rect2D({0, 0}, glare_acc_rt_.extent), 1, &clear_zero),
                          vk::SubpassContents::eInline);
      set_vp(glare_acc_rt_.extent);
      cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_glare_acc_.get());
      for (std::size_t m = 0; m < kGlareMipCount; ++m) {
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_glare_acc_.get(), 0, ds_glare_v_[m], {});
        const GlareAccPush apush{.params = {weights[m], 0.0F, 0.0F, 0.0F}};
        cmd.pushConstants(pl_glare_acc_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(apush), &apush);
        cmd.draw(3, 1, 0, 0);
      }
      cmd.endRenderPass();
    }
  }
}

void FirmwareWaveRenderer::render(vk::CommandBuffer cmd, int frame_index,
                                  vk::RenderPass render_pass,
                                  const FirmwareWaveRenderInput &input) {
  if (!ready_ || frames_.empty() || frame_index < 0 ||
      extent_.width == 0 || extent_.height == 0) {
    return;
  }
  const auto pres_it = present_pipelines_.find(render_pass);
  const auto part_it = particle_pipelines_.find(render_pass);
  if (pres_it == present_pipelines_.end() || part_it == particle_pipelines_.end()) {
    return;
  }
  auto &f = frames_[static_cast<std::size_t>(frame_index) % frames_.size()];

  const vk::Viewport vp(0.0F, 0.0F, static_cast<float>(extent_.width),
                        static_cast<float>(extent_.height), 0.0F, 1.0F);
  const vk::Rect2D sc({0, 0}, extent_);
  cmd.setViewport(0, vp);
  cmd.setScissor(0, sc);

  // 1. ToneApplyDisplay: composite scene + glare + dither -> backgroundRenderPass
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pres_it->second.get());
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_present_.get(), 0, ds_present_, {});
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
  cmd.pushConstants(pl_present_.get(), vk::ShaderStageFlagBits::eFragment, 0, sizeof(ppush), &ppush);
  cmd.draw(3, 1, 0, 0);

  // 2. Two-pass additive particles: Pass 1 (particles_quads) + Pass 2 (particles_second)
  const std::uint32_t pcount = sim_.active_particle_count();
  const float effective_particle_gain = input.particle_gain * last_particle_alpha_;
  if (input.particles_enabled && effective_particle_gain > 0.001F && pcount > 0) {
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, part_it->second.get());
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pl_particles_.get(), 0, f.particle_set, {});
    const auto stages = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;

    // Pass 1: Bokeh discs (Event 643)
    const ParticlePush p1{.pass_override = {0.0F, effective_particle_gain, 0.0F, 0.0F}};
    cmd.pushConstants(pl_particles_.get(), stages, 0, sizeof(p1), &p1);
    cmd.draw(6, pcount, 0, 0);

    // Pass 2: Specular glare halos (Event 649)
    const ParticlePush p2{.pass_override = {1.0F, effective_particle_gain, 0.0F, 0.0F}};
    cmd.pushConstants(pl_particles_.get(), stages, 0, sizeof(p2), &p2);
    cmd.draw(6, pcount, 0, 0);
  }
}

} // namespace openxmb::xmb
