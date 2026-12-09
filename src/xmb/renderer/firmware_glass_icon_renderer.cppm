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
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

export module openxmb.xmb.firmware_glass_icon_renderer;

import auroreengine;
import glm;

export namespace openxmb::xmb {

class FirmwareGlassIconRenderer {
public:
  explicit FirmwareGlassIconRenderer(auroreengine::rhi::Device &device) : device_(&device) {}
  ~FirmwareGlassIconRenderer() = default;

  void preload(std::span<const auroreengine::rhi::PassRef> passes);

  // Starts recording icons into `cmd` (inside the shell pass) for this frame.
  void begin_frame(const auroreengine::rhi::CommandList &cmd,
                   auroreengine::rhi::TextureRef background,
                   auroreengine::rhi::TextureRef ambient,
                   auroreengine::rhi::TextureRef environment) noexcept;

  void set_color_scale(float scale) noexcept { color_scale_ = scale; }
  // ICONS.mnu of the current (blended) scene.
  void set_scene_icons(const FirmwareIconParams &icons) noexcept { icons_ = icons; }

  void render_current(auroreengine::rhi::TextureRef normal_map, float x, float y,
                      float scale_x, float scale_y, glm::vec4 color) noexcept;

  void render(auroreengine::rhi::CommandList &cmd, auroreengine::rhi::TextureRef normal_map,
              float x, float y, float scale_x, float scale_y, glm::vec4 color) noexcept;

  [[nodiscard]] bool ready() const noexcept { return static_cast<bool>(pipeline_); }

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

  auroreengine::rhi::Device *device_;
  auroreengine::rhi::Sampler sampler_;
  auroreengine::rhi::Pipeline pipeline_;

  std::optional<auroreengine::rhi::CommandList> current_cmd_;
  float color_scale_{1.0F};
  FirmwareIconParams icons_{};
  auroreengine::rhi::TextureRef background_{};
  auroreengine::rhi::TextureRef ambient_{};
  auroreengine::rhi::TextureRef environment_{};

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
    glass->render_current(auroreengine::rhi::texture_ref(normal_map), x, y, scale_x, scale_y, color);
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

void FirmwareGlassIconRenderer::preload(std::span<const auroreengine::rhi::PassRef> passes) {
  namespace rhi = auroreengine::rhi;
  if (passes.empty()) {
    throw std::invalid_argument("FirmwareGlassIconRenderer requires a render pass");
  }
  if (!pipeline_) {
    auto sampler = rhi::SamplerDesc::linear_clamp();
    sampler.max_lod = 0.0F; // base level only, as calibrated
    sampler_ = device_->create_sampler(sampler);
    rhi::PipelineDesc desc{
        .vertex = {.spirv = kGlassVertSpv},
        .fragment = {.spirv = kGlassFragSpv},
        .push_constant_size = sizeof(PushConstants),
        .topology = rhi::Topology::TriangleStrip,
        .blend = rhi::BlendState::premultiplied_alpha(),
        .debug_name = "Firmware Glass Icon",
    };
    for (std::uint32_t i = 0; i < 4; ++i)
      desc.bindings.push_back({.binding = i, .type = rhi::BindingType::Texture, .stages = rhi::ShaderStage::Fragment});
    pipeline_ = device_->create_pipeline(std::move(desc));
  }
  pipeline_.prepare(passes);
}

void FirmwareGlassIconRenderer::begin_frame(const auroreengine::rhi::CommandList &cmd,
                                            auroreengine::rhi::TextureRef background,
                                            auroreengine::rhi::TextureRef ambient,
                                            auroreengine::rhi::TextureRef environment) noexcept {
  current_cmd_ = cmd;
  color_scale_ = 1.0F;
  background_ = background;
  ambient_ = ambient;
  environment_ = environment;
}

void FirmwareGlassIconRenderer::render_current(auroreengine::rhi::TextureRef normal_map,
                                               float x, float y,
                                               float scale_x, float scale_y,
                                               glm::vec4 color) noexcept {
  if (!current_cmd_ || color_scale_ <= 0.001F) {
    return;
  }
  render(*current_cmd_, normal_map, x, y, scale_x, scale_y,
         glm::vec4(color.r, color.g, color.b, color.a * color_scale_));
}

void FirmwareGlassIconRenderer::render(auroreengine::rhi::CommandList &cmd,
                                       auroreengine::rhi::TextureRef normal_map,
                                       float x, float y,
                                       float scale_x, float scale_y,
                                       glm::vec4 color) noexcept {
  if (!pipeline_ || !normal_map || !cmd.pass()) {
    return;
  }
  const auto extent = cmd.extent();
  const float aspect_ = extent.width > 0 && extent.height > 0
                            ? static_cast<float>(extent.width) / static_cast<float>(extent.height)
                            : 16.0F / 9.0F;
  cmd.bind_pipeline(pipeline_);
  cmd.bind_texture(0, normal_map, sampler_);
  cmd.bind_texture(1, ambient_ ? ambient_ : normal_map, sampler_);
  cmd.bind_texture(2, environment_ ? environment_ : normal_map, sampler_);
  cmd.bind_texture(3, background_ ? background_ : normal_map, sampler_);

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
  try {
    cmd.push_constants(push);
    cmd.draw(4);
  } catch (const std::exception &) {
    // Icons are decorative: a failed draw must not abort the frame.
  }
}

} // namespace openxmb::xmb
