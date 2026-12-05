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
#include <cstdint>
#include <initializer_list>
#include <tuple>
#include <vector>

export module openxmb.xmb.firmware_dialog_blur;

import auroreengine;
import vulkan_hpp;
import vma;

export namespace openxmb::xmb {

// The firmware's backdrop blur behind dialogs and panels (glutils in
// lines.qrc), rebuilt pass for pass:
//   ScreenCopy  frame -> 256 x H -> 256 x 144 (bilinear)
//   ConeFilter  x4 at 256 x 144, diagonal steps 0.5, 1, 2, 4 texels
//   BlurOutput  LOD picks and blends the four levels with noise jitter and
//               dither, fading in over the sharp frame as LOD rises to 2.
// The PS3 drew its message dialogs at LOD 3.822 (RenderDoc capture).
class FirmwareDialogBlur {
public:
  static constexpr float kDialogLod = 3.822F;

  FirmwareDialogBlur(vk::Device device, vma::Allocator allocator)
      : device_(device), allocator_(allocator) {}

  void preload(vk::PipelineCache cache);
  // (Re)creates the frame-sized targets.
  void prepare(vk::Extent2D extent);
  [[nodiscard]] bool ready() const noexcept { return ready_ && output_.view; }

  // Records every pass. `source` must be in eShaderReadOnlyOptimal; the
  // returned view (the blurred frame) is left in eShaderReadOnlyOptimal.
  vk::ImageView render(vk::CommandBuffer cmd, vk::ImageView source, float lod, float milk = 0.0F);

private:
  struct Target {
    vma::UniqueImage image;
    vma::UniqueAllocation allocation;
    vk::UniqueImageView view;
    vk::UniqueFramebuffer framebuffer;
    vk::Extent2D extent{};
  };
  struct OutputPush { float lod, milk; };
  struct ConePush { float step_u, step_v; };

  Target make_target(vk::Extent2D extent);
  void write_set(vk::DescriptorSet set, std::initializer_list<vk::ImageView> views);
  void pass(vk::CommandBuffer cmd, const Target& target, vk::Pipeline pipe, vk::PipelineLayout layout,
            vk::DescriptorSet set, const void* push, std::uint32_t push_size);

