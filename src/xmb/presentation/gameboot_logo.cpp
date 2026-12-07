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
#include "openxmb/xmb/gameboot_logo.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <zlib.h>

namespace openxmb::xmb {
namespace {

constexpr std::size_t kMaxRcoBytes = 4U * 1024U * 1024U;
constexpr std::size_t kMaxGimBytes = 2U * 1024U * 1024U;
constexpr std::uint32_t kMaxLogoDim = 2048U;

[[nodiscard]] bool iequals(std::string_view a, std::string_view b) noexcept {
  if(a.size() != b.size()) return false;
  for(std::size_t i = 0; i < a.size(); ++i) {
    const auto ca = static_cast<unsigned char>(a[i]);
    const auto cb = static_cast<unsigned char>(b[i]);
    if(std::tolower(ca) != std::tolower(cb)) return false;
  }
  return true;
}

[[nodiscard]] std::uint16_t read_be16(std::span<const std::uint8_t> buf, std::size_t off) noexcept {
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(buf[off]) << 8) | buf[off + 1]);
}

[[nodiscard]] std::uint32_t read_be32(std::span<const std::uint8_t> buf, std::size_t off) noexcept {
  return (static_cast<std::uint32_t>(buf[off]) << 24) |
         (static_cast<std::uint32_t>(buf[off + 1]) << 16) |
         (static_cast<std::uint32_t>(buf[off + 2]) << 8) |
         static_cast<std::uint32_t>(buf[off + 3]);
}

[[nodiscard]] std::uint16_t read_le16(std::span<const std::uint8_t> buf, std::size_t off) noexcept {
  return static_cast<std::uint16_t>(buf[off] | (static_cast<std::uint16_t>(buf[off + 1]) << 8));
}

[[nodiscard]] std::uint32_t read_le32(std::span<const std::uint8_t> buf, std::size_t off) noexcept {
  return static_cast<std::uint32_t>(buf[off]) |
         (static_cast<std::uint32_t>(buf[off + 1]) << 8) |
         (static_cast<std::uint32_t>(buf[off + 2]) << 16) |
         (static_cast<std::uint32_t>(buf[off + 3]) << 24);
}

[[nodiscard]] std::optional<std::vector<std::uint8_t>> inflate_zlib_at(
    std::span<const std::uint8_t> data, std::size_t offset) {
  if(offset + 2 >= data.size()) return std::nullopt;
  const std::uint8_t cmf = data[offset];
  const std::uint8_t flg = data[offset + 1];
  if((cmf & 0x0FU) != 8U || ((cmf >> 4) > 7U)) return std::nullopt;
  if(((static_cast<std::uint16_t>(cmf) << 8) | flg) % 31U != 0U) return std::nullopt;

  z_stream stream{};
  stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data.data() + offset));
  stream.avail_in = static_cast<uInt>(std::min<std::size_t>(data.size() - offset, std::numeric_limits<uInt>::max()));
  if(inflateInit(&stream) != Z_OK) return std::nullopt;

  std::vector<std::uint8_t> out;
  std::array<std::uint8_t, 16384> chunk{};
  int status = Z_OK;
  while(status == Z_OK) {
    stream.next_out = chunk.data();
    stream.avail_out = static_cast<uInt>(chunk.size());
    status = inflate(&stream, Z_NO_FLUSH);
    const std::size_t produced = chunk.size() - stream.avail_out;
    if(out.size() + produced > kMaxGimBytes) {
      inflateEnd(&stream);
      return std::nullopt;
    }
    out.insert(out.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(produced));
  }
  inflateEnd(&stream);
  if(status != Z_STREAM_END || out.size() < 64U) return std::nullopt;
  return out;
}

void unpack_rgb565(std::uint16_t c, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) noexcept {
  const std::uint8_t r5 = static_cast<std::uint8_t>((c >> 11) & 0x1FU);
  const std::uint8_t g6 = static_cast<std::uint8_t>((c >> 5) & 0x3FU);
  const std::uint8_t b5 = static_cast<std::uint8_t>(c & 0x1FU);
  r = static_cast<std::uint8_t>((r5 << 3) | (r5 >> 2));
  g = static_cast<std::uint8_t>((g6 << 2) | (g6 >> 4));
  b = static_cast<std::uint8_t>((b5 << 3) | (b5 >> 2));
}

