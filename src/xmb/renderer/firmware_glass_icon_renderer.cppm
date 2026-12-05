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

#include "openxmb/xmb/firmware_wave.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

export module openxmb.xmb.firmware_glass_icon_renderer;

import auroreengine;
import glm;
import vulkan_hpp;

export namespace openxmb::xmb {

class FirmwareGlassIconRenderer {
public:
  FirmwareGlassIconRenderer(vk::Device device, vk::Extent2D framebuffer_extent);
  ~FirmwareGlassIconRenderer() = default;

  void preload(const std::vector<vk::RenderPass> &render_passes,
               vk::SampleCountFlagBits sample_count,
               vk::PipelineCache pipeline_cache = {});

  void prepare(int frame_count, vk::Extent2D framebuffer_extent);

  void begin_frame(vk::CommandBuffer cmd, int frame_index,
                   vk::RenderPass render_pass, vk::ImageView background_view,
                   vk::ImageView ambient_view, vk::ImageView environment_view) noexcept;

  void set_color_scale(float scale) noexcept { color_scale_ = scale; }
  // ICONS.mnu of the current (blended) scene.
  void set_scene_icons(const FirmwareIconParams &icons) noexcept { icons_ = icons; }

  void render_current(vk::ImageView normal_map_view, float x, float y,
                      float scale_x, float scale_y, glm::vec4 color) noexcept;

  void render(vk::CommandBuffer cmd, int frame_index, vk::RenderPass render_pass,
              vk::ImageView normal_map_view, float x, float y,
              float scale_x, float scale_y, glm::vec4 color) noexcept;

  [[nodiscard]] bool ready() const noexcept { return ready_; }

  static void set_active(FirmwareGlassIconRenderer *instance) noexcept { active_ = instance; }
  [[nodiscard]] static FirmwareGlassIconRenderer *active() noexcept { return active_; }

private:
  struct PushConstants {
    glm::mat4 matrix{1.0F};
    glm::vec4 color{1.0F};
    glm::vec4 params{0.62F, 16.0F / 9.0F, 1.1574F, 0.42F};
    glm::vec4 light1{0.0F, 0.0F, 1.0F, 0.0F}; // xyz = LIT1 direction, w = extra time colour mix
    glm::vec4 light2{0.0F, 0.0F, 1.0F, 0.0F}; // xyz = LIT2 direction
  };

  static constexpr std::uint32_t kMaxDrawsPerFrame = 256;

  vk::Device device_;
  vk::Extent2D extent_;
  float aspect_{16.0F / 9.0F};
  bool ready_{false};

  vk::UniqueSampler sampler_;
  vk::UniqueDescriptorSetLayout dsl_;
  vk::UniquePipelineLayout pipeline_layout_;
  auroreengine::UniquePipelineMap pipelines_;
  vk::UniqueDescriptorPool descriptor_pool_;
  std::vector<std::vector<vk::DescriptorSet>> frame_sets_;
  std::vector<std::uint32_t> frame_cursors_;

  vk::CommandBuffer current_cmd_{};
  int current_frame_{-1};
  vk::RenderPass current_render_pass_{};
  float color_scale_{1.0F};
  FirmwareIconParams icons_{};
  vk::ImageView background_view_{};
  vk::ImageView ambient_view_{};
  vk::ImageView environment_view_{};

  inline static thread_local FirmwareGlassIconRenderer *active_{nullptr};
};

// Drop-in replacement for gui_renderer::draw_image_glass that routes through
// FirmwareGlassIconRenderer (chromatic refraction) when active, falling back
// cleanly to auroreengine::gui_renderer::draw_image_glass otherwise.
inline void draw_firmware_glass_icon(auroreengine::gui_renderer &renderer,
                                     const auroreengine::texture &normal_map,
                                     float x, float y,
                                     float scale_x, float scale_y,
                                     glm::vec4 color) {
  if (!normal_map.loaded) {
    return;
  }
  if (auto *glass = FirmwareGlassIconRenderer::active();
      glass != nullptr && glass->ready()) {
    glass->render_current(normal_map.imageView.get(), x, y, scale_x, scale_y, color);
    return;
  }
  renderer.draw_image_glass(normal_map, x, y, scale_x, scale_y, color);
}

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kGlassVertBytes[] = {
#embed "shaders/firmware_glass_icon.vert.spv"
};
constexpr char kGlassFragBytes[] = {
#embed "shaders/firmware_glass_icon.frag.spv"
};
#pragma clang diagnostic pop

constexpr auto kGlassVertSpv = auroreengine::convert<std::to_array(kGlassVertBytes), std::uint32_t>();
constexpr auto kGlassFragSpv = auroreengine::convert<std::to_array(kGlassFragBytes), std::uint32_t>();

} // namespace

FirmwareGlassIconRenderer::FirmwareGlassIconRenderer(
    vk::Device device, vk::Extent2D framebuffer_extent)
    : device_(device), extent_(framebuffer_extent) {
  if (extent_.width > 0 && extent_.height > 0) {
    aspect_ = static_cast<float>(extent_.width) / static_cast<float>(extent_.height);
  }
}