  vk::Device device_;
  vma::Allocator allocator_;
  vk::UniqueSampler sampler_;
  vk::UniqueRenderPass rp_;
  vk::UniqueDescriptorSetLayout dsl_single_, dsl_output_;
  vk::UniquePipelineLayout pl_copy_, pl_cone_, pl_output_;
  vk::UniquePipeline pipe_copy_, pipe_cone_, pipe_output_;
  vk::UniqueDescriptorPool pool_;
  vk::DescriptorSet ds_copy_h_{}, ds_copy_v_{}, ds_output_{};
  std::array<vk::DescriptorSet, 4> ds_cone_{};
  Target copy_h_, copy_v_, output_;
  std::array<Target, 4> levels_;
  vk::ImageView bound_source_{};
  bool ready_{false};
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kVertBytes[] = {
#embed "shaders/firmware_fullscreen.vert.spv"
};
constexpr char kCopyBytes[] = {
#embed "shaders/firmware_screen_copy.frag.spv"
};
constexpr char kConeBytes[] = {
#embed "shaders/firmware_cone_filter.frag.spv"
};
constexpr char kOutputBytes[] = {
#embed "shaders/firmware_blur_output.frag.spv"
};
#pragma clang diagnostic pop
constexpr auto kVertSpv = auroreengine::convert<std::to_array(kVertBytes), std::uint32_t>();
constexpr auto kCopySpv = auroreengine::convert<std::to_array(kCopyBytes), std::uint32_t>();
constexpr auto kConeSpv = auroreengine::convert<std::to_array(kConeBytes), std::uint32_t>();
constexpr auto kOutputSpv = auroreengine::convert<std::to_array(kOutputBytes), std::uint32_t>();

constexpr vk::Format kFormat = vk::Format::eR16G16B16A16Sfloat;
constexpr vk::Extent2D kBlurExtent{256, 144};
constexpr std::array<float, 4> kConeSteps{0.5F, 1.0F, 2.0F, 4.0F};

vk::UniquePipeline make_pipe(vk::Device device, vk::PipelineCache cache, vk::PipelineLayout layout,
                             vk::RenderPass rp, vk::ShaderModule vs, vk::ShaderModule fs) {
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
  att.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                       vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
  const vk::PipelineColorBlendStateCreateInfo cb({}, false, vk::LogicOp::eClear, att);
  const std::array dyn{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
  const vk::PipelineDynamicStateCreateInfo dyns({}, dyn);
  const vk::GraphicsPipelineCreateInfo info({}, stages, &vi, &ia, nullptr, &vps, &rs, &ms, &ds, &cb, &dyns,
                                            layout, rp, 0);
  return std::move(device.createGraphicsPipelineUnique(cache, info).value);
}

} // namespace

void FirmwareDialogBlur::preload(vk::PipelineCache cache) {
  sampler_ = device_.createSamplerUnique(vk::SamplerCreateInfo(
      {}, vk::Filter::eLinear, vk::Filter::eLinear, vk::SamplerMipmapMode::eNearest,
      vk::SamplerAddressMode::eClampToEdge, vk::SamplerAddressMode::eClampToEdge,
      vk::SamplerAddressMode::eClampToEdge));

  const vk::AttachmentDescription att({}, kFormat, vk::SampleCountFlagBits::e1, vk::AttachmentLoadOp::eDontCare,
                                      vk::AttachmentStoreOp::eStore, vk::AttachmentLoadOp::eDontCare,
                                      vk::AttachmentStoreOp::eDontCare, vk::ImageLayout::eUndefined,
                                      vk::ImageLayout::eShaderReadOnlyOptimal);
  const vk::AttachmentReference ref(0, vk::ImageLayout::eColorAttachmentOptimal);
  const vk::SubpassDescription subpass({}, vk::PipelineBindPoint::eGraphics, {}, ref);
  const std::array deps{
      vk::SubpassDependency(vk::SubpassExternal, 0,
                            vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eColorAttachmentOutput,
                            vk::PipelineStageFlagBits::eColorAttachmentOutput,
                            vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eColorAttachmentWrite,
                            vk::AccessFlagBits::eColorAttachmentWrite),
      vk::SubpassDependency(0, vk::SubpassExternal, vk::PipelineStageFlagBits::eColorAttachmentOutput,
                            vk::PipelineStageFlagBits::eFragmentShader, vk::AccessFlagBits::eColorAttachmentWrite,
                            vk::AccessFlagBits::eShaderRead),
  };
  rp_ = device_.createRenderPassUnique(vk::RenderPassCreateInfo({}, att, subpass, deps));

  const vk::DescriptorSetLayoutBinding single(0, vk::DescriptorType::eCombinedImageSampler, 1,
                                              vk::ShaderStageFlagBits::eFragment);
  dsl_single_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, single));
  std::array<vk::DescriptorSetLayoutBinding, 5> output_bindings{};
  for (std::uint32_t i = 0; i < output_bindings.size(); ++i)
    output_bindings[i] = vk::DescriptorSetLayoutBinding(i, vk::DescriptorType::eCombinedImageSampler, 1,
                                                        vk::ShaderStageFlagBits::eFragment);
  dsl_output_ = device_.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo({}, output_bindings));

  pl_copy_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_single_.get()));
  const vk::PushConstantRange cone_range(vk::ShaderStageFlagBits::eFragment, 0, sizeof(ConePush));
  pl_cone_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_single_.get(), cone_range));
  const vk::PushConstantRange output_range(vk::ShaderStageFlagBits::eFragment, 0, sizeof(OutputPush));
  pl_output_ = device_.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo({}, dsl_output_.get(), output_range));

  auto module = [&](const auto& spv) {
    return device_.createShaderModuleUnique(vk::ShaderModuleCreateInfo({}, spv.size() * sizeof(std::uint32_t), spv.data()));
  };
  const auto vs = module(kVertSpv);
  const auto copy = module(kCopySpv);
  const auto cone = module(kConeSpv);
  const auto output = module(kOutputSpv);
  pipe_copy_ = make_pipe(device_, cache, pl_copy_.get(), rp_.get(), vs.get(), copy.get());
  pipe_cone_ = make_pipe(device_, cache, pl_cone_.get(), rp_.get(), vs.get(), cone.get());
  pipe_output_ = make_pipe(device_, cache, pl_output_.get(), rp_.get(), vs.get(), output.get());

  const vk::DescriptorPoolSize size(vk::DescriptorType::eCombinedImageSampler, 16);
  pool_ = device_.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({}, 8, size));
  std::array<vk::DescriptorSetLayout, 7> layouts{dsl_single_.get(), dsl_single_.get(), dsl_single_.get(),
                                                 dsl_single_.get(), dsl_single_.get(), dsl_single_.get(),
                                                 dsl_output_.get()};
  const auto sets = device_.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(pool_.get(), layouts));
  ds_copy_h_ = sets[0];
  ds_copy_v_ = sets[1];
  for (std::size_t i = 0; i < 4; ++i) ds_cone_[i] = sets[2 + i];
  ds_output_ = sets[6];
  copy_v_ = make_target(kBlurExtent);
  for (auto& level : levels_) level = make_target(kBlurExtent);
  write_set(ds_cone_[0], {copy_v_.view.get()});
  for (std::size_t i = 1; i < 4; ++i) write_set(ds_cone_[i], {levels_[i - 1].view.get()});
  ready_ = true;
}