[[nodiscard]] std::optional<DecodedGamebootLogo> decode_dxt3(
    std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height) {
  if(width == 0 || height == 0 || (width % 4U) != 0U || (height % 4U) != 0U) return std::nullopt;
  const std::size_t blocks_x = width / 4U;
  const std::size_t blocks_y = height / 4U;
  const std::size_t required = blocks_x * blocks_y * 16U;
  if(pixels.size() < required) return std::nullopt;

  DecodedGamebootLogo logo;
  logo.width = width;
  logo.height = height;
  logo.rgba.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U);

  std::size_t block_off = 0;
  for(std::uint32_t by = 0; by < height; by += 4U) {
    for(std::uint32_t bx = 0; bx < width; bx += 4U) {
      const auto block = pixels.subspan(block_off, 16U);
      block_off += 16U;

      // DXT3 8-byte explicit 4-bit alpha block + 8-byte RGB565 color block
      const std::uint16_t c0 = read_le16(block, 8);
      const std::uint16_t c1 = read_le16(block, 10);
      std::array<std::array<std::uint8_t, 3>, 4> c_lut{};
      unpack_rgb565(c0, c_lut[0][0], c_lut[0][1], c_lut[0][2]);
      unpack_rgb565(c1, c_lut[1][0], c_lut[1][1], c_lut[1][2]);
      for(int ch = 0; ch < 3; ++ch) {
        c_lut[2][ch] = static_cast<std::uint8_t>((2 * static_cast<int>(c_lut[0][ch]) + static_cast<int>(c_lut[1][ch])) / 3);
        c_lut[3][ch] = static_cast<std::uint8_t>((static_cast<int>(c_lut[0][ch]) + 2 * static_cast<int>(c_lut[1][ch])) / 3);
      }
      const std::uint32_t color_bits = read_le32(block, 12);

      for(std::uint32_t py = 0; py < 4U; ++py) {
        for(std::uint32_t px = 0; px < 4U; ++px) {
          const unsigned p_idx = py * 4U + px;
          const std::uint8_t a4 = static_cast<std::uint8_t>((block[p_idx / 2U] >> (4U * (p_idx % 2U))) & 0x0FU);
          const std::uint8_t a = static_cast<std::uint8_t>(a4 * 17U);
          const auto& rgb = c_lut[(color_bits >> (p_idx * 2U)) & 3U];
          const std::size_t dst = (static_cast<std::size_t>(by + py) * width + (bx + px)) * 4U;
          logo.rgba[dst + 0] = rgb[0];
          logo.rgba[dst + 1] = rgb[1];
          logo.rgba[dst + 2] = rgb[2];
          logo.rgba[dst + 3] = a;
        }
      }
    }
  }
  return logo;
}

