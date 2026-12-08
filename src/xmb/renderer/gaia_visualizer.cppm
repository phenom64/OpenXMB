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
#include <stdexcept>
#include <string>
#include <vector>

export module openxmb.xmb.gaia_visualizer;

import auroreengine;
import vulkan_hpp;
import vma;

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
  vk::Extent2D extent{1920, 1080};
};

class GaiaVisualizer {
public:
  GaiaVisualizer(vk::Device device, vma::Allocator allocator,
                 std::filesystem::path asset_dir);
  ~GaiaVisualizer() = default;

  void preload(const std::vector<vk::RenderPass> &render_passes,
               vk::SampleCountFlagBits sample_count,
               vk::PipelineCache pipeline_cache = {});

  // Uploads cubemap textures once on the first command buffer submission.
  void ensure_uploaded(vk::CommandBuffer cmd);

  // Renders full-screen Earth-from-space scene inside backgroundRenderPass.
  void render(vk::CommandBuffer cmd, vk::RenderPass render_pass,
              const GaiaRenderInput &input);

  [[nodiscard]] bool ready() const noexcept { return ready_ && textures_ready_; }
  static constexpr int preset_count = 6;

private:
  void render_geo(vk::CommandBuffer cmd, vk::Pipeline pipeline, const GaiaRenderInput &input,
                  const GaiaGeoView &geo, float t, float aspect);
  struct CubemapTexture {
    vma::UniqueImage image;
    vma::UniqueAllocation allocation;
    vk::UniqueImageView view;
    vma::UniqueBuffer staging_buf;
    vma::UniqueAllocation staging_alloc;
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t mip_levels{1};
    bool has_staging{false};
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

  bool load_cubemap_from_disk(const std::string &prefix, CubemapTexture &out);
  void upload_cubemap(vk::CommandBuffer cmd, CubemapTexture &tex);

  vk::Device device_;
  vma::Allocator allocator_;
  std::filesystem::path asset_dir_;

  vk::UniqueSampler cubemap_sampler_;
  vk::UniqueDescriptorSetLayout dsl_;
  vk::UniquePipelineLayout pipeline_layout_;
  vk::UniqueDescriptorPool pool_;
  vk::DescriptorSet descriptor_set_{};
  auroreengine::UniquePipelineMap pipelines_;

  CubemapTexture ground_;
  CubemapTexture clouds_;
  CubemapTexture specular_;

  bool ready_{false};
  bool textures_ready_{false};
  std::uint32_t staging_retire_countdown_{0};
};

} // namespace openxmb::xmb

namespace openxmb::xmb {
namespace {

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr char kGaiaVertBytes[] = {
#embed "shaders/firmware_fullscreen.vert.spv"
};
constexpr char kGaiaFragBytes[] = {
#embed "shaders/gaia_earth.frag.spv"
};
#pragma clang diagnostic pop

constexpr auto kGaiaVertSpv = auroreengine::convert<std::to_array(kGaiaVertBytes), std::uint32_t>();
constexpr auto kGaiaFragSpv = auroreengine::convert<std::to_array(kGaiaFragBytes), std::uint32_t>();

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

GaiaVisualizer::GaiaVisualizer(vk::Device device, vma::Allocator allocator,
                               std::filesystem::path asset_dir)
    : device_(device), allocator_(allocator), asset_dir_(std::move(asset_dir)) {}

bool GaiaVisualizer::load_cubemap_from_disk(const std::string &prefix,
                                            CubemapTexture &out) {
  std::array<std::vector<std::uint8_t>, 6> face_pixels{};
  std::uint32_t face_w = 0;
  std::uint32_t face_h = 0;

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
    if (!rgba) {
      spdlog::warn("GaiaVisualizer: failed to convert {} to RGBA32", path.string());
      return false;
    }
    if (face == 0) {
      face_w = static_cast<std::uint32_t>(rgba->w);
      face_h = static_cast<std::uint32_t>(rgba->h);
    } else if (static_cast<std::uint32_t>(rgba->w) != face_w ||
               static_cast<std::uint32_t>(rgba->h) != face_h) {
      spdlog::warn("GaiaVisualizer: mismatched face dimensions in {}", path.string());
      return false;
    }
    const std::size_t row_bytes = static_cast<std::size_t>(face_w) * 4u;
    face_pixels[face].resize(row_bytes * face_h);
    const auto *src = static_cast<const std::uint8_t *>(rgba->pixels);
    for (std::uint32_t y = 0; y < face_h; ++y) {
      std::memcpy(face_pixels[face].data() + y * row_bytes,
                  src + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba->pitch),
                  row_bytes);
    }
  }

