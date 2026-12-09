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
#include <span>
#include <vector>

export module openxmb.xmb.firmware_dialog_blur;

import auroreengine;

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

  explicit FirmwareDialogBlur(auroreengine::rhi::Device &device) : device_(&device) {}

  void preload();
  // Records target extent; GPU targets allocate lazily on first render().
  void prepare(auroreengine::rhi::Extent2D extent);
  [[nodiscard]] bool ready() const noexcept { return ready_ && extent_.width > 0 && extent_.height > 0; }

  // Records every pass outside any render pass. `source` must be shader
  // readable; the returned texture (the blurred frame) is too.
  auroreengine::rhi::TextureRef render(auroreengine::rhi::CommandList &cmd, auroreengine::rhi::TextureRef source,
                                       float lod, float milk = 0.0F);

private:
  struct OutputPush { float lod, milk; };
  struct ConePush { float step_u, step_v; };

  auroreengine::rhi::RenderTarget make_target(auroreengine::rhi::Extent2D extent,
                                              auroreengine::rhi::PixelFormat format, const char *name);
  void ensure_targets();
  void begin(auroreengine::rhi::CommandList &cmd, auroreengine::rhi::RenderTarget &target,
             auroreengine::rhi::Pipeline &pipe);

  auroreengine::rhi::Device *device_;
  auroreengine::rhi::Sampler sampler_;
  auroreengine::rhi::Pipeline pipe_copy_, pipe_cone_, pipe_output_;
  auroreengine::rhi::RenderTarget copy_h_, copy_v_, output_;
  std::array<auroreengine::rhi::RenderTarget, 4> levels_{};
  auroreengine::rhi::Extent2D extent_{};
  bool ready_{false};
  bool targets_allocated_{false};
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

constexpr auto kFormat = auroreengine::rhi::PixelFormat::RGBA16F;
constexpr auto kOutputFormat = auroreengine::rhi::PixelFormat::RGBA8Unorm;
constexpr auroreengine::rhi::Extent2D kBlurExtent{256, 144};
constexpr std::array<float, 4> kConeSteps{0.5F, 1.0F, 2.0F, 4.0F};

} // namespace

void FirmwareDialogBlur::preload() {
  namespace rhi = auroreengine::rhi;
  auto sampler = rhi::SamplerDesc::linear_clamp();
  sampler.mipmap_mode = rhi::MipmapMode::Nearest;
  sampler.max_lod = 0.0F;
  sampler_ = device_->create_sampler(sampler);

  const auto tex = [](std::uint32_t binding) {
    return rhi::BindingDesc{.binding = binding, .type = rhi::BindingType::Texture, .stages = rhi::ShaderStage::Fragment};
  };
  const auto make = [&](std::span<const std::uint32_t> frag, std::vector<rhi::BindingDesc> bindings,
                        std::uint32_t push_size, const char *name) {
    return device_->create_pipeline({
        .vertex = {.spirv = kVertSpv},
        .fragment = {.spirv = frag},
        .bindings = std::move(bindings),
        .push_constant_size = push_size,
        .push_constant_stages = rhi::ShaderStage::Fragment,
        .debug_name = name,
    });
  };
  pipe_copy_ = make(kCopySpv, {tex(0)}, 0, "Firmware Blur Screen Copy");
  pipe_cone_ = make(kConeSpv, {tex(0)}, sizeof(ConePush), "Firmware Blur Cone Filter");
  pipe_output_ = make(kOutputSpv, {tex(0), tex(1), tex(2), tex(3), tex(4)}, sizeof(OutputPush), "Firmware Blur Output");
  ready_ = true;
}

auroreengine::rhi::RenderTarget FirmwareDialogBlur::make_target(auroreengine::rhi::Extent2D extent,
                                                               auroreengine::rhi::PixelFormat format,
                                                               const char *name) {
  return device_->create_render_target({.extent = extent, .color_format = format,
                                        .color_load = auroreengine::rhi::LoadOp::DontCare, .debug_name = name});
}

void FirmwareDialogBlur::ensure_targets() {
  if (targets_allocated_ || !ready_ || extent_.width == 0 || extent_.height == 0) return;
  if (!copy_v_) {
    copy_v_ = make_target(kBlurExtent, kFormat, "Firmware Blur Copy V");
    for (auto &level : levels_) level = make_target(kBlurExtent, kFormat, "Firmware Blur Level");
  }
  copy_h_ = make_target({kBlurExtent.width, extent_.height}, kFormat, "Firmware Blur Copy H");
  output_ = make_target(extent_, kOutputFormat, "Firmware Blur Output");
  targets_allocated_ = true;
}

void FirmwareDialogBlur::prepare(auroreengine::rhi::Extent2D extent) {
  if (!ready_ || extent.width == 0 || extent.height == 0) return;
  extent_ = extent;
  copy_h_ = {};
  output_ = {};
  targets_allocated_ = false;
}

void FirmwareDialogBlur::begin(auroreengine::rhi::CommandList &cmd, auroreengine::rhi::RenderTarget &target,
                               auroreengine::rhi::Pipeline &pipe) {
  cmd.begin_pass(target);
  cmd.bind_pipeline(pipe);
}

auroreengine::rhi::TextureRef FirmwareDialogBlur::render(auroreengine::rhi::CommandList &cmd,
                                                         auroreengine::rhi::TextureRef source, float lod,
                                                         float milk) {
  if (!ready()) return source;
  ensure_targets();
  if (!targets_allocated_) return source;
  begin(cmd, copy_h_, pipe_copy_);
  cmd.bind_texture(0, source, sampler_);
  cmd.draw(3);
  cmd.end_pass();
  begin(cmd, copy_v_, pipe_copy_);
  cmd.bind_texture(0, copy_h_.color(), sampler_);
  cmd.draw(3);
  cmd.end_pass();
  for (std::size_t i = 0; i < 4; ++i) {
    begin(cmd, levels_[i], pipe_cone_);
    cmd.bind_texture(0, i == 0 ? copy_v_.color() : levels_[i - 1].color(), sampler_);
    cmd.push_constants(ConePush{kConeSteps[i] / static_cast<float>(kBlurExtent.width),
                                kConeSteps[i] / static_cast<float>(kBlurExtent.height)});
    cmd.draw(3);
    cmd.end_pass();
  }
  begin(cmd, output_, pipe_output_);
  cmd.bind_texture(0, source, sampler_);
  for (std::uint32_t i = 0; i < 4; ++i) cmd.bind_texture(i + 1, levels_[i].color(), sampler_);
  cmd.push_constants(OutputPush{std::clamp(lod, 0.0F, 6.0F), std::clamp(milk, 0.0F, 1.0F)});
  cmd.draw(3);
  cmd.end_pass();
  return output_.color();
}

} // namespace openxmb::xmb