[[nodiscard]] std::optional<DecodedGamebootLogo> decode_dxt5(
    std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height) {
  if(width == 0 || height == 0 || (width % 4U) != 0U || (height % 4U) != 0U) return std::nullopt;
  const std::size_t blocks_x = width / 4U;
  const std::size_t blocks_y = height / 4U;
  const std::size_t required = blocks_x * blocks_y * 16U;
  if(pixels.size() < required) return std::nullopt;

  DecodedGamebootLogo logo;
  logo.width = width;
  logo.height = height;
  logo.rgba.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U);

  std::size_t block_off = 0;
  for(std::uint32_t by = 0; by < height; by += 4U) {
    for(std::uint32_t bx = 0; bx < width; bx += 4U) {
      const auto block = pixels.subspan(block_off, 16U);
      block_off += 16U;

      // DXT5 8-byte interpolated alpha block
      std::array<std::uint8_t, 8> a_lut{};
      a_lut[0] = block[0];
      a_lut[1] = block[1];
      if(a_lut[0] > a_lut[1]) {
        for(int i = 0; i < 6; ++i) {
          a_lut[static_cast<std::size_t>(2 + i)] = static_cast<std::uint8_t>(
              ((6 - i) * static_cast<int>(a_lut[0]) + (1 + i) * static_cast<int>(a_lut[1])) / 7);
        }
      } else {
        for(int i = 0; i < 4; ++i) {
          a_lut[static_cast<std::size_t>(2 + i)] = static_cast<std::uint8_t>(
              ((4 - i) * static_cast<int>(a_lut[0]) + (1 + i) * static_cast<int>(a_lut[1])) / 5);
        }
        a_lut[6] = 0;
        a_lut[7] = 255;
      }
      std::uint64_t alpha_bits = 0;
      for(int i = 0; i < 6; ++i) {
        alpha_bits |= static_cast<std::uint64_t>(block[static_cast<std::size_t>(2 + i)]) << (8 * i);
      }

      // DXT5 8-byte RGB565 color block
      const std::uint16_t c0 = read_le16(block, 8);
      const std::uint16_t c1 = read_le16(block, 10);
      std::array<std::array<std::uint8_t, 3>, 4> c_lut{};
      unpack_rgb565(c0, c_lut[0][0], c_lut[0][1], c_lut[0][2]);
      unpack_rgb565(c1, c_lut[1][0], c_lut[1][1], c_lut[1][2]);
      for(int ch = 0; ch < 3; ++ch) {
        c_lut[2][ch] = static_cast<std::uint8_t>((2 * static_cast<int>(c_lut[0][ch]) + static_cast<int>(c_lut[1][ch])) / 3);
        c_lut[3][ch] = static_cast<std::uint8_t>((static_cast<int>(c_lut[0][ch]) + 2 * static_cast<int>(c_lut[1][ch])) / 3);
      }
      const std::uint32_t color_bits = read_le32(block, 12);

      for(std::uint32_t py = 0; py < 4U; ++py) {
        for(std::uint32_t px = 0; px < 4U; ++px) {
          const unsigned p_idx = py * 4U + px;
          const std::uint8_t a = a_lut[(alpha_bits >> (p_idx * 3U)) & 7U];
          const auto& rgb = c_lut[(color_bits >> (p_idx * 2U)) & 3U];
          const std::size_t dst = (static_cast<std::size_t>(by + py) * width + (bx + px)) * 4U;
          logo.rgba[dst + 0] = rgb[0];
          logo.rgba[dst + 1] = rgb[1];
          logo.rgba[dst + 2] = rgb[2];
          logo.rgba[dst + 3] = a;
        }
      }
    }
  }
  return logo;
}

[[nodiscard]] std::optional<DecodedGamebootLogo> decode_be_gim(std::span<const std::uint8_t> gim) {
  if(gim.size() < 64U || std::memcmp(gim.data(), ".GIM1.00", 8) != 0) return std::nullopt;
  std::size_t pos = 16U;
  unsigned chunks = 0;
  while(pos + 16U <= gim.size() && ++chunks <= 64U) {
    const std::uint16_t cid = read_be16(gim, pos);
    const std::uint32_t csize = read_be32(gim, pos + 4);
    const std::uint32_t cnext = read_be32(gim, pos + 8);
    const std::uint32_t cdata = read_be32(gim, pos + 12);
    if(csize < 16U || csize > gim.size() - pos || cdata < 16U || cdata > csize) return std::nullopt;

    if(cid == 0x0004U) {
      const std::size_t ih = pos + cdata;
      if(ih + 48U > pos + csize) return std::nullopt;
      const std::uint16_t hdr_sz = read_be16(gim, ih + 0);
      const std::uint16_t fmt = read_be16(gim, ih + 4);
      const std::uint16_t order = read_be16(gim, ih + 6);
      const std::uint16_t w = read_be16(gim, ih + 8);
      const std::uint16_t h = read_be16(gim, ih + 10);
      const std::uint16_t offsets_off = read_be16(gim, ih + 26);
      const std::uint16_t pixels_off = read_be16(gim, ih + 30);
      if(w == 0 || h == 0 || w > kMaxLogoDim || h > kMaxLogoDim || order != 0) return std::nullopt;
      const std::size_t data_rel = std::max<std::size_t>({hdr_sz, offsets_off, pixels_off});
      if(ih + data_rel >= pos + csize) return std::nullopt;
      const auto pixels = gim.subspan(ih + data_rel, (pos + csize) - (ih + data_rel));
      // Sony GIM pixel formats: 3=RGBA8888, 9=DXT3 (used by PS3 custom_render_plugin.rco ps3logo), 10=DXT5
      if(fmt == 9U) return decode_dxt3(pixels, w, h);
      if(fmt == 10U) return decode_dxt5(pixels, w, h);
      if(fmt == 3U) {
        const std::size_t required = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4U;
        if(pixels.size() < required) return std::nullopt;
        DecodedGamebootLogo logo{w, h, {pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(required)}};
        return logo;
      }
      return std::nullopt;
    }

    if(cid == 0x0002U || cid == 0x0003U) {
      pos += cdata;
    } else if(cnext > 0U) {
      if(cnext > gim.size() - pos) break;
      pos += cnext;
    } else {
      break;
    }
  }
  return std::nullopt;
}

} // namespace

