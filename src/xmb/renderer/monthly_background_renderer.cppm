module;

#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

#include "openxmb/xmb/background.hpp"

export module openxmb.xmb.monthly_background_renderer;

import auroreengine;

export namespace openxmb::xmb {

class MonthlyBackgroundRenderer {
public:
  explicit MonthlyBackgroundRenderer(auroreengine::rhi::Device &device)
      : device_(&device) {}

  void preload(std::span<const auroreengine::rhi::PassRef> passes);
  void render(auroreengine::rhi::CommandList &cmd,
              const BackgroundGradient &gradient,
              std::array<float, 4> boot = {1.0F, 1.0F, 1.0F, 0.0F},
              const BackgroundGradient *startup = nullptr);

  [[nodiscard]] bool pipelines_ready() const noexcept {
    return static_cast<bool>(pipeline_);
  }

  struct PushConstants {
    std::array<float, 4> top_and_night{};
    std::array<float, 4> bottom_and_reserved{};
    std::array<float, 4> boot{};
    std::array<float, 4> modes{};
    std::array<float, 4> startup_top{};
    std::array<float, 4> startup_bottom{};
  };

private:
  auroreengine::rhi::Device *device_;
  auroreengine::rhi::Pipeline pipeline_;
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

static_assert(sizeof(MonthlyBackgroundRenderer::PushConstants) ==
              sizeof(float) * 24);

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kMonthlyBackgroundVertexBytes[] = {
#embed "shaders/monthly_background.vert.spv"
};
constexpr char kMonthlyBackgroundFragmentBytes[] = {
#embed "shaders/monthly_background.frag.spv"
};
#pragma clang diagnostic pop

constexpr std::array kMonthlyBackgroundVertexShader =
    auroreengine::convert<std::to_array(kMonthlyBackgroundVertexBytes),
                         std::uint32_t>();
constexpr std::array kMonthlyBackgroundFragmentShader =
    auroreengine::convert<std::to_array(kMonthlyBackgroundFragmentBytes),
                         std::uint32_t>();

} // namespace

void MonthlyBackgroundRenderer::preload(
    std::span<const auroreengine::rhi::PassRef> passes) {
  namespace rhi = auroreengine::rhi;
  if (passes.empty()) {
    throw std::invalid_argument(
        "OpenXMB monthly background preload requires a render pass");
  }
  if (!pipeline_) {
    pipeline_ = device_->create_pipeline({
        .vertex = {.spirv = kMonthlyBackgroundVertexShader},
        .fragment = {.spirv = kMonthlyBackgroundFragmentShader},
        .push_constant_size = sizeof(PushConstants),
        .push_constant_stages = rhi::ShaderStage::Fragment,
        .debug_name = "OpenXMB Monthly Background",
    });
  }
  pipeline_.prepare(passes);
}

void MonthlyBackgroundRenderer::render(
    auroreengine::rhi::CommandList &cmd, const BackgroundGradient &gradient,
    std::array<float, 4> boot, const BackgroundGradient *startup) {
  if (!pipeline_) {
    throw std::logic_error(
        "OpenXMB monthly background draw requested before pipeline preload");
  }
  cmd.set_viewport_scissor(cmd.extent());
  cmd.bind_pipeline(pipeline_);

  PushConstants constants{
      .top_and_night = {gradient.top_rgb[0], gradient.top_rgb[1],
                        gradient.top_rgb[2], gradient.night_day_blend},
      .bottom_and_reserved = {gradient.bottom_rgb[0], gradient.bottom_rgb[1],
                              gradient.bottom_rgb[2], gradient.direct_gradient_span},
      .boot = boot,
      .modes = {gradient.music_mix,0,0,0},
  };
  const auto &standard = startup ? *startup : gradient;
  constants.startup_top = {standard.top_rgb[0], standard.top_rgb[1], standard.top_rgb[2], 0.0F};
  constants.startup_bottom = {standard.bottom_rgb[0], standard.bottom_rgb[1], standard.bottom_rgb[2], 0.0F};
  cmd.push_constants(constants);
  cmd.draw(3);
}

} // namespace openxmb::xmb