FirmwareDialogBlur::Target FirmwareDialogBlur::make_target(vk::Extent2D extent) {
  Target t{};
  t.extent = extent;
  const vk::ImageCreateInfo ici({}, vk::ImageType::e2D, kFormat, vk::Extent3D(extent.width, extent.height, 1), 1, 1,
                                vk::SampleCountFlagBits::e1, vk::ImageTiling::eOptimal,
                                vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled);
  std::tie(t.image, t.allocation) =
      allocator_.createImageUnique(ici, vma::AllocationCreateInfo({}, vma::MemoryUsage::eGpuOnly));
  t.view = device_.createImageViewUnique(vk::ImageViewCreateInfo(
      {}, t.image.get(), vk::ImageViewType::e2D, kFormat, {},
      vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1)));
  const vk::ImageView attachment = t.view.get();
  t.framebuffer = device_.createFramebufferUnique(
      vk::FramebufferCreateInfo({}, rp_.get(), attachment, extent.width, extent.height, 1));
  return t;
}

void FirmwareDialogBlur::write_set(vk::DescriptorSet set, std::initializer_list<vk::ImageView> views) {
  std::vector<vk::DescriptorImageInfo> infos;
  for (const auto view : views) infos.emplace_back(sampler_.get(), view, vk::ImageLayout::eShaderReadOnlyOptimal);
  std::vector<vk::WriteDescriptorSet> writes;
  for (std::uint32_t i = 0; i < infos.size(); ++i)
    writes.emplace_back(set, i, 0, 1, vk::DescriptorType::eCombinedImageSampler, &infos[i]);
  device_.updateDescriptorSets(writes, {});
}

void FirmwareDialogBlur::prepare(vk::Extent2D extent) {
  if (!ready_ || extent.width == 0 || extent.height == 0) return;
  copy_h_ = make_target({kBlurExtent.width, extent.height});
  output_ = make_target(extent);
  write_set(ds_copy_v_, {copy_h_.view.get()});
  bound_source_ = vk::ImageView{};
}

void FirmwareDialogBlur::pass(vk::CommandBuffer cmd, const Target& target, vk::Pipeline pipe,
                              vk::PipelineLayout layout, vk::DescriptorSet set, const void* push,
                              std::uint32_t push_size) {
  cmd.beginRenderPass(vk::RenderPassBeginInfo(rp_.get(), target.framebuffer.get(), vk::Rect2D({0, 0}, target.extent)),
                      vk::SubpassContents::eInline);
  cmd.setViewport(0, vk::Viewport(0.0F, 0.0F, static_cast<float>(target.extent.width),
                                  static_cast<float>(target.extent.height), 0.0F, 1.0F));
  cmd.setScissor(0, vk::Rect2D({0, 0}, target.extent));
  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipe);
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, layout, 0, set, {});
  if (push_size) cmd.pushConstants(layout, vk::ShaderStageFlagBits::eFragment, 0, push_size, push);
  cmd.draw(3, 1, 0, 0);
  cmd.endRenderPass();
}

vk::ImageView FirmwareDialogBlur::render(vk::CommandBuffer cmd, vk::ImageView source, float lod, float milk) {
  if (!ready()) return source;
  if (source != bound_source_) {
    // Only changes when the swapchain is rebuilt, after the device is idle.
    write_set(ds_copy_h_, {source});
    write_set(ds_output_, {source, levels_[0].view.get(), levels_[1].view.get(), levels_[2].view.get(),
                           levels_[3].view.get()});
    bound_source_ = source;
  }
  pass(cmd, copy_h_, pipe_copy_.get(), pl_copy_.get(), ds_copy_h_, nullptr, 0);
  pass(cmd, copy_v_, pipe_copy_.get(), pl_copy_.get(), ds_copy_v_, nullptr, 0);
  for (std::size_t i = 0; i < 4; ++i) {
    const ConePush push{kConeSteps[i] / static_cast<float>(kBlurExtent.width),
                        kConeSteps[i] / static_cast<float>(kBlurExtent.height)};
    pass(cmd, levels_[i], pipe_cone_.get(), pl_cone_.get(), ds_cone_[i], &push, sizeof(push));
  }
  const OutputPush push{std::clamp(lod, 0.0F, 6.0F), std::clamp(milk, 0.0F, 1.0F)};
  pass(cmd, output_, pipe_output_.get(), pl_output_.get(), ds_output_, &push, sizeof(push));
  return output_.view.get();
}

} // namespace openxmb::xmb