GamebootBrand resolve_gameboot_brand(std::string_view runner, std::string_view platform) noexcept {
  if(iequals(runner, "rpcs3") ||
     iequals(platform, "ps3") ||
     iequals(platform, "playstation 3") ||
     iequals(platform, "playstation3")) {
    return GamebootBrand::ps3;
  }
  if(iequals(runner, "pcsx2") ||
     iequals(platform, "ps2") ||
     iequals(platform, "playstation 2") ||
     iequals(platform, "playstation2")) {
    return GamebootBrand::ps2_native;
  }
  if(iequals(runner, "duckstation") ||
     iequals(platform, "ps1") ||
     iequals(platform, "psx") ||
     iequals(platform, "playstation") ||
     iequals(platform, "playstation 1") ||
     iequals(platform, "playstation1")) {
    return GamebootBrand::ps1_native;
  }
  return GamebootBrand::openxmb;
}

std::string_view gameboot_fallback_wordmark(GamebootBrand brand) noexcept {
  switch(brand) {
    case GamebootBrand::ps3:
      return "PLAYSTATION 3";
    case GamebootBrand::ps2_native:
    case GamebootBrand::ps1_native:
      return "";
    case GamebootBrand::openxmb:
    default:
      return "OpenXMB";
  }
}

std::optional<DecodedGamebootLogo> decode_ps3_gameboot_logo_rco(std::span<const std::uint8_t> rco_bytes) {
  if(rco_bytes.size() < 64U || rco_bytes.size() > kMaxRcoBytes) return std::nullopt;
  if(std::memcmp(rco_bytes.data(), "FRP\0", 4) != 0) return std::nullopt;

  std::optional<DecodedGamebootLogo> best;
  std::uint64_t best_area = 0;
  for(std::size_t i = 0; i + 2U < rco_bytes.size(); ++i) {
    if(rco_bytes[i] != 0x78U) continue;
    if(rco_bytes[i + 1] != 0xDAU && rco_bytes[i + 1] != 0x9CU && rco_bytes[i + 1] != 0x01U) continue;
    auto inflated = inflate_zlib_at(rco_bytes, i);
    if(!inflated) continue;
    auto logo = decode_be_gim(*inflated);
    if(!logo) continue;
    const std::uint64_t area = static_cast<std::uint64_t>(logo->width) * static_cast<std::uint64_t>(logo->height);
    if(area > best_area) {
      best_area = area;
      best = std::move(logo);
    }
  }
  return best;
}

