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
  if(iequals(runner, "ppsspp") ||
     iequals(platform, "psp") ||
     iequals(platform, "playstation portable") ||
     iequals(platform, "playstation portable (ppsspp)")) {
    return GamebootBrand::psp;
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
    case GamebootBrand::psp:
      return "PSP";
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

std::optional<std::filesystem::path> find_psp_gameboot_pmf(
    const std::vector<std::filesystem::path>& candidate_roots) {
  const std::filesystem::path rel1 = std::filesystem::path("PSP") / "NAND" / "flash0" / "vsh" / "resource" / "gameboot.pmf";
  const std::filesystem::path rel2 = std::filesystem::path("memstick") / rel1;
  const std::filesystem::path rel3 = std::filesystem::path("flash0") / "vsh" / "resource" / "gameboot.pmf";
  for(const auto& root : candidate_roots) {
    if(root.empty()) continue;
    std::error_code ec;
    if(std::filesystem::is_regular_file(root, ec) && !ec && root.filename() == "gameboot.pmf")
      return root;
    for(const auto& rel : {rel1, rel2, rel3}) {
      const auto p = root / rel;
      if(std::filesystem::is_regular_file(p, ec) && !ec) return p;
    }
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

namespace {

// Sony PSP LZRC range-coder decompressor (for \0PRF firmware RCO tables & GIMs).
[[nodiscard]] std::optional<std::vector<std::uint8_t>> decompress_psp_lzrc(
    std::span<const std::uint8_t> src, std::size_t expected_out) {
  if(src.size() < 5u || expected_out == 0u || expected_out > kMaxGimBytes) return std::nullopt;
  std::size_t in_ptr = 0;
  auto get_byte = [&]() -> std::uint8_t {
    if(in_ptr >= src.size()) return 0u;
    return src[in_ptr++];
  };
  const std::uint8_t lc = get_byte();
  std::uint32_t code = (static_cast<std::uint32_t>(get_byte()) << 24) |
                       (static_cast<std::uint32_t>(get_byte()) << 16) |
                       (static_cast<std::uint32_t>(get_byte()) << 8) |
                       static_cast<std::uint32_t>(get_byte());
  if(lc & 0x80u) {
    const std::size_t copy_sz = std::min<std::size_t>({code, expected_out, src.size() - 5u});
    return std::vector<std::uint8_t>(src.begin() + 5, src.begin() + static_cast<std::ptrdiff_t>(5u + copy_sz));
  }
  if(lc > 7u) return std::nullopt;

  std::vector<std::uint8_t> out(expected_out);
  std::size_t out_ptr = 0;
  std::uint32_t range = 0xFFFFFFFFu;
  std::array<std::array<std::uint8_t, 256>, 8> bm_literal{};
  std::array<std::array<std::uint8_t, 51>, 8> bm_dist_bits{};
  std::array<std::array<std::uint8_t, 8>, 44> bm_dist{};
  std::array<std::array<std::uint8_t, 8>, 8> bm_match{};
  std::array<std::array<std::uint8_t, 31>, 8> bm_len{};
  for(auto& row : bm_literal) row.fill(0x80u);
  for(auto& row : bm_dist_bits) row.fill(0x80u);
  for(auto& row : bm_dist) row.fill(0x80u);
  for(auto& row : bm_match) row.fill(0x80u);
  for(auto& row : bm_len) row.fill(0x80u);

  auto normalize = [&]() {
    if(range < 0x01000000u) {
      range <<= 8;
      code = (code << 8) + get_byte();
    }
  };
  auto rc_bit = [&](std::uint8_t* prob) -> int {
    normalize();
    const std::uint32_t bound = (range >> 8) * (*prob);
    *prob = static_cast<std::uint8_t>(*prob - (*prob >> 3));
    if(code < bound) {
      range = bound;
      *prob = static_cast<std::uint8_t>(*prob + 31u);
      return 1;
    }
    code -= bound;
    range -= bound;
    return 0;
  };
  auto rc_bittree = [&](std::uint8_t* probs, int limit) -> int {
    int number = 1;
    do {
      number = (number << 1) + rc_bit(probs + number);
    } while(number < limit);
    return number;
  };
  auto rc_number = [&](std::uint8_t* prob, int n) -> int {
    std::uint32_t number = 1;
    if(n > 3) {
      number = (number << 1) + static_cast<std::uint32_t>(rc_bit(prob + 3));
      if(n > 4) {
        number = (number << 1) + static_cast<std::uint32_t>(rc_bit(prob + 3));
        if(n > 5) {
          normalize();
          for(int i = 0; i < n - 5; ++i) {
            range >>= 1;
            number <<= 1;
            if(code < range) number += 1u;
            else code -= range;
          }
        }
      }
    }
    if(n > 0) {
      number = (number << 1) + static_cast<std::uint32_t>(rc_bit(prob));
      if(n > 1) {
        number = (number << 1) + static_cast<std::uint32_t>(rc_bit(prob + 1));
        if(n > 2) number = (number << 1) + static_cast<std::uint32_t>(rc_bit(prob + 2));
      }
    }
    return static_cast<int>(number);
  };

  int rc_state = 0;
  std::uint8_t last_byte = 0;
  while(true) {
    int match_step = 0;
    if(rc_bit(&bm_match[static_cast<std::size_t>(rc_state)][0]) == 0) {
      if(rc_state > 0) --rc_state;
      const int byte = rc_bittree(bm_literal[(last_byte >> lc) & 7u].data(), 0x100) - 0x100;
      if(out_ptr >= expected_out) return std::nullopt;
      out[out_ptr++] = static_cast<std::uint8_t>(byte);
    } else {
      int len_bits = 0;
      for(int i = 0; i < 7; ++i) {
        ++match_step;
        if(rc_bit(&bm_match[static_cast<std::size_t>(rc_state)][static_cast<std::size_t>(match_step)]) == 0) break;
        ++len_bits;
      }
      int match_len = 1;
      if(len_bits > 0) {
        const int len_state = ((len_bits - 1) << 2) + static_cast<int>((out_ptr << (len_bits - 1)) & 3u);
        match_len = rc_number(&bm_len[static_cast<std::size_t>(rc_state)][static_cast<std::size_t>(len_state)], len_bits);
        if(match_len == 0xFF) {
          out.resize(out_ptr);
          return out;
        }
      }
      const int dist_state = match_len > 2 ? 7 : 0;
      const int limit = match_len > 2 ? 44 : 8;
      const int dist_bits = rc_bittree(&bm_dist_bits[static_cast<std::size_t>(len_bits)][static_cast<std::size_t>(dist_state)], limit) - limit;
      if(dist_bits < 0 || dist_bits >= 44) return std::nullopt;
      const int match_dist = dist_bits > 0 ? rc_number(bm_dist[static_cast<std::size_t>(dist_bits)].data(), dist_bits) : 1;
      if(match_dist <= 0 || static_cast<std::size_t>(match_dist) > out_ptr) return std::nullopt;
      for(int i = 0; i < match_len + 1; ++i) {
        if(out_ptr >= expected_out) return std::nullopt;
        out[out_ptr] = out[out_ptr - static_cast<std::size_t>(match_dist)];
        ++out_ptr;
      }
      rc_state = 6 + static_cast<int>((out_ptr + 1u) & 1u);
    }
    last_byte = out[out_ptr - 1u];
  }
}

[[nodiscard]] std::optional<DecodedGamebootLogo> decode_psp_le_gim(std::span<const std::uint8_t> g) {
  if(g.size() < 0x60u || std::memcmp(g.data(), "MIG.00.1PSP", 11) != 0) return std::nullopt;
  std::vector<std::uint8_t> palette;
  std::uint16_t img_fmt = 0, img_order = 0, img_w = 0, img_h = 0, img_bpp = 0;
  std::span<const std::uint8_t> img_pixels;

  std::size_t pos = 0x10u;
  while(pos + 16u <= g.size()) {
    const std::uint16_t cid = read_le16(g, pos);
    const std::uint32_t next_off = read_le32(g, pos + 8u);
    const std::uint32_t data_off = read_le32(g, pos + 12u);
    if(cid == 0x0002u || cid == 0x0003u) {
      if(data_off < 16u) break;
      pos += data_off;
      continue;
    }
    if((cid == 0x0004u || cid == 0x0005u) && pos + data_off + 0x40u <= g.size()) {
      const std::size_t hdr = pos + data_off;
      const std::uint16_t fmt = read_le16(g, hdr + 4u);
      const std::uint16_t order = read_le16(g, hdr + 6u);
      const std::uint16_t w = read_le16(g, hdr + 8u);
      const std::uint16_t h = read_le16(g, hdr + 10u);
      const std::uint16_t bpp = read_le16(g, hdr + 12u);
      const std::uint32_t frm_off = read_le32(g, hdr + 28u);
      const std::size_t pix_start = hdr + frm_off;
      const std::size_t chunk_end = std::min(g.size(), pos + next_off);
      if(pix_start < chunk_end) {
        if(cid == 0x0005u && fmt == 3u) {
          palette.assign(g.begin() + static_cast<std::ptrdiff_t>(pix_start),
                         g.begin() + static_cast<std::ptrdiff_t>(chunk_end));
        } else if(cid == 0x0004u && w > 0u && h > 0u && w <= kMaxLogoDim && h <= kMaxLogoDim) {
          img_fmt = fmt; img_order = order; img_w = w; img_h = h; img_bpp = bpp;
          img_pixels = g.subspan(pix_start, chunk_end - pix_start);
        }
      }
    }
    if(next_off == 0u) break;
    pos += next_off;
  }

  if(img_w == 0u || img_h == 0u || img_pixels.empty()) return std::nullopt;
  const std::size_t row_bytes = (static_cast<std::size_t>(img_w) * img_bpp + 7u) / 8u;
  const std::size_t stride = ((row_bytes + 15u) / 16u) * 16u;
  const std::size_t aligned_h = img_order == 1u ? (((static_cast<std::size_t>(img_h) + 7u) / 8u) * 8u) : static_cast<std::size_t>(img_h);
  if(img_pixels.size() < stride * aligned_h) return std::nullopt;

  std::vector<std::uint8_t> linear(stride * aligned_h);
  if(img_order == 1u) {
    // PSP GE 16-byte x 8-row tile unswizzle
    const std::size_t bx_count = stride / 16u;
    const std::size_t by_count = aligned_h / 8u;
    std::size_t src_i = 0;
    for(std::size_t by = 0; by < by_count; ++by) {
      for(std::size_t bx = 0; bx < bx_count; ++bx) {
        for(std::size_t r = 0; r < 8u; ++r) {
          std::memcpy(linear.data() + (by * 8u + r) * stride + bx * 16u, img_pixels.data() + src_i, 16u);
          src_i += 16u;
        }
      }
    }
  } else {
    std::memcpy(linear.data(), img_pixels.data(), linear.size());
  }

  DecodedGamebootLogo out;
  out.width = img_w;
  out.height = img_h;
  out.rgba.resize(static_cast<std::size_t>(img_w) * img_h * 4u);
  if(img_fmt == 5u && palette.size() >= 1024u) {
    for(std::uint32_t y = 0; y < img_h; ++y) {
      for(std::uint32_t x = 0; x < img_w; ++x) {
        const std::size_t idx = linear[static_cast<std::size_t>(y) * stride + x];
        const std::size_t dst = (static_cast<std::size_t>(y) * img_w + x) * 4u;
        out.rgba[dst + 0] = palette[idx * 4u + 0];
        out.rgba[dst + 1] = palette[idx * 4u + 1];
        out.rgba[dst + 2] = palette[idx * 4u + 2];
        out.rgba[dst + 3] = palette[idx * 4u + 3];
      }
    }
    return out;
  }
  if(img_fmt == 3u && img_bpp == 32u) {
    for(std::uint32_t y = 0; y < img_h; ++y) {
      std::memcpy(out.rgba.data() + static_cast<std::size_t>(y) * img_w * 4u,
                  linear.data() + static_cast<std::size_t>(y) * stride,
                  static_cast<std::size_t>(img_w) * 4u);
    }
    return out;
  }
  return std::nullopt;
}

} // namespace

std::optional<std::filesystem::path> find_psp_opening_rco(
    const std::vector<std::filesystem::path>& candidate_roots) {
  std::error_code ec;
  for(const auto& root : candidate_roots) {
    if(root.empty()) continue;
    if(std::filesystem::is_regular_file(root, ec) && !ec) {
      if(iequals(root.filename().string(), "opening_plugin.rco")) return root;
      const auto beside = root.parent_path() / "opening_plugin.rco";
      if(std::filesystem::is_regular_file(beside, ec) && !ec) return beside;
      continue;
    }
    for(const auto& rel : {
            std::filesystem::path("PSP/NAND/flash0/vsh/resource/opening_plugin.rco"),
            std::filesystem::path("memstick/PSP/NAND/flash0/vsh/resource/opening_plugin.rco"),
            std::filesystem::path("flash0/vsh/resource/opening_plugin.rco"),
            std::filesystem::path("vsh/resource/opening_plugin.rco"),
            std::filesystem::path("opening_plugin.rco")}) {
      const auto candidate = root / rel;
      if(std::filesystem::is_regular_file(candidate, ec) && !ec) return candidate;
    }
  }
  return std::nullopt;
}

std::optional<DecodedGamebootLogo> decode_psp_gameboot_logo_rco(
    std::span<const std::uint8_t> rco) {
  if(rco.size() < 0xB4u || rco.size() > kMaxRcoBytes) return std::nullopt;
  if(rco[0] != 0x00u || rco[1] != 'P' || rco[2] != 'R' || rco[3] != 'F') return std::nullopt;
  const std::uint32_t hdr_comp = read_le32(rco, 0x0Cu);
  const std::uint32_t img_table_off = read_le32(rco, 0x24u);
  const std::uint32_t label_off = read_le32(rco, 0x40u);
  const std::uint32_t img_data_off = read_le32(rco, 0x80u);
  if(img_table_off == 0xFFFFFFFFu || label_off == 0xFFFFFFFFu || img_data_off >= rco.size()) return std::nullopt;

  std::vector<std::uint8_t> full_hdr;
  if((hdr_comp & 0x20u) != 0u) {
    const std::uint32_t packed = read_le32(rco, 0xA4u);
    const std::uint32_t unpacked = read_le32(rco, 0xA8u);
    if(0xB0u + packed > rco.size() || unpacked == 0u || unpacked > kMaxGimBytes) return std::nullopt;
    auto dec = decompress_psp_lzrc(rco.subspan(0xB0u, packed), unpacked);
    if(!dec) return std::nullopt;
    full_hdr.reserve(0xA4u + dec->size());
    full_hdr.insert(full_hdr.end(), rco.begin(), rco.begin() + 0xA4);
    full_hdr.insert(full_hdr.end(), dec->begin(), dec->end());
  } else {
    full_hdr.assign(rco.begin(), rco.end());
  }

  if(img_table_off + 0x28u > full_hdr.size()) return std::nullopt;
  const std::uint32_t num_entries = read_le32(full_hdr, img_table_off + 0x10u);
  auto label_at = [&](std::uint32_t rel) -> std::string_view {
    if(rel == 0xFFFFFFFFu || static_cast<std::size_t>(label_off) + rel >= full_hdr.size()) return {};
    const char* start = reinterpret_cast<const char*>(full_hdr.data() + label_off + rel);
    const std::size_t max_len = full_hdr.size() - (static_cast<std::size_t>(label_off) + rel);
    std::size_t len = 0;
    while(len < max_len && start[len] != '\0') ++len;
    return std::string_view(start, len);
  };

  std::size_t pos = img_table_off + 0x28u;
  for(std::uint32_t i = 0; i < num_entries && pos + 0x38u <= full_hdr.size(); ++i, pos += 0x38u) {
    const std::uint32_t name_off = read_le32(full_hdr, pos + 0x04u);
    const std::string_view name = label_at(name_off);
    if(!iequals(name, "tex_psp_logo")) continue;
    const std::uint32_t fmt_comp = read_le32(full_hdr, pos + 0x28u);
    const std::uint16_t comp = static_cast<std::uint16_t>((fmt_comp >> 16) & 0xFFFFu);
    const std::uint32_t size_c = read_le32(full_hdr, pos + 0x2Cu);
    const std::uint32_t off_d = read_le32(full_hdr, pos + 0x30u);
    const std::uint32_t size_u = read_le32(full_hdr, pos + 0x34u);
    if(static_cast<std::size_t>(img_data_off) + off_d + size_c > rco.size()) return std::nullopt;
    const auto raw = rco.subspan(static_cast<std::size_t>(img_data_off) + off_d, size_c);
    std::vector<std::uint8_t> gim;
    if(comp == 0u) gim.assign(raw.begin(), raw.end());
    else if(comp == 1u) {
      auto inf = inflate_zlib_at(raw, 0u);
      if(!inf) return std::nullopt;
      gim = std::move(*inf);
    } else if(comp == 2u) {
      auto dec = decompress_psp_lzrc(raw, size_u);
      if(!dec) return std::nullopt;
      gim = std::move(*dec);
    } else return std::nullopt;
    return decode_psp_le_gim(gim);
  }
  return std::nullopt;
}

std::optional<DecodedGamebootLogo> load_psp_gameboot_logo_from_rco_file(
    const std::filesystem::path& rco_path) {
  std::error_code ec;
  if(rco_path.empty() || !std::filesystem::is_regular_file(rco_path, ec) || ec) return std::nullopt;
  const auto fsize = std::filesystem::file_size(rco_path, ec);
  if(ec || fsize < 0xB4u || fsize > kMaxRcoBytes) return std::nullopt;
  std::ifstream in(rco_path, std::ios::binary);
  if(!in) return std::nullopt;
  std::vector<std::uint8_t> buf(static_cast<std::size_t>(fsize));
  in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
  if(in.gcount() != static_cast<std::streamsize>(buf.size())) return std::nullopt;
  return decode_psp_gameboot_logo_rco(buf);
}

} // namespace openxmb::xmb