  const std::uint32_t mip_levels =
      static_cast<std::uint32_t>(std::floor(std::log2(std::max(face_w, face_h)))) + 1u;
  const vk::DeviceSize face_size = static_cast<vk::DeviceSize>(face_w) * face_h * 4u;
  const vk::DeviceSize total_size = face_size * 6u;

  vk::ImageCreateInfo img_ci{};
  img_ci.flags = vk::ImageCreateFlagBits::eCubeCompatible;
  img_ci.imageType = vk::ImageType::e2D;
  img_ci.format = vk::Format::eR8G8B8A8Unorm;
  img_ci.extent = vk::Extent3D{face_w, face_h, 1u};
  img_ci.mipLevels = mip_levels;
  img_ci.arrayLayers = 6u;
  img_ci.samples = vk::SampleCountFlagBits::e1;
  img_ci.tiling = vk::ImageTiling::eOptimal;
  img_ci.usage = vk::ImageUsageFlagBits::eTransferDst |
                 vk::ImageUsageFlagBits::eTransferSrc |
                 vk::ImageUsageFlagBits::eSampled;
  img_ci.initialLayout = vk::ImageLayout::eUndefined;

  vma::AllocationCreateInfo img_ai{};
  img_ai.usage = vma::MemoryUsage::eAutoPreferDevice;
  auto [img, alloc] = allocator_.createImageUnique(img_ci, img_ai);

  vk::ImageViewCreateInfo view_ci{};
  view_ci.image = img.get();
  view_ci.viewType = vk::ImageViewType::eCube;
  view_ci.format = vk::Format::eR8G8B8A8Unorm;
  view_ci.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0u, mip_levels, 0u, 6u};
  auto view = device_.createImageViewUnique(view_ci);

  vk::BufferCreateInfo buf_ci{};
  buf_ci.size = total_size;
  buf_ci.usage = vk::BufferUsageFlagBits::eTransferSrc;
  vma::AllocationCreateInfo buf_ai{};
  buf_ai.usage = vma::MemoryUsage::eAuto;
  buf_ai.flags = vma::AllocationCreateFlagBits::eHostAccessSequentialWrite |
                 vma::AllocationCreateFlagBits::eMapped;
  vma::AllocationInfo mapped{};
  auto [sbuf, salloc] = allocator_.createBufferUnique(buf_ci, buf_ai, &mapped);
  auto *dst = static_cast<std::uint8_t *>(mapped.pMappedData);
  for (int face = 0; face < 6; ++face) {
    std::memcpy(dst + static_cast<std::size_t>(face) * face_size,
                face_pixels[face].data(), static_cast<std::size_t>(face_size));
  }
  allocator_.flushAllocation(salloc.get(), 0, total_size);

  out.image = std::move(img);
  out.allocation = std::move(alloc);
  out.view = std::move(view);
  out.staging_buf = std::move(sbuf);
  out.staging_alloc = std::move(salloc);
  out.width = face_w;
  out.height = face_h;
  out.mip_levels = mip_levels;
  out.has_staging = true;
  out.uploaded = false;
  return true;
}