std::optional<DecodedGamebootLogo> load_ps3_gameboot_logo_from_rco_file(const std::filesystem::path& rco_path) {
  std::error_code ec;
  if(rco_path.empty() || !std::filesystem::is_regular_file(rco_path, ec) || ec) return std::nullopt;
  const auto size = std::filesystem::file_size(rco_path, ec);
  if(ec || size < 64U || size > kMaxRcoBytes) return std::nullopt;
  std::ifstream input(rco_path, std::ios::binary);
  if(!input) return std::nullopt;
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  if(!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
    return std::nullopt;
  return decode_ps3_gameboot_logo_rco(bytes);
}

std::optional<std::filesystem::path> find_ps3_gameboot_rco(
    const std::vector<std::filesystem::path>& candidate_roots) {
  const std::filesystem::path rel = std::filesystem::path("dev_flash") / "vsh" / "resource" / "custom_render_plugin.rco";
  for(const auto& root : candidate_roots) {
    if(root.empty()) continue;
    std::error_code ec;
    if(std::filesystem::is_regular_file(root, ec) && !ec && root.filename() == "custom_render_plugin.rco")
      return root;
    const auto direct = root / rel;
    if(std::filesystem::is_regular_file(direct, ec) && !ec) return direct;
    const auto parent = root.parent_path() / rel;
    if(std::filesystem::is_regular_file(parent, ec) && !ec) return parent;
  }
  return std::nullopt;
}

std::optional<DecodedGamebootLogo> decode_ps2_gameboot_logo_sectors(
    std::span<const std::uint8_t> raw_sectors) {
  constexpr std::size_t kMinBytes = 384u * 64u;
  if(raw_sectors.size() < kMinBytes) return std::nullopt;

  const std::uint8_t key = raw_sectors[0];
  std::vector<std::uint8_t> dec(raw_sectors.size());
  std::size_t zero_count = 0;
  std::size_t bright_count = 0;
  for(std::size_t i = 0; i < raw_sectors.size(); ++i) {
    const std::uint8_t x = static_cast<std::uint8_t>(raw_sectors[i] ^ key);
    const std::uint8_t b = static_cast<std::uint8_t>((x >> 3) | (x << 5));
    dec[i] = b;
    if(i < kMinBytes) {
      if(b < 8u) ++zero_count;
      else if(b > 180u) ++bright_count;
    }
  }
  // A genuine PS2 sector-0 logo is ~65-85% pure black background with crisp bright strokes.
  if(zero_count < kMinBytes * 45u / 100u || bright_count < kMinBytes * 5u / 100u) {
    return std::nullopt;
  }

  auto vertical_diff = [&](std::uint32_t w, std::uint32_t h) -> double {
    if(static_cast<std::size_t>(w) * h > dec.size()) return 1e9;
    double sum = 0.0;
    for(std::uint32_t y = 0; y + 1 < h; ++y) {
      const std::size_t r0 = static_cast<std::size_t>(y) * w;
      const std::size_t r1 = static_cast<std::size_t>(y + 1) * w;
      for(std::uint32_t x = 0; x < w; ++x) {
        sum += std::abs(static_cast<int>(dec[r0 + x]) - static_cast<int>(dec[r1 + x]));
      }
    }
    return sum / static_cast<double>(static_cast<std::size_t>(w) * (h - 1));
  };

  // Standard Sony PS2 disc logo sizes: NTSC = 384x64, PAL = 344x71.
  const double d_ntsc = vertical_diff(384u, 64u);
  const double d_pal = vertical_diff(344u, 71u);
  const std::uint32_t src_w = (d_pal < d_ntsc) ? 344u : 384u;
  const std::uint32_t src_h = (d_pal < d_ntsc) ? 71u : 64u;
  if(std::min(d_ntsc, d_pal) > 35.0) return std::nullopt;

  // 4x contour-reconstructed upscale:
  // Sony's raw SD disc logo (384x64 / 344x71) has field-interlaced/dithered 1px
  // edge teeth. A separable Gaussian pre-filter (vertical de-interlace + gentle
  // horizontal smooth) converts those jagged edges into a smooth continuous
  // isocontour, then 4x Catmull-Rom + tight anti-aliased smoothstep extracts
  // razor-sharp vector-like curves at 1080p/4K with zero stair-stepping.
  std::vector<float> tmp(static_cast<std::size_t>(src_w) * src_h, 0.0f);
  std::vector<float> smooth(static_cast<std::size_t>(src_w) * src_h, 0.0f);
  auto dec_at = [&](int x, int y) -> float {
    const int cx = std::clamp(x, 0, static_cast<int>(src_w) - 1);
    const int cy = std::clamp(y, 0, static_cast<int>(src_h) - 1);
    return static_cast<float>(dec[static_cast<std::size_t>(cy) * src_w + static_cast<std::size_t>(cx)]) / 255.0f;
  };
  // Pass 1: 5-tap horizontal Gaussian (sigma ~ 0.95)
  constexpr std::array<float, 5> kH{0.055f, 0.245f, 0.400f, 0.245f, 0.055f};
  for(std::uint32_t y = 0; y < src_h; ++y) {
    for(std::uint32_t x = 0; x < src_w; ++x) {
      float s = 0.0f;
      for(int k = -2; k <= 2; ++k) s += dec_at(static_cast<int>(x) + k, static_cast<int>(y)) * kH[static_cast<std::size_t>(k + 2)];
      tmp[static_cast<std::size_t>(y) * src_w + x] = s;
    }
  }
  // Pass 2: 5-tap vertical Gaussian (sigma ~ 1.05, eliminates 1px interlaced comb teeth)
  constexpr std::array<float, 5> kV{0.075f, 0.240f, 0.370f, 0.240f, 0.075f};
  auto tmp_at = [&](int x, int y) -> float {
    const int cx = std::clamp(x, 0, static_cast<int>(src_w) - 1);
    const int cy = std::clamp(y, 0, static_cast<int>(src_h) - 1);
    return tmp[static_cast<std::size_t>(cy) * src_w + static_cast<std::size_t>(cx)];
  };
  for(std::uint32_t y = 0; y < src_h; ++y) {
    for(std::uint32_t x = 0; x < src_w; ++x) {
      float s = 0.0f;
      for(int k = -2; k <= 2; ++k) s += tmp_at(static_cast<int>(x), static_cast<int>(y) + k) * kV[static_cast<std::size_t>(k + 2)];
      smooth[static_cast<std::size_t>(y) * src_w + x] = s;
    }
  }

  auto cubic_w = [](float t) -> float {
    const float a = std::abs(t);
    if(a < 1.0f) return (1.5f * a - 2.5f) * a * a + 1.0f;
    if(a < 2.0f) return ((-0.5f * a + 2.5f) * a - 4.0f) * a + 2.0f;
    return 0.0f;
  };
  auto sm_at = [&](int x, int y) -> float {
    const int cx = std::clamp(x, 0, static_cast<int>(src_w) - 1);
    const int cy = std::clamp(y, 0, static_cast<int>(src_h) - 1);
    return smooth[static_cast<std::size_t>(cy) * src_w + static_cast<std::size_t>(cx)];
  };

  constexpr std::uint32_t kScale = 4u;
  const std::uint32_t dst_w = src_w * kScale;
  const std::uint32_t dst_h = src_h * kScale;
  DecodedGamebootLogo out;
  out.width = dst_w;
  out.height = dst_h;
  out.rgba.resize(static_cast<std::size_t>(dst_w) * dst_h * 4u, 0);

  for(std::uint32_t y = 0; y < dst_h; ++y) {
    const float sy = (static_cast<float>(y) + 0.5f) / static_cast<float>(kScale) - 0.5f;
    const int iy = static_cast<int>(std::floor(sy));
    const float fy = sy - static_cast<float>(iy);
    std::array<float, 4> wy{cubic_w(fy + 1.0f), cubic_w(fy), cubic_w(1.0f - fy), cubic_w(2.0f - fy)};
    for(std::uint32_t x = 0; x < dst_w; ++x) {
      const float sx = (static_cast<float>(x) + 0.5f) / static_cast<float>(kScale) - 0.5f;
      const int ix = static_cast<int>(std::floor(sx));
      const float fx = sx - static_cast<float>(ix);
      std::array<float, 4> wx{cubic_w(fx + 1.0f), cubic_w(fx), cubic_w(1.0f - fx), cubic_w(2.0f - fx)};

      float val = 0.0f;
      for(int dy = -1; dy <= 2; ++dy) {
        float row = 0.0f;
        for(int dx = -1; dx <= 2; ++dx) {
          row += sm_at(ix + dx, iy + dy) * wx[static_cast<std::size_t>(dx + 1)];
        }
        val += row * wy[static_cast<std::size_t>(dy + 1)];
      }
      // Soft contour (0.18..0.68): the stroke weight and soft edges the console
      // shows; a tighter band thins the strokes and erases the (R).
      const float t = std::clamp((val - 0.18f) / 0.50f, 0.0f, 1.0f);
      const float aa = t * t * (3.0f - 2.0f * t);
      const auto a = static_cast<std::uint8_t>(std::clamp(aa * 255.0f + 0.5f, 0.0f, 255.0f));
      const std::size_t idx = (static_cast<std::size_t>(y) * dst_w + x) * 4u;
      out.rgba[idx + 0] = 255u;
      out.rgba[idx + 1] = 255u;
      out.rgba[idx + 2] = 255u;
      out.rgba[idx + 3] = a;
    }
  }
  return out;
}

DecodedGamebootLogo make_ps2_gameboot_haze(const DecodedGamebootLogo& logo) {
  DecodedGamebootLogo out;
  if(logo.width < 8 || logo.height < 8 || logo.rgba.size() < static_cast<std::size_t>(logo.width) * logo.height * 4u) return out;
  // Quarter resolution, padded so the blur is not clipped, then three box
  // passes per axis (~Gaussian, sigma ~ 1/4 of the logo's height).
  const std::uint32_t sw = std::max<std::uint32_t>(1, logo.width / 4), sh = std::max<std::uint32_t>(1, logo.height / 4);
  const auto pad_x = static_cast<std::uint32_t>(static_cast<float>(sw) * kPs2HazePadX);
  const auto pad_y = static_cast<std::uint32_t>(static_cast<float>(sh) * kPs2HazePadY);
  const std::uint32_t w = sw + 2 * pad_x, h = sh + 2 * pad_y;
  std::vector<float> a(static_cast<std::size_t>(w) * h, 0.0f), b(a.size(), 0.0f);
  for(std::uint32_t y = 0; y < sh; ++y)
    for(std::uint32_t x = 0; x < sw; ++x) {
      float sum = 0.0f;
      for(std::uint32_t dy = 0; dy < 4; ++dy)
        for(std::uint32_t dx = 0; dx < 4; ++dx)
          sum += logo.rgba[((static_cast<std::size_t>(y) * 4 + dy) * logo.width + x * 4 + dx) * 4 + 3];
      a[static_cast<std::size_t>(y + pad_y) * w + x + pad_x] = sum / (16.0f * 255.0f);
    }
  const int radius = std::max(1, static_cast<int>(sh) / 5);
  const auto box = [&](std::vector<float>& src, std::vector<float>& dst, bool horizontal) {
    const int n = static_cast<int>(horizontal ? w : h), lines = static_cast<int>(horizontal ? h : w);
    for(int line = 0; line < lines; ++line) {
      const auto at = [&](int i) -> float& {
        const int c = std::clamp(i, 0, n - 1);
        return horizontal ? src[static_cast<std::size_t>(line) * w + static_cast<std::size_t>(c)]
                          : src[static_cast<std::size_t>(c) * w + static_cast<std::size_t>(line)];
      };
      float acc = 0.0f;
      for(int i = -radius; i <= radius; ++i) acc += at(i);
      for(int i = 0; i < n; ++i) {
        (horizontal ? dst[static_cast<std::size_t>(line) * w + static_cast<std::size_t>(i)]
                    : dst[static_cast<std::size_t>(i) * w + static_cast<std::size_t>(line)]) = acc / static_cast<float>(2 * radius + 1);
        acc += at(i + radius + 1) - at(i - radius);
      }
    }
  };
  for(int pass = 0; pass < 3; ++pass) {
    box(a, b, true);
    box(b, a, false);
  }
  const float peak = std::max(1e-4f, *std::max_element(a.begin(), a.end()));
  out.width = w;
  out.height = h;
  out.rgba.resize(static_cast<std::size_t>(w) * h * 4u);
  for(std::size_t i = 0; i < a.size(); ++i) {
    out.rgba[i * 4 + 0] = 255u;
    out.rgba[i * 4 + 1] = 255u;
    out.rgba[i * 4 + 2] = 255u;
    out.rgba[i * 4 + 3] = static_cast<std::uint8_t>(std::clamp(a[i] / peak * 255.0f + 0.5f, 0.0f, 255.0f));
  }
  return out;
}

std::optional<DecodedGamebootLogo> load_ps2_gameboot_logo_from_iso(
    const std::filesystem::path& iso_path) {
  std::error_code ec;
  if(iso_path.empty() || !std::filesystem::is_regular_file(iso_path, ec) || ec) return std::nullopt;
  const auto fsize = std::filesystem::file_size(iso_path, ec);
  if(ec || fsize < 14u * 2048u) return std::nullopt;
  std::ifstream in(iso_path, std::ios::binary);
  if(!in) return std::nullopt;
  std::vector<std::uint8_t> buf(14u * 2048u);
  in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
  if(in.gcount() < static_cast<std::streamsize>(12u * 2048u)) return std::nullopt;
  buf.resize(static_cast<std::size_t>(in.gcount()));
  return decode_ps2_gameboot_logo_sectors(buf);
}

} // namespace openxmb::xmb