void FirmwareGlassIconRenderer::preload(
    const std::vector<vk::RenderPass> &render_passes,
    vk::SampleCountFlagBits sample_count, vk::PipelineCache pipeline_cache) {
  if (render_passes.empty()) {
    throw std::invalid_argument("FirmwareGlassIconRenderer requires a render pass");
  }

  sampler_ = device_.createSamplerUnique(vk::SamplerCreateInfo(
      {}, vk::Filter::eLinear, vk::Filter::eLinear, vk::SamplerMipmapMode::eLinear,
      vk::SamplerAddressMode::eClampToEdge, vk::SamplerAddressMode::eClampToEdge,
      vk::SamplerAddressMode::eClampToEdge));

  const std::array bindings{
      vk::DescriptorSetLayoutBinding(0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
      vk::DescriptorSetLayoutBinding(1, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
      vk::DescriptorSetLayoutBinding(2, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
      vk::DescriptorSetLayoutBinding(3, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment),
  };
  dsl_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, bindings));

  const vk::PushConstantRange pc_range(
      vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
      0, sizeof(PushConstants));
  pipeline_layout_ = device_.createPipelineLayoutUnique(
      vk::PipelineLayoutCreateInfo({}, dsl_.get(), pc_range));

  auto vs = auroreengine::createShader(device_, kGlassVertSpv);
  auto fs = auroreengine::createShader(device_, kGlassFragSpv);
  const std::array stages{
      vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, vs.get(), "main"),
      vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, fs.get(), "main"),
  };
  const vk::PipelineVertexInputStateCreateInfo vi{};
  const vk::PipelineInputAssemblyStateCreateInfo ia({}, vk::PrimitiveTopology::eTriangleStrip);
  const vk::Viewport vp{};
  const vk::Rect2D sc{};
  const vk::PipelineViewportStateCreateInfo vps({}, vp, sc);
  const vk::PipelineRasterizationStateCreateInfo rs(
      {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
      vk::FrontFace::eCounterClockwise, false, 0.0F, 0.0F, 0.0F, 1.0F);
  const vk::PipelineMultisampleStateCreateInfo ms({}, sample_count);
  const vk::PipelineDepthStencilStateCreateInfo ds({}, false, false);
  const vk::PipelineColorBlendAttachmentState att(
      true,
      vk::BlendFactor::eOne, vk::BlendFactor::eOneMinusSrcAlpha, vk::BlendOp::eAdd,
      vk::BlendFactor::eOne, vk::BlendFactor::eOneMinusSrcAlpha, vk::BlendOp::eAdd,
      vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
          vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
  const vk::PipelineColorBlendStateCreateInfo cb({}, false, vk::LogicOp::eClear, att);
  const std::array dyn{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
  const vk::PipelineDynamicStateCreateInfo dyns({}, dyn);
  const vk::GraphicsPipelineCreateInfo info(
      {}, stages, &vi, &ia, nullptr, &vps, &rs, &ms, &ds, &cb, &dyns,
      pipeline_layout_.get(), {});
  pipelines_ = auroreengine::createPipelines(
      device_, pipeline_cache, info, render_passes, "Firmware Glass Icon");
  ready_ = true;
}

void FirmwareGlassIconRenderer::prepare(int frame_count, vk::Extent2D framebuffer_extent) {
  if (!ready_ || frame_count <= 0) {
    return;
  }
  extent_ = framebuffer_extent;
  if (extent_.width > 0 && extent_.height > 0) {
    aspect_ = static_cast<float>(extent_.width) / static_cast<float>(extent_.height);
  }
  frame_sets_.clear();
  frame_cursors_.assign(static_cast<std::size_t>(frame_count), 0);
  descriptor_pool_.reset();

  const auto total_sets = static_cast<std::uint32_t>(frame_count) * kMaxDrawsPerFrame;
  const vk::DescriptorPoolSize pool_size(vk::DescriptorType::eCombinedImageSampler, total_sets * 4);
  descriptor_pool_ = device_.createDescriptorPoolUnique(
      vk::DescriptorPoolCreateInfo({}, total_sets, pool_size));

  const std::vector<vk::DescriptorSetLayout> layouts(kMaxDrawsPerFrame, dsl_.get());
  frame_sets_.resize(static_cast<std::size_t>(frame_count));
  for (int i = 0; i < frame_count; ++i) {
    frame_sets_[static_cast<std::size_t>(i)] = device_.allocateDescriptorSets(
        vk::DescriptorSetAllocateInfo(descriptor_pool_.get(), layouts));
  }
}

void FirmwareGlassIconRenderer::begin_frame(vk::CommandBuffer cmd,
                                            int frame_index,
                                            vk::RenderPass render_pass,
                                            vk::ImageView background_view,
                                            vk::ImageView ambient_view,
                                            vk::ImageView environment_view) noexcept {
  current_cmd_ = cmd;
  current_frame_ = frame_index;
  current_render_pass_ = render_pass;
  color_scale_ = 1.0F;
  background_view_ = background_view;
  ambient_view_ = ambient_view;
  environment_view_ = environment_view;
  if (frame_index >= 0 && static_cast<std::size_t>(frame_index) < frame_cursors_.size()) {
    frame_cursors_[static_cast<std::size_t>(frame_index)] = 0;
  }
}

void FirmwareGlassIconRenderer::render_current(vk::ImageView normal_map_view,
                                               float x, float y,
                                               float scale_x, float scale_y,
                                               glm::vec4 color) noexcept {
  if (!current_cmd_ || !current_render_pass_ || color_scale_ <= 0.001F) {
    return;
  }
  render(current_cmd_, current_frame_, current_render_pass_,
         normal_map_view, x, y, scale_x, scale_y,
         glm::vec4(color.r, color.g, color.b, color.a * color_scale_));
}

void FirmwareGlassIconRenderer::render(vk::CommandBuffer cmd, int frame_index,
                                       vk::RenderPass render_pass,
                                       vk::ImageView normal_map_view,
                                       float x, float y,
                                       float scale_x, float scale_y,
                                       glm::vec4 color) noexcept {
  if (!ready_ || !normal_map_view || frame_index < 0) {
    return;
  }
  const auto fi = static_cast<std::size_t>(frame_index);
  if (fi >= frame_sets_.size() || fi >= frame_cursors_.size()) {
    return;
  }
  auto &cursor = frame_cursors_[fi];
  if (cursor >= frame_sets_[fi].size()) {
    return;
  }
  const auto pipe_it = pipelines_.find(render_pass);
  if (pipe_it == pipelines_.end() || !pipe_it->second) {
    return;
  }

  const vk::DescriptorSet ds = frame_sets_[fi][cursor++];
  const vk::ImageView amb = ambient_view_ ? ambient_view_ : normal_map_view;
  const vk::ImageView env = environment_view_ ? environment_view_ : normal_map_view;
  const vk::ImageView bg = background_view_ ? background_view_ : normal_map_view;

  const std::array<vk::DescriptorImageInfo, 4> infos{{
      {sampler_.get(), normal_map_view, vk::ImageLayout::eShaderReadOnlyOptimal},
      {sampler_.get(), amb, vk::ImageLayout::eShaderReadOnlyOptimal},
      {sampler_.get(), env, vk::ImageLayout::eShaderReadOnlyOptimal},
      {sampler_.get(), bg, vk::ImageLayout::eShaderReadOnlyOptimal},
  }};
  const std::array<vk::WriteDescriptorSet, 4> writes{{
      {ds, 0, 0, 1, vk::DescriptorType::eCombinedImageSampler, &infos[0]},
      {ds, 1, 0, 1, vk::DescriptorType::eCombinedImageSampler, &infos[1]},
      {ds, 2, 0, 1, vk::DescriptorType::eCombinedImageSampler, &infos[2]},
      {ds, 3, 0, 1, vk::DescriptorType::eCombinedImageSampler, &infos[3]},
  }};
  device_.updateDescriptorSets(writes, {});

  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe_it->second.get());
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_layout_.get(), 0, ds, {});

  const glm::vec2 pos = glm::vec2(x, y) * 2.0F - glm::vec2(1.0F);
  PushConstants push{};
  push.matrix = glm::translate(glm::mat4(1.0F), glm::vec3(pos, 0.0F));
  push.matrix = glm::scale(push.matrix, glm::vec3(scale_x / aspect_, scale_y, 1.0F));
  push.color = color;
  // The shader's refraction, exposure and glass constants were calibrated
  // against override/day; other scenes scale them by their ICONS.mnu ratio.
  constexpr FirmwareIconParams day{};
  const float glass = std::clamp(0.45F * icons_.glass / day.glass, 0.0F, 0.9F);
  push.params = {0.88F, aspect_, 1.24F * icons_.expose / day.expose, glass};
  // ANG Z/ANG X as Rz(Z) * Rx(X) applied to +Z, mirrored in X for the
  // icon's view space. The lights stay at the base ICONS.mnu angles the look
  // was calibrated with; the scenes' own angles (a sun circling the icons
  // through the day) are kept in FirmwareIconParams but not applied yet.
  const auto direction = [](float z_deg, float x_deg) {
    const float z = glm::radians(z_deg), x = glm::radians(x_deg);
    return glm::vec3(-std::sin(x) * std::sin(z), -std::sin(x) * std::cos(z), std::cos(x));
  };
  // TIME COLOR MIX blends the lit glass towards the icon colour; the day
  // amount is already part of the calibrated look, so only the excess is passed.
  const float time_mix = std::clamp((icons_.time_color_mix - day.time_color_mix) / (1.0F - day.time_color_mix), 0.0F, 1.0F);
  push.light1 = glm::vec4(direction(22.8F, -32.4F), time_mix);
  push.light2 = glm::vec4(direction(60.0F, 135.0F), 0.0F);
  cmd.pushConstants(pipeline_layout_.get(),
                    vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
                    0, sizeof(push), &push);
  cmd.draw(4, 1, 0, 0);
}

} // namespace openxmb::xmb