void GaiaVisualizer::upload_cubemap(vk::CommandBuffer cmd, CubemapTexture &tex) {
  if (tex.uploaded || !tex.has_staging) return;

  // Transition all 6 layers x all mip levels to TransferDstOptimal
  vk::ImageMemoryBarrier to_dst{};
  to_dst.oldLayout = vk::ImageLayout::eUndefined;
  to_dst.newLayout = vk::ImageLayout::eTransferDstOptimal;
  to_dst.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
  to_dst.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
  to_dst.image = tex.image.get();
  to_dst.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0u, tex.mip_levels, 0u, 6u};
  to_dst.srcAccessMask = {};
  to_dst.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
  cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                      vk::PipelineStageFlagBits::eTransfer,
                      {}, nullptr, nullptr, to_dst);

  // Copy mip 0 for all 6 faces
  const vk::DeviceSize face_bytes = static_cast<vk::DeviceSize>(tex.width) * tex.height * 4u;
  std::array<vk::BufferImageCopy, 6> copies{};
  for (std::uint32_t face = 0; face < 6; ++face) {
    copies[face].bufferOffset = face_bytes * face;
    copies[face].imageSubresource = {vk::ImageAspectFlagBits::eColor, 0u, face, 1u};
    copies[face].imageExtent = vk::Extent3D{tex.width, tex.height, 1u};
  }
  cmd.copyBufferToImage(tex.staging_buf.get(), tex.image.get(),
                        vk::ImageLayout::eTransferDstOptimal, copies);

  // Generate mipmaps across all 6 faces via vkCmdBlitImage for silky anti-aliased continents
  std::int32_t mip_w = static_cast<std::int32_t>(tex.width);
  std::int32_t mip_h = static_cast<std::int32_t>(tex.height);
  for (std::uint32_t mip = 1; mip < tex.mip_levels; ++mip) {
    vk::ImageMemoryBarrier to_src{};
    to_src.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    to_src.newLayout = vk::ImageLayout::eTransferSrcOptimal;
    to_src.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
    to_src.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
    to_src.image = tex.image.get();
    to_src.subresourceRange = {vk::ImageAspectFlagBits::eColor, mip - 1u, 1u, 0u, 6u};
    to_src.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
    to_src.dstAccessMask = vk::AccessFlagBits::eTransferRead;
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                        vk::PipelineStageFlagBits::eTransfer,
                        {}, nullptr, nullptr, to_src);

    const std::int32_t next_w = std::max(1, mip_w / 2);
    const std::int32_t next_h = std::max(1, mip_h / 2);
    vk::ImageBlit blit{};
    blit.srcOffsets[0] = vk::Offset3D{0, 0, 0};
    blit.srcOffsets[1] = vk::Offset3D{mip_w, mip_h, 1};
    blit.srcSubresource = {vk::ImageAspectFlagBits::eColor, mip - 1u, 0u, 6u};
    blit.dstOffsets[0] = vk::Offset3D{0, 0, 0};
    blit.dstOffsets[1] = vk::Offset3D{next_w, next_h, 1};
    blit.dstSubresource = {vk::ImageAspectFlagBits::eColor, mip, 0u, 6u};
    cmd.blitImage(tex.image.get(), vk::ImageLayout::eTransferSrcOptimal,
                  tex.image.get(), vk::ImageLayout::eTransferDstOptimal,
                  blit, vk::Filter::eLinear);

    vk::ImageMemoryBarrier to_read{};
    to_read.oldLayout = vk::ImageLayout::eTransferSrcOptimal;
    to_read.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    to_read.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
    to_read.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
    to_read.image = tex.image.get();
    to_read.subresourceRange = {vk::ImageAspectFlagBits::eColor, mip - 1u, 1u, 0u, 6u};
    to_read.srcAccessMask = vk::AccessFlagBits::eTransferRead;
    to_read.dstAccessMask = vk::AccessFlagBits::eShaderRead;
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                        vk::PipelineStageFlagBits::eFragmentShader,
                        {}, nullptr, nullptr, to_read);

    mip_w = next_w;
    mip_h = next_h;
  }

  // Transition final mip to ShaderReadOnlyOptimal
  vk::ImageMemoryBarrier last_read{};
  last_read.oldLayout = vk::ImageLayout::eTransferDstOptimal;
  last_read.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
  last_read.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
  last_read.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
  last_read.image = tex.image.get();
  last_read.subresourceRange = {vk::ImageAspectFlagBits::eColor, tex.mip_levels - 1u, 1u, 0u, 6u};
  last_read.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
  last_read.dstAccessMask = vk::AccessFlagBits::eShaderRead;
  cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                      vk::PipelineStageFlagBits::eFragmentShader,
                      {}, nullptr, nullptr, last_read);

  tex.uploaded = true;
}

