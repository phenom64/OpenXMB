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
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

export module openxmb.xmb.canyon_visualizer;

import auroreengine;
import vulkan_hpp;
import vma;

export namespace openxmb::xmb {

struct CanyonRenderInput {
  double time_seconds{0.0};
  std::array<float, 24> spectrum{};
  float bass{0.0F};
  float mid{0.0F};
  float treble{0.0F};
  int preset_index{0}; // 0..5 (Blue, Volcano, Voyage, Bir Sunset, Volvic Mist, Neon Canyon)
  float fade_alpha{1.0F};
  vk::Extent2D extent{1920, 1080};
};

class CanyonVisualizer {
public:
  CanyonVisualizer(vk::Device device, vma::Allocator allocator);
  ~CanyonVisualizer() = default;

  void preload(const std::vector<vk::RenderPass> &render_passes,
               vk::SampleCountFlagBits sample_count,
               vk::PipelineCache pipeline_cache = {});

  void prepare(int image_count);

  void render(vk::CommandBuffer cmd, int frame_index,
              vk::RenderPass render_pass,
              const CanyonRenderInput &input);

  [[nodiscard]] bool ready() const noexcept { return ready_ && !frames_.empty(); }
  static constexpr int preset_count = 6;

private:
  struct CanyonUbo {
    std::array<float, 4> time_aspect_zoom_speed{};
    std::array<float, 4> fog_color_min{};
    std::array<float, 4> terrain_color_max{};
    std::array<float, 4> line_color_strength{};
    std::array<float, 4> sky_top_horizon{};
    std::array<float, 4> terrain_params{};
    std::array<float, 4> audio_energy{};
    std::array<std::array<float, 4>, 6> spectrum{};
  };
  static_assert(sizeof(CanyonUbo) == 208);

  struct FrameData {
    vma::UniqueBuffer ubo;
    vma::UniqueAllocation alloc;
    void *mapped{nullptr};
    vk::DescriptorSet set{};
  };