void GaiaVisualizer::preload(const std::vector<vk::RenderPass> &render_passes,
                             vk::SampleCountFlagBits sample_count,
                             vk::PipelineCache pipeline_cache) {
  if (render_passes.empty()) return;

  if (!textures_ready_) {
    if (!load_cubemap_from_disk("ground", ground_) ||
        !load_cubemap_from_disk("clouds", clouds_) ||
        !load_cubemap_from_disk("specular", specular_)) {
      spdlog::warn("GaiaVisualizer: cubemap textures not found in {}", asset_dir_.string());
      textures_ready_ = false;
      return;
    }

    vk::SamplerCreateInfo samp_ci{};
    samp_ci.magFilter = vk::Filter::eLinear;
    samp_ci.minFilter = vk::Filter::eLinear;
    samp_ci.mipmapMode = vk::SamplerMipmapMode::eLinear;
    samp_ci.addressModeU = vk::SamplerAddressMode::eClampToEdge;
    samp_ci.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    samp_ci.addressModeW = vk::SamplerAddressMode::eClampToEdge;
    samp_ci.maxLod = 12.0F;
    cubemap_sampler_ = device_.createSamplerUnique(samp_ci);

    std::array<vk::DescriptorSetLayoutBinding, 3> bindings{};
    for (std::uint32_t i = 0; i < 3; ++i) {
      bindings[i] = {i, vk::DescriptorType::eCombinedImageSampler, 1u,
                     vk::ShaderStageFlagBits::eFragment};
    }
    dsl_ = device_.createDescriptorSetLayoutUnique({{}, bindings});

    vk::PushConstantRange pcr{vk::ShaderStageFlagBits::eFragment, 0u, sizeof(PushConstants)};
    pipeline_layout_ = device_.createPipelineLayoutUnique({{}, 1u, &dsl_.get(), 1u, &pcr});

    vk::DescriptorPoolSize pool_size{vk::DescriptorType::eCombinedImageSampler, 3u};
    pool_ = device_.createDescriptorPoolUnique({{}, 1u, 1u, &pool_size});
    descriptor_set_ = device_.allocateDescriptorSets({pool_.get(), 1u, &dsl_.get()})[0];

    std::array<vk::DescriptorImageInfo, 3> img_infos{{
        {cubemap_sampler_.get(), ground_.view.get(), vk::ImageLayout::eShaderReadOnlyOptimal},
        {cubemap_sampler_.get(), clouds_.view.get(), vk::ImageLayout::eShaderReadOnlyOptimal},
        {cubemap_sampler_.get(), specular_.view.get(), vk::ImageLayout::eShaderReadOnlyOptimal},
    }};
    std::array<vk::WriteDescriptorSet, 3> writes{};
    for (std::uint32_t i = 0; i < 3; ++i) {
      writes[i] = {descriptor_set_, i, 0u, 1u, vk::DescriptorType::eCombinedImageSampler,
                   &img_infos[i]};
    }
    device_.updateDescriptorSets(writes, {});
    textures_ready_ = true;
  }

  auto vert_mod = device_.createShaderModuleUnique({{}, kGaiaVertSpv});
  auto frag_mod = device_.createShaderModuleUnique({{}, kGaiaFragSpv});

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
      throw std::runtime_error("Failed to create GaiaVisualizer graphics pipeline");
    }
    pipelines_.emplace(rp, std::move(res.value));
  }
  ready_ = true;
}

void GaiaVisualizer::ensure_uploaded(vk::CommandBuffer cmd) {
  if (!textures_ready_) return;
  const bool had_pending = (ground_.has_staging && !ground_.uploaded) ||
                           (clouds_.has_staging && !clouds_.uploaded) ||
                           (specular_.has_staging && !specular_.uploaded);
  upload_cubemap(cmd, ground_);
  upload_cubemap(cmd, clouds_);
  upload_cubemap(cmd, specular_);
  if (had_pending) {
    // Wait a few frames so all in-flight command buffers finish reading the
    // staging buffers before freeing ~72 MiB of host-mapped memory.
    staging_retire_countdown_ = 4;
  } else if (staging_retire_countdown_ > 0) {
    --staging_retire_countdown_;
    if (staging_retire_countdown_ == 0) {
      auto release_staging = [](CubemapTexture &t) {
        t.staging_buf.reset();
        t.staging_alloc.reset();
        t.has_staging = false;
      };
      release_staging(ground_);
      release_staging(clouds_);
      release_staging(specular_);
    }
  }
}

void GaiaVisualizer::render(vk::CommandBuffer cmd, vk::RenderPass render_pass,
                            const GaiaRenderInput &input) {
  if (!ready()) return;
  auto it = pipelines_.find(render_pass);
  if (it == pipelines_.end()) return;

  const float t = static_cast<float>(input.time_seconds);
  const float aspect_ratio =
      static_cast<float>(std::max(1u, input.extent.width)) /
      static_cast<float>(std::max(1u, input.extent.height));
  if (input.geo) {
    render_geo(cmd, it->second.get(), input, *input.geo, t, aspect_ratio);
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

  const float aspect =
      static_cast<float>(std::max(1u, input.extent.width)) /
      static_cast<float>(std::max(1u, input.extent.height));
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

  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, it->second.get());
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_layout_.get(),
                         0u, descriptor_set_, {});
  cmd.pushConstants(pipeline_layout_.get(), vk::ShaderStageFlagBits::eFragment,
                    0u, sizeof(PushConstants), &pc);
  cmd.draw(3u, 1u, 0u, 0u);
}

void GaiaVisualizer::render_geo(vk::CommandBuffer cmd, vk::Pipeline pipeline,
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

  cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
  cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_layout_.get(),
                         0u, descriptor_set_, {});
  cmd.pushConstants(pipeline_layout_.get(), vk::ShaderStageFlagBits::eFragment,
                    0u, sizeof(PushConstants), &pc);
  cmd.draw(3u, 1u, 0u, 0u);
}

} // namespace openxmb::xmb