  vk::Device device_;
  vma::Allocator allocator_;
  vk::UniqueDescriptorSetLayout dsl_;
  vk::UniquePipelineLayout pipeline_layout_;
  vk::UniqueDescriptorPool pool_;
  auroreengine::UniquePipelineMap pipelines_;
  std::vector<FrameData> frames_;
  bool ready_{false};
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kCanyonVertBytes[] = {
#embed "shaders/firmware_fullscreen.vert.spv"
};
constexpr char kCanyonFragBytes[] = {
#embed "shaders/canyon.frag.spv"
};
#pragma clang diagnostic pop

constexpr auto kCanyonVertSpv = auroreengine::convert<std::to_array(kCanyonVertBytes), std::uint32_t>();
constexpr auto kCanyonFragSpv = auroreengine::convert<std::to_array(kCanyonFragBytes), std::uint32_t>();

struct CanyonPreset {
  std::array<float, 3> fog_rgb;
  float fog_min;
  float fog_max;
  std::array<float, 3> terrain_rgb;
  std::array<float, 3> line_rgb;
  float line_strength;
  std::array<float, 3> sky_top_rgb;
  float sky_glow;
  float height_scale;
  float valley_width;
  float valley_depth;
  float cam_height;
  float fly_speed;
  float fovy_deg;
};

// 6 iconic themes decoded from PS3 canyon.qrc/override/*/canyon/*.mnu
constexpr std::array<CanyonPreset, CanyonVisualizer::preset_count> kCanyonPresets{{
    // 0: Blue01 (signature PS3 Canyon: deep twilight indigo mist, delicate luminous ivory-gold contours)
    {{0.10F, 0.13F, 0.34F}, 18.0F, 138.0F, {0.06F, 0.14F, 0.28F}, {0.96F, 0.92F, 0.68F}, 1.30F,
     {0.015F, 0.025F, 0.10F}, 0.55F, 13.5F, 14.5F, 14.5F, 15.5F, 12.0F, 62.0F},
    // 1: Volcano02 (deep obsidian-violet night sky, glowing molten magma-orange contour ridges)
    {{0.04F, 0.008F, 0.05F}, 14.0F, 150.0F, {0.14F, 0.03F, 0.07F}, {1.00F, 0.34F, 0.04F}, 1.70F,
     {0.006F, 0.002F, 0.015F}, 0.50F, 16.0F, 13.0F, 18.0F, 18.0F, 16.5F, 56.0F},
    // 2: Voyage02 (cosmic midnight sky, luminous aurora emerald-cyan contours)
    {{0.01F, 0.04F, 0.09F}, 18.0F, 155.0F, {0.03F, 0.15F, 0.22F}, {0.32F, 0.94F, 0.64F}, 1.55F,
     {0.003F, 0.008F, 0.025F}, 0.55F, 17.5F, 15.0F, 16.0F, 17.0F, 15.0F, 66.0F},
    // 3: Bir_A01 (warm golden-terracotta sunset horizon, luminous coral-amber contour lines)
    {{0.58F, 0.26F, 0.16F}, 24.0F, 138.0F, {0.26F, 0.11F, 0.14F}, {1.00F, 0.62F, 0.36F}, 1.25F,
     {0.10F, 0.05F, 0.14F}, 0.65F, 15.0F, 13.5F, 17.0F, 17.5F, 10.5F, 60.0F},
    // 4: Volvic01 (dreamlike silver-mist canyon, delicate rose-violet contour lines)
    {{0.42F, 0.48F, 0.60F}, 22.0F, 142.0F, {0.20F, 0.24F, 0.36F}, {0.96F, 0.54F, 0.72F}, 1.25F,
     {0.16F, 0.22F, 0.38F}, 0.45F, 12.0F, 16.0F, 12.0F, 16.0F, 8.5F, 58.0F},
    // 5: canyon05 (pure black space canyon, electric lilac-white wireframe glow)
    {{0.01F, 0.006F, 0.022F}, 20.0F, 148.0F, {0.09F, 0.05F, 0.14F}, {0.98F, 0.80F, 1.00F}, 1.65F,
     {0.002F, 0.002F, 0.008F}, 0.45F, 12.5F, 15.5F, 13.5F, 14.5F, 14.0F, 64.0F},
}};

float lerp_f(float a, float b, float t) { return a + (b - a) * t; }

std::array<float, 3> lerp_rgb(const std::array<float, 3> &a,
                              const std::array<float, 3> &b, float t) {
  return {lerp_f(a[0], b[0], t), lerp_f(a[1], b[1], t), lerp_f(a[2], b[2], t)};
}

} // namespace

CanyonVisualizer::CanyonVisualizer(vk::Device device, vma::Allocator allocator)
    : device_(device), allocator_(allocator) {}

void CanyonVisualizer::preload(const std::vector<vk::RenderPass> &render_passes,
                               vk::SampleCountFlagBits sample_count,
                               vk::PipelineCache pipeline_cache) {
  if (render_passes.empty()) return;

  if (!dsl_) {
    vk::DescriptorSetLayoutBinding binding{0u, vk::DescriptorType::eUniformBuffer, 1u,
                                           vk::ShaderStageFlagBits::eFragment};
    dsl_ = device_.createDescriptorSetLayoutUnique({{}, 1u, &binding});
    pipeline_layout_ = device_.createPipelineLayoutUnique({{}, 1u, &dsl_.get()});
  }

  auto vert_mod = device_.createShaderModuleUnique({{}, kCanyonVertSpv});
  auto frag_mod = device_.createShaderModuleUnique({{}, kCanyonFragSpv});

  std::array<vk::PipelineShaderStageCreateInfo, 2> stages{{
      {{}, vk::ShaderStageFlagBits::eVertex, vert_mod.get(), "main"},
      {{}, vk::ShaderStageFlagBits::eFragment, frag_mod.get(), "main"},
  }};
  vk::PipelineVertexInputStateCreateInfo vi{};
  vk::PipelineInputAssemblyStateCreateInfo ia{{}, vk::PrimitiveTopology::eTriangleList};
  vk::PipelineViewportStateCreateInfo vp{{}, 1u, nullptr, 1u, nullptr};
  vk::PipelineRasterizationStateCreateInfo rast{};
  rast.polygonMode = vk::PolygonMode::eFill;
  rast.cullMode = vk::CullModeFlagBits::eNone;
  rast.frontFace = vk::FrontFace::eCounterClockwise;
  rast.lineWidth = 1.0F;
  vk::PipelineMultisampleStateCreateInfo ms{{}, sample_count};
  vk::PipelineDepthStencilStateCreateInfo ds{};
  vk::PipelineColorBlendAttachmentState cba{};
  cba.blendEnable = true;
  cba.srcColorBlendFactor = vk::BlendFactor::eSrcAlpha;
  cba.dstColorBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
  cba.colorBlendOp = vk::BlendOp::eAdd;
  cba.srcAlphaBlendFactor = vk::BlendFactor::eOne;
  cba.dstAlphaBlendFactor = vk::BlendFactor::eZero;
  cba.alphaBlendOp = vk::BlendOp::eAdd;
  cba.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                       vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
  vk::PipelineColorBlendStateCreateInfo cb{{}, false, vk::LogicOp::eCopy, 1u, &cba};
  std::array<vk::DynamicState, 2> dyn_states{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
  vk::PipelineDynamicStateCreateInfo dyn{{}, dyn_states};

  pipelines_.clear();
  for (auto rp : render_passes) {
    vk::GraphicsPipelineCreateInfo gp{};
    gp.stageCount = static_cast<std::uint32_t>(stages.size());
    gp.pStages = stages.data();
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rast;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dyn;
    gp.layout = pipeline_layout_.get();
    gp.renderPass = rp;
    auto res = device_.createGraphicsPipelineUnique(pipeline_cache, gp);
    if (res.result != vk::Result::eSuccess) {
      throw std::runtime_error("Failed to create CanyonVisualizer graphics pipeline");
    }
    pipelines_.emplace(rp, std::move(res.value));
  }
  ready_ = true;
}

void CanyonVisualizer::prepare(int image_count) {
  if (!dsl_ || image_count <= 0) return;
  frames_.clear();
  pool_.reset();

  vk::DescriptorPoolSize pool_size{vk::DescriptorType::eUniformBuffer,
                                   static_cast<std::uint32_t>(image_count)};
  pool_ = device_.createDescriptorPoolUnique(
      {{}, static_cast<std::uint32_t>(image_count), 1u, &pool_size});

  std::vector<vk::DescriptorSetLayout> layouts(static_cast<std::size_t>(image_count), dsl_.get());
  auto sets = device_.allocateDescriptorSets({pool_.get(), layouts});

  frames_.resize(static_cast<std::size_t>(image_count));
  for (int i = 0; i < image_count; ++i) {
    vk::BufferCreateInfo bi{};
    bi.size = sizeof(CanyonUbo);
    bi.usage = vk::BufferUsageFlagBits::eUniformBuffer;
    vma::AllocationCreateInfo ai{};
    ai.usage = vma::MemoryUsage::eAuto;
    ai.flags = vma::AllocationCreateFlagBits::eHostAccessSequentialWrite |
               vma::AllocationCreateFlagBits::eMapped;
    vma::AllocationInfo info{};
    auto [buf, alloc] = allocator_.createBufferUnique(bi, ai, &info);

    vk::DescriptorBufferInfo dbi{buf.get(), 0u, sizeof(CanyonUbo)};
    vk::WriteDescriptorSet write{sets[static_cast<std::size_t>(i)], 0u, 0u, 1u,
                                 vk::DescriptorType::eUniformBuffer, nullptr, &dbi};
    device_.updateDescriptorSets(write, {});

    frames_[static_cast<std::size_t>(i)] = FrameData{
        std::move(buf), std::move(alloc), info.pMappedData,
        sets[static_cast<std::size_t>(i)]};
  }
}

void CanyonVisualizer::render(vk::CommandBuffer cmd, int frame_index,
                              vk::RenderPass render_pass,
                              const CanyonRenderInput &input) {
  if (!ready()) return;
  auto it = pipelines_.find(render_pass);
  if (it == pipelines_.end()) return;

  const auto idx_frame = static_cast<std::size_t>(frame_index) % frames_.size();
  auto &fd = frames_[idx_frame];

  const float t = static_cast<float>(input.time_seconds);
  const int p0 = ((input.preset_index % preset_count) + preset_count) % preset_count;
  const int p1 = (p0 + 1) % preset_count;
  // Gentle crossfade toward the next theme in the final 4s of each 26s window
  const float cycle = std::fmod(std::max(t, 0.0F), 26.0F);
  const float blend = cycle > 22.0F ? (cycle - 22.0F) * 0.25F : 0.0F;
  const auto &a = kCanyonPresets[static_cast<std::size_t>(p0)];
  const auto &b = kCanyonPresets[static_cast<std::size_t>(p1)];

  const auto fog_rgb = lerp_rgb(a.fog_rgb, b.fog_rgb, blend);
  const auto terrain_rgb = lerp_rgb(a.terrain_rgb, b.terrain_rgb, blend);
  const auto line_rgb = lerp_rgb(a.line_rgb, b.line_rgb, blend);
  const auto sky_rgb = lerp_rgb(a.sky_top_rgb, b.sky_top_rgb, blend);
  const float speed = lerp_f(a.fly_speed, b.fly_speed, blend);
  const float fovy = lerp_f(a.fovy_deg, b.fovy_deg, blend);

  const float aspect =
      static_cast<float>(std::max(1u, input.extent.width)) /
      static_cast<float>(std::max(1u, input.extent.height));
  constexpr float kDegToRad = 3.14159265359F / 180.0F;

  CanyonUbo ubo{};
  ubo.time_aspect_zoom_speed = {t, aspect, std::tan(fovy * 0.5F * kDegToRad), t * speed};
  ubo.fog_color_min = {fog_rgb[0], fog_rgb[1], fog_rgb[2], lerp_f(a.fog_min, b.fog_min, blend)};
  ubo.terrain_color_max = {terrain_rgb[0], terrain_rgb[1], terrain_rgb[2], lerp_f(a.fog_max, b.fog_max, blend)};
  ubo.line_color_strength = {line_rgb[0], line_rgb[1], line_rgb[2], lerp_f(a.line_strength, b.line_strength, blend)};
  ubo.sky_top_horizon = {sky_rgb[0], sky_rgb[1], sky_rgb[2], lerp_f(a.sky_glow, b.sky_glow, blend)};
  ubo.terrain_params = {
      lerp_f(a.height_scale, b.height_scale, blend),
      lerp_f(a.valley_width, b.valley_width, blend),
      lerp_f(a.valley_depth, b.valley_depth, blend),
      lerp_f(a.cam_height, b.cam_height, blend),
  };
  ubo.audio_energy = {
      std::clamp(input.bass, 0.0F, 1.5F),
      std::clamp(input.mid, 0.0F, 1.5F),
      std::clamp(input.treble, 0.0F, 1.5F),
      std::clamp(input.fade_alpha, 0.0F, 1.0F),
  };
  for (std::size_t i = 0; i < 6; ++i) {
    for (std::size_t c = 0; c < 4; ++c) {
      ubo.spectrum[i][c] = std::clamp(input.spectrum[i * 4 + c], 0.0F, 1.5F);
    }
  }

  std::memcpy(fd.mapped, &ubo, sizeof(CanyonUbo));
  allocator_.flushAllocation(fd.alloc.get(), 0u, sizeof(CanyonUbo));

  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, it->second.get());
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_layout_.get(),
                         0u, fd.set, {});
  cmd.draw(3u, 1u, 0u, 0u);
}

} // namespace openxmb::xmb
