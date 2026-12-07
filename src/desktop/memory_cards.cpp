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

#include "openxmb/desktop/memory_cards.hpp"

#include "openxmb/desktop/library.hpp"
#include "openxmb/integrations/desktop.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace openxmb::desktop {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kPs1CardBytes = 131072; // 128 KiB (16 * 8192)
constexpr std::size_t kPs1BlockBytes = 8192;
constexpr std::size_t kPs1FrameBytes = 128;

constexpr std::uint16_t kPs2PageLen = 512;
constexpr std::uint16_t kPs2PagesPerCluster = 2;
constexpr std::uint16_t kPs2PagesPerBlock = 16;
constexpr std::uint32_t kPs2ClustersPerCard = 8192;
constexpr std::uint32_t kPs2AllocOffset = 41;
constexpr std::uint32_t kPs2AllocEnd = 8135;
constexpr std::uint32_t kPs2BackupBlock1 = 1023;
constexpr std::uint32_t kPs2BackupBlock2 = 1022;
constexpr std::size_t kPs2EccPerPage = 16;
constexpr std::size_t kPs2RawPageEcc = kPs2PageLen + kPs2EccPerPage; // 528
constexpr std::size_t kPs2CardBytesEcc =
    static_cast<std::size_t>(kPs2ClustersPerCard) * kPs2PagesPerCluster * kPs2RawPageEcc; // 8,650,752
constexpr std::size_t kPs2CardBytesRaw =
    static_cast<std::size_t>(kPs2ClustersPerCard) * kPs2PagesPerCluster * kPs2PageLen; // 8,388,608

constexpr std::string_view kPs2Magic = "Sony PS2 Memory Card Format ";

std::string utf8_path(const fs::path& p) {
  const auto u = p.u8string();
  return {u.begin(), u.end()};
}

fs::path path_utf8(std::string_view s) {
  return fs::path(std::u8string(s.begin(), s.end()));
}

std::string lower_ascii(std::string s) {
  std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string trim_ws(std::string s) {
  const auto a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return {};
  const auto b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

std::uint16_t rd_u16(const std::uint8_t* p) noexcept {
  return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t rd_u32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

void wr_u16(std::uint8_t* p, std::uint16_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v & 0xFFu);
  p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}

void wr_u32(std::uint8_t* p, std::uint32_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v & 0xFFu);
  p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
  p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
  p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

void append_utf8_cp(std::string& out, std::uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0u | (cp >> 6));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0u | (cp >> 12));
    out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  } else {
    out += static_cast<char>(0xF0u | (cp >> 18));
    out += static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
    out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (cp & 0x3Fu));
  }
}

// Decode PS1/PS2 Shift-JIS save titles cleanly to readable UTF-8, normalizing
// Sony's ubiquitous full-width ASCII (0x824F..0x829A) and ideographic spaces
// (0x8140) to crisp standard ASCII while preserving Hiragana/Katakana.
std::string decode_sjis_title(const std::uint8_t* data, std::size_t len) {
  std::string out;
  out.reserve(len);
  for (std::size_t i = 0; i < len; ++i) {
    const std::uint8_t b = data[i];
    if (b == 0x00) break;
    if (b >= 0x20 && b <= 0x7E) {
      out += static_cast<char>(b);
      continue;
    }
    if (b >= 0xA1 && b <= 0xDF) {
      // Half-width Katakana -> standard Katakana block (U+FF61..U+FF9F)
      append_utf8_cp(out, 0xFF61u + (b - 0xA1u));
      continue;
    }
    if (((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) && i + 1 < len) {
      const std::uint8_t c = data[++i];
      if (b == 0x81) {
        switch (c) {
        case 0x40: out += ' '; break;
        case 0x41: out += ','; break;
        case 0x42: out += '.'; break;
        case 0x43: out += ','; break;
        case 0x44: out += '.'; break;
        case 0x45: out += '.'; break;
        case 0x46: out += ':'; break;
        case 0x47: out += ';'; break;
        case 0x48: out += '?'; break;
        case 0x49: out += '!'; break;
        case 0x5B: out += '-'; break;
        case 0x5C: out += '-'; break;
        case 0x5D: out += '-'; break;
        case 0x5E: out += '/'; break;
        case 0x60: out += '~'; break;
        case 0x66: out += '\''; break;
        case 0x67: out += '\''; break;
        case 0x68: out += '"'; break;
        case 0x69: out += '('; break;
        case 0x6A: out += ')'; break;
        case 0x6D: out += '['; break;
        case 0x6E: out += ']'; break;
        case 0x75: out += '"'; break;
        case 0x76: out += '"'; break;
        case 0x7B: out += '+'; break;
        case 0x7C: out += '-'; break;
        case 0x7E: out += 'x'; break;
        case 0x81: out += '='; break;
        case 0x93: out += '%'; break;
        case 0x94: out += '#'; break;
        case 0x95: out += '&'; break;
        case 0x96: out += '*'; break;
        case 0x97: out += '@'; break;
        default: out += ' '; break;
        }
        continue;
      }
      if (b == 0x82) {
        if (c >= 0x4F && c <= 0x58) { out += static_cast<char>('0' + (c - 0x4F)); continue; }
        if (c >= 0x60 && c <= 0x79) { out += static_cast<char>('A' + (c - 0x60)); continue; }
        if (c >= 0x81 && c <= 0x9A) { out += static_cast<char>('a' + (c - 0x81)); continue; }
        if (c >= 0x9F && c <= 0xF1) { append_utf8_cp(out, 0x3041u + (c - 0x9Fu)); continue; }
      }
      if (b == 0x83 && c >= 0x40 && c <= 0x96 && c != 0x7F) {
        const std::uint32_t idx = (c < 0x7F) ? static_cast<std::uint32_t>(c - 0x40)
                                             : static_cast<std::uint32_t>(c - 0x41);
        append_utf8_cp(out, 0x30A1u + idx);
        continue;
      }
    }
  }
  return trim_ws(std::move(out));
}

std::vector<std::uint8_t> read_file_bytes(const fs::path& path, std::size_t max_bytes) {
  std::error_code ec;
  if (!fs::is_regular_file(path, ec) || ec)
    throw std::runtime_error("Memory card file does not exist: " + utf8_path(path));
  const auto sz = fs::file_size(path, ec);
  if (ec || sz == 0 || sz > max_bytes)
    throw std::runtime_error("Memory card file has an unsupported size.");
  std::ifstream in(path, std::ios::binary);
  if (!in) throw std::runtime_error("Cannot open memory card file for reading.");
  std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
  in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
  if (in.gcount() != static_cast<std::streamsize>(buf.size()))
    throw std::runtime_error("Could not read full memory card image.");
  return buf;
}

void write_file_atomic(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
  std::error_code ec;
  if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
  auto tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot write memory card file.");
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out) {
      out.close();
      fs::remove(tmp, ec);
      throw std::runtime_error("Failed writing memory card image.");
    }
  }
  fs::rename(tmp, path, ec);
  if (ec) {
    // Windows rename fails if target exists; replace safely.
    fs::remove(path, ec);
    ec.clear();
    fs::rename(tmp, path, ec);
    if (ec) {
      fs::remove(tmp, ec);
      throw std::runtime_error("Failed replacing memory card file.");
    }
  }
}

std::string sanitize_card_filename(const std::string& raw_name) {
  std::string clean = trim_ws(raw_name);
  for (char& c : clean) {
    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
      c = '_';
  }
  while (!clean.empty() && (clean.back() == '.' || clean.back() == ' ')) clean.pop_back();
  if (clean.empty()) throw std::runtime_error("Enter a valid memory card name.");
  if (clean.size() > 64) clean.resize(64);
  return clean;
}

std::string pretty_memory_card_name(const std::string& stem, MemoryCardKind kind) {
  const std::string low = lower_ascii(stem);
  const std::string base = (kind == MemoryCardKind::ps2)
      ? "Internal Memory Card (PS2)"
      : "Internal Memory Card (PS)";
  auto parse_trailing_number = [](std::string_view digits) -> int {
    if (digits.empty()) return -1;
    int val = 0;
    for (char c : digits) {
      if (!std::isdigit(static_cast<unsigned char>(c))) return -1;
      val = val * 10 + (c - '0');
    }
    return val;
  };
  if (low.starts_with("mcd")) {
    const int n = parse_trailing_number(std::string_view(low).substr(3));
    if (n == 1) return base;
    if (n > 1) return base + " " + std::to_string(n);
  }
  if (low.starts_with("shared_card_")) {
    const int n = parse_trailing_number(std::string_view(low).substr(12));
    if (n == 1) return base;
    if (n > 1) return base + " " + std::to_string(n);
  }
  if (low.starts_with("epsxe")) {
    const int n = parse_trailing_number(std::string_view(low).substr(5));
    if (n >= 0) return n == 0 ? base : (base + " " + std::to_string(n + 1));
  }
  return stem;
}

// Minimal dependency-free RGBA PNG encoder (valid zlib stored-blocks PNG).
std::vector<std::uint8_t> encode_rgba_png(const std::uint8_t* rgba, int w, int h) {
  auto be32 = [](std::vector<std::uint8_t>& dst, std::uint32_t v) {
    dst.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    dst.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    dst.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    dst.push_back(static_cast<std::uint8_t>(v & 0xFFu));
  };
  auto crc32 = [](const std::uint8_t* p, std::size_t n) -> std::uint32_t {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
      c ^= p[i];
      for (int b = 0; b < 8; ++b) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
    return c ^ 0xFFFFFFFFu;
  };
  auto chunk = [&](std::vector<std::uint8_t>& dst, const char type[4], const std::vector<std::uint8_t>& body) {
    be32(dst, static_cast<std::uint32_t>(body.size()));
    const std::size_t start = dst.size();
    dst.insert(dst.end(), type, type + 4);
    dst.insert(dst.end(), body.begin(), body.end());
    be32(dst, crc32(dst.data() + start, dst.size() - start));
  };

  // Raw PNG scanlines (filter byte 0 + RGBA row)
  const std::size_t row_bytes = static_cast<std::size_t>(w) * 4u;
  std::vector<std::uint8_t> raw;
  raw.reserve(static_cast<std::size_t>(h) * (row_bytes + 1u));
  for (int y = 0; y < h; ++y) {
    raw.push_back(0);
    const std::uint8_t* row = rgba + static_cast<std::size_t>(y) * row_bytes;
    raw.insert(raw.end(), row, row + row_bytes);
  }

  // RFC 1950 zlib stream with uncompressed stored deflate blocks (<= 65535B each)
  std::vector<std::uint8_t> z;
  z.push_back(0x78);
  z.push_back(0x01);
  std::uint32_t s1 = 1, s2 = 0;
  std::size_t off = 0;
  while (off < raw.size()) {
    const std::size_t len = std::min<std::size_t>(65535u, raw.size() - off);
    const bool last = (off + len >= raw.size());
    z.push_back(last ? 0x01u : 0x00u);
    const std::uint16_t l16 = static_cast<std::uint16_t>(len);
    const std::uint16_t nl16 = static_cast<std::uint16_t>(~l16);
    z.push_back(static_cast<std::uint8_t>(l16 & 0xFFu));
    z.push_back(static_cast<std::uint8_t>((l16 >> 8) & 0xFFu));
    z.push_back(static_cast<std::uint8_t>(nl16 & 0xFFu));
    z.push_back(static_cast<std::uint8_t>((nl16 >> 8) & 0xFFu));
    z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(off),
             raw.begin() + static_cast<std::ptrdiff_t>(off + len));
    for (std::size_t i = 0; i < len; ++i) {
      s1 = (s1 + raw[off + i]) % 65521u;
      s2 = (s2 + s1) % 65521u;
    }
    off += len;
  }
  be32(z, (s2 << 16) | s1);

  std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  std::vector<std::uint8_t> ihdr;
  be32(ihdr, static_cast<std::uint32_t>(w));
  be32(ihdr, static_cast<std::uint32_t>(h));
  ihdr.push_back(8); // 8-bit
  ihdr.push_back(6); // RGBA
  ihdr.push_back(0);
  ihdr.push_back(0);
  ihdr.push_back(0);
  chunk(png, "IHDR", ihdr);
  chunk(png, "IDAT", z);
  chunk(png, "IEND", {});
  return png;
}

fs::path icon_cache_file(const fs::path& card_path, const std::string& save_id) {
  std::string key = utf8_path(card_path.stem()) + "_" + save_id;
  for (char& c : key) {
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '_';
  }
  if (key.size() > 96) key.resize(96);
  return integrations::user_data_directory() / "memcard-icons" / (key + ".png");
}

bool icon_cache_fresh(const fs::path& card_path, const fs::path& icon_path) {
  std::error_code ec;
  if (!fs::is_regular_file(icon_path, ec) || ec) return false;
  const auto card_t = fs::last_write_time(card_path, ec);
  if (ec) return false;
  const auto icon_t = fs::last_write_time(icon_path, ec);
  return !ec && icon_t >= card_t;
}

// Render a PS1 16x16 4-bit CLUT save icon (block+0x60 palette, block+0x80 pixels) -> 128x128 PNG
fs::path render_ps1_save_icon(const fs::path& card_path, const std::string& save_id,
                              const std::uint8_t* block) {
  const fs::path out_path = icon_cache_file(card_path, save_id);
  if (icon_cache_fresh(card_path, out_path)) return out_path;
  std::array<std::array<std::uint8_t, 4>, 16> pal{};
  for (int i = 0; i < 16; ++i) {
    const std::uint16_t c = rd_u16(block + 0x60 + i * 2);
    const std::uint8_t r = static_cast<std::uint8_t>(((c & 0x1Fu) * 255u) / 31u);
    const std::uint8_t g = static_cast<std::uint8_t>((((c >> 5) & 0x1Fu) * 255u) / 31u);
    const std::uint8_t b = static_cast<std::uint8_t>((((c >> 10) & 0x1Fu) * 255u) / 31u);
    const std::uint8_t a = (c == 0) ? 0u : 255u;
    pal[static_cast<std::size_t>(i)] = {r, g, b, a};
  }
  constexpr int kOut = 128;
  std::vector<std::uint8_t> rgba(kOut * kOut * 4, 0);
  for (int py = 0; py < 16; ++py) {
    for (int px = 0; px < 16; ++px) {
      const std::uint8_t byte = block[0x80 + py * 8 + (px / 2)];
      const std::uint8_t idx = (px & 1) ? static_cast<std::uint8_t>(byte >> 4)
                                        : static_cast<std::uint8_t>(byte & 0x0Fu);
      const auto& col = pal[idx];
      for (int sy = 0; sy < 8; ++sy) {
        for (int sx = 0; sx < 8; ++sx) {
          const int ox = px * 8 + sx;
          const int oy = py * 8 + sy;
          std::memcpy(&rgba[(oy * kOut + ox) * 4], col.data(), 4);
        }
      }
    }
  }
  try {
    write_file_atomic(out_path, encode_rgba_png(rgba.data(), kOut, kOut));
    return out_path;
  } catch (...) {
    return {};
  }
}

// Software-rasterize a real PS2 3D save icon (.ico magic 0x00010000 + icon.sys
// lighting & 4-corner gradient backdrop) to a cached 128x128 RGBA PNG.
fs::path render_ps2_3d_save_icon(const fs::path& card_path, const std::string& save_id,
                                 const std::vector<std::uint8_t>& icon_sys,
                                 const std::vector<std::uint8_t>& ico) {
  if (ico.size() < 20 || rd_u32(ico.data()) != 0x00010000u) return {};
  const fs::path out_path = icon_cache_file(card_path, save_id);
  if (icon_cache_fresh(card_path, out_path)) return out_path;

  const std::uint32_t anim_shapes = rd_u32(ico.data() + 4);
  const std::uint32_t tex_type = rd_u32(ico.data() + 8);
  const std::uint32_t vert_count = rd_u32(ico.data() + 16);
  if (anim_shapes == 0 || anim_shapes > 64 || vert_count < 3 || vert_count > 65535) return {};

  struct Vec3 { float x{}, y{}, z{}; };
  struct Vertex {
    Vec3 pos;
    Vec3 norm;
    float u{}, v{};
    float r{1}, g{1}, b{1}, a{1};
  };

  auto rd_i16 = [](const std::uint8_t* p) -> std::int16_t {
    return static_cast<std::int16_t>(rd_u16(p));
  };
  auto rd_f32 = [](const std::uint8_t* p) -> float {
    float f = 0.0f;
    std::memcpy(&f, p, 4);
    return std::isfinite(f) ? f : 0.0f;
  };

  const std::size_t vert_stride = static_cast<std::size_t>(anim_shapes) * 8u + 8u + 4u + 4u;
  std::size_t off = 20;
  if (off + static_cast<std::size_t>(vert_count) * vert_stride > ico.size()) return {};

  std::vector<Vertex> verts(vert_count);
  Vec3 vmin{1e9f, 1e9f, 1e9f}, vmax{-1e9f, -1e9f, -1e9f};
  for (std::uint32_t i = 0; i < vert_count; ++i) {
    const std::uint8_t* p = ico.data() + off;
    off += vert_stride;
    Vertex v;
    // Shape 0 resting pose: PS2 .ico uses +X right, +Y down, +Z into screen.
    // Rotating 180 deg around X -> (+X, -Y, -Z) gives right-handed +Y up, +Z toward viewer.
    v.pos.x = static_cast<float>(rd_i16(p + 0)) / 4096.0f;
    v.pos.y = -static_cast<float>(rd_i16(p + 2)) / 4096.0f;
    v.pos.z = -static_cast<float>(rd_i16(p + 4)) / 4096.0f;
    const std::uint8_t* np = p + static_cast<std::size_t>(anim_shapes) * 8u;
    v.norm.x = static_cast<float>(rd_i16(np + 0)) / 4096.0f;
    v.norm.y = -static_cast<float>(rd_i16(np + 2)) / 4096.0f;
    v.norm.z = -static_cast<float>(rd_i16(np + 4)) / 4096.0f;
    v.u = static_cast<float>(rd_i16(np + 8)) / 4096.0f;
    v.v = static_cast<float>(rd_i16(np + 10)) / 4096.0f;
    // PS2 GS vertex colours: 0x80 (128) is unity (1.0), 0xFF (255) is 2.0x overbright
    v.r = std::min(2.0f, static_cast<float>(np[12]) / 128.0f);
    v.g = std::min(2.0f, static_cast<float>(np[13]) / 128.0f);
    v.b = std::min(2.0f, static_cast<float>(np[14]) / 128.0f);
    v.a = std::min(1.0f, static_cast<float>(np[15]) / 128.0f);
    vmin.x = std::min(vmin.x, v.pos.x); vmax.x = std::max(vmax.x, v.pos.x);
    vmin.y = std::min(vmin.y, v.pos.y); vmax.y = std::max(vmax.y, v.pos.y);
    vmin.z = std::min(vmin.z, v.pos.z); vmax.z = std::max(vmax.z, v.pos.z);
    verts[i] = v;
  }

  // Skip animation section cleanly to locate optional 128x128 A1B5G5R5 texture.
  // Animation header = 20 bytes; each frame = 8-byte header (shape_id, key_count) + key_count * 8 bytes.
  if (off + 20 <= ico.size() && rd_u32(ico.data() + off) == 0x00000001u) {
    const std::uint32_t frame_count = rd_u32(ico.data() + off + 16);
    off += 20;
    for (std::uint32_t f = 0; f < frame_count && off + 8 <= ico.size(); ++f) {
      const std::uint32_t key_count = rd_u32(ico.data() + off + 4);
      off += 8;
      const std::size_t keys_bytes = static_cast<std::size_t>(key_count) * 8u;
      if (off + keys_bytes > ico.size()) { off = ico.size(); break; }
      off += keys_bytes;
    }
  }

  // Decode 128x128 A1B5G5R5 texture (raw or RLE compressed)
  bool has_texture = false;
  std::vector<std::uint8_t> tex_rgba;
  if ((tex_type & 0x04u) != 0 && off < ico.size()) {
    std::vector<std::uint16_t> pixels(128u * 128u, 0);
    if ((tex_type & 0x08u) != 0) {
      if (off + 4 <= ico.size()) {
        const std::uint32_t rle_len = rd_u32(ico.data() + off);
        off += 4;
        const std::size_t end_off = std::min(ico.size(), off + static_cast<std::size_t>(rle_len));
        std::size_t dst = 0;
        while (off + 2 <= end_off && dst < pixels.size()) {
          const std::uint16_t code = rd_u16(ico.data() + off);
          off += 2;
          if (code < 0xFF00u) {
            if (off + 2 > end_off) break;
            const std::uint16_t val = rd_u16(ico.data() + off);
            off += 2;
            const std::size_t n = std::min<std::size_t>(code, pixels.size() - dst);
            for (std::size_t k = 0; k < n; ++k) pixels[dst++] = val;
          } else {
            const std::size_t n = std::min<std::size_t>(0x10000u - code, pixels.size() - dst);
            for (std::size_t k = 0; k < n && off + 2 <= end_off; ++k) {
              pixels[dst++] = rd_u16(ico.data() + off);
              off += 2;
            }
          }
        }
        has_texture = dst > 0;
      }
    } else if (off + 128u * 128u * 2u <= ico.size()) {
      for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels[i] = rd_u16(ico.data() + off + i * 2u);
      }
      has_texture = true;
    }
    if (has_texture) {
      tex_rgba.resize(128u * 128u * 4u);
      for (std::size_t i = 0; i < pixels.size(); ++i) {
        const std::uint16_t c = pixels[i];
        tex_rgba[i * 4 + 0] = static_cast<std::uint8_t>(((c & 0x1Fu) * 255u) / 31u);
        tex_rgba[i * 4 + 1] = static_cast<std::uint8_t>((((c >> 5) & 0x1Fu) * 255u) / 31u);
        tex_rgba[i * 4 + 2] = static_cast<std::uint8_t>((((c >> 10) & 0x1Fu) * 255u) / 31u);
        tex_rgba[i * 4 + 3] = 255u;
      }
    }
  }

  // Parse icon.sys lighting & 4-corner gradient backdrop
  std::array<std::array<float, 3>, 4> bg_col{};
  float bg_alpha = 0.0f;
  std::array<Vec3, 3> light_dir{{{0.45f, 0.70f, 0.55f}, {-0.55f, 0.25f, 0.75f}, {0.0f, -0.4f, 0.9f}}};
  std::array<Vec3, 3> light_col{{{0.85f, 0.85f, 0.85f}, {0.40f, 0.44f, 0.50f}, {0.20f, 0.20f, 0.22f}}};
  Vec3 ambient{0.38f, 0.38f, 0.40f};
  if (icon_sys.size() >= 192 && std::memcmp(icon_sys.data(), "PS2D", 4) == 0) {
    bg_alpha = std::clamp(static_cast<float>(rd_u32(icon_sys.data() + 12)) / 128.0f, 0.0f, 1.0f);
    for (int corner = 0; corner < 4; ++corner) {
      const std::uint8_t* cp = icon_sys.data() + 16 + corner * 16;
      bg_col[static_cast<std::size_t>(corner)] = {
          std::clamp(static_cast<float>(rd_u32(cp + 0)) / 255.0f, 0.0f, 1.0f),
          std::clamp(static_cast<float>(rd_u32(cp + 4)) / 255.0f, 0.0f, 1.0f),
          std::clamp(static_cast<float>(rd_u32(cp + 8)) / 255.0f, 0.0f, 1.0f),
      };
    }
    float active_dir_light = 0.0f;
    std::array<Vec3, 3> ld{}, lc{};
    for (int l = 0; l < 3; ++l) {
      const std::uint8_t* dp = icon_sys.data() + 80 + l * 16;
      const std::uint8_t* cp = icon_sys.data() + 128 + l * 16;
      ld[l] = {rd_f32(dp + 0), -rd_f32(dp + 4), -rd_f32(dp + 8)};
      const float len = std::sqrt(ld[l].x * ld[l].x + ld[l].y * ld[l].y + ld[l].z * ld[l].z);
      if (len > 1e-4f) {
        ld[l].x /= len; ld[l].y /= len; ld[l].z /= len;
        lc[l] = {std::clamp(rd_f32(cp + 0), 0.0f, 1.2f),
                 std::clamp(rd_f32(cp + 4), 0.0f, 1.2f),
                 std::clamp(rd_f32(cp + 8), 0.0f, 1.2f)};
        active_dir_light += lc[l].x + lc[l].y + lc[l].z;
      } else {
        ld[l] = {0.0f, 0.0f, 0.0f};
        lc[l] = {0.0f, 0.0f, 0.0f};
      }
    }
    const Vec3 amb{std::clamp(rd_f32(icon_sys.data() + 176), 0.0f, 1.0f),
                   std::clamp(rd_f32(icon_sys.data() + 180), 0.0f, 1.0f),
                   std::clamp(rd_f32(icon_sys.data() + 184), 0.0f, 1.0f)};
    if (active_dir_light > 0.15f) {
      light_dir = ld;
      light_col = lc;
      ambient = {std::max(amb.x, 0.32f), std::max(amb.y, 0.32f), std::max(amb.z, 0.32f)};
    } else if (amb.x + amb.y + amb.z > 0.25f) {
      // Some games (e.g. Burnout 3) leave directional vectors zero and rely on ambient + soft key
      ambient = {std::max(amb.x, 0.45f), std::max(amb.y, 0.45f), std::max(amb.z, 0.45f)};
      light_col = {{{0.55f, 0.55f, 0.55f}, {0.25f, 0.25f, 0.28f}, {0.0f, 0.0f, 0.0f}}};
    }
  }

  // Render at 2x supersampled resolution (256x256) and box-downsample to 128x128 for crisp AA
  constexpr int kOutSize = 128;
  constexpr int kSize = 256;
  std::vector<std::uint8_t> rgba(kSize * kSize * 4, 0);
  std::vector<float> zbuf(kSize * kSize, -1e9f);

  // Fill rounded icon.sys 4-corner gradient backdrop when bg_alpha > 0
  if (bg_alpha > 0.02f) {
    constexpr float kRad = 36.0f;
    for (int y = 0; y < kSize; ++y) {
      const float fy = static_cast<float>(y) / static_cast<float>(kSize - 1);
      for (int x = 0; x < kSize; ++x) {
        const float fx = static_cast<float>(x) / static_cast<float>(kSize - 1);
        const float dx = std::max(0.0f, std::max(kRad - static_cast<float>(x), static_cast<float>(x) - (kSize - 1 - kRad)));
        const float dy = std::max(0.0f, std::max(kRad - static_cast<float>(y), static_cast<float>(y) - (kSize - 1 - kRad)));
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > kRad + 1.0f) continue;
        const float aa = std::clamp(kRad + 1.0f - dist, 0.0f, 1.0f);
        auto bilerp = [&](int ch) {
          const float top = bg_col[0][ch] * (1.0f - fx) + bg_col[1][ch] * fx;
          const float bot = bg_col[2][ch] * (1.0f - fx) + bg_col[3][ch] * fx;
          return top * (1.0f - fy) + bot * fy;
        };
        const float a = std::clamp(bg_alpha * 0.78f * aa, 0.0f, 0.90f);
        std::uint8_t* dst = &rgba[(y * kSize + x) * 4];
        dst[0] = static_cast<std::uint8_t>(std::clamp(bilerp(0), 0.0f, 1.0f) * 255.0f);
        dst[1] = static_cast<std::uint8_t>(std::clamp(bilerp(1), 0.0f, 1.0f) * 255.0f);
        dst[2] = static_cast<std::uint8_t>(std::clamp(bilerp(2), 0.0f, 1.0f) * 255.0f);
        dst[3] = static_cast<std::uint8_t>(a * 255.0f);
      }
    }
  }

  // Fit mesh bounding sphere into camera with iconic gentle 3D presentation angle
  const Vec3 center{(vmin.x + vmax.x) * 0.5f, (vmin.y + vmax.y) * 0.5f, (vmin.z + vmax.z) * 0.5f};
  float radius = 0.001f;
  for (const auto& v : verts) {
    const float dx = v.pos.x - center.x, dy = v.pos.y - center.y, dz = v.pos.z - center.z;
    radius = std::max(radius, std::sqrt(dx * dx + dy * dy + dz * dz));
  }

  constexpr float kYaw = -0.26f;  // ~15 deg hero 3/4 turn facing viewer
  constexpr float kPitch = 0.18f; // ~10 deg gentle downward presentation angle
  const float cy = std::cos(kYaw), sy = std::sin(kYaw);
  const float cp = std::cos(kPitch), sp = std::sin(kPitch);

  auto rot = [&](Vec3 p) -> Vec3 {
    const float x1 = p.x * cy + p.z * sy;
    const float z1 = -p.x * sy + p.z * cy;
    const float y2 = p.y * cp - z1 * sp;
    const float z2 = p.y * sp + z1 * cp;
    return {x1, y2, z2};
  };

  struct ScreenV {
    float sx{}, sy{}, sz{}, inv_z{};
    float u{}, v{};
    float r{}, g{}, b{};
  };

  const float cam_dist = 3.0f * radius;
  const float proj_scale = static_cast<float>(kSize) * 1.18f;
  std::vector<ScreenV> sv(vert_count);
  for (std::uint32_t i = 0; i < vert_count; ++i) {
    const auto& v = verts[i];
    const Vec3 rel{v.pos.x - center.x, v.pos.y - center.y, v.pos.z - center.z};
    const Vec3 p = rot(rel);
    const Vec3 n = rot(v.norm);
    const float z_cam = std::max(0.25f * radius, cam_dist - p.z);
    const float inv_z = 1.0f / z_cam;
    sv[i].sx = static_cast<float>(kSize) * 0.5f + p.x * inv_z * proj_scale;
    sv[i].sy = static_cast<float>(kSize) * 0.5f - p.y * inv_z * proj_scale;
    sv[i].sz = p.z;
    sv[i].inv_z = inv_z;
    sv[i].u = v.u * inv_z;
    sv[i].v = v.v * inv_z;

    // Evaluate directional + ambient lighting (use rotated lights in view space, or object-space normals)
    float lr = ambient.x, lg = ambient.y, lb = ambient.z;
    for (int l = 0; l < 3; ++l) {
      const Vec3 ld_view = rot(light_dir[l]);
      const float ndl = std::max(0.0f, n.x * ld_view.x + n.y * ld_view.y + n.z * ld_view.z);
      lr += ndl * light_col[l].x;
      lg += ndl * light_col[l].y;
      lb += ndl * light_col[l].z;
    }
    // Gentle camera fill so front-facing textured icons stay crisp and never crush to black
    const float cam_fill = std::max(0.0f, n.z) * 0.35f;
    sv[i].r = std::min(1.15f, v.r * (lr + cam_fill)) * inv_z;
    sv[i].g = std::min(1.15f, v.g * (lg + cam_fill)) * inv_z;
    sv[i].b = std::min(1.15f, v.b * (lb + cam_fill)) * inv_z;
  }

  auto edge = [](float ax, float ay, float bx, float by, float cx, float cy_p) -> float {
    return (cx - ax) * (by - ay) - (cy_p - ay) * (bx - ax);
  };

  for (std::uint32_t i = 0; i + 2 < vert_count; i += 3) {
    const auto& a = sv[i];
    const auto& b = sv[i + 1];
    const auto& c = sv[i + 2];
    const float area = edge(a.sx, a.sy, b.sx, b.sy, c.sx, c.sy);
    if (std::abs(area) < 1e-4f) continue;
    const float inv_area = 1.0f / area;

    const int min_x = std::max(0, static_cast<int>(std::floor(std::min({a.sx, b.sx, c.sx}))));
    const int max_x = std::min(kSize - 1, static_cast<int>(std::ceil(std::max({a.sx, b.sx, c.sx}))));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min({a.sy, b.sy, c.sy}))));
    const int max_y = std::min(kSize - 1, static_cast<int>(std::ceil(std::max({a.sy, b.sy, c.sy}))));

    for (int y = min_y; y <= max_y; ++y) {
      const float py = static_cast<float>(y) + 0.5f;
      for (int x = min_x; x <= max_x; ++x) {
        const float px = static_cast<float>(x) + 0.5f;
        const float w0 = edge(b.sx, b.sy, c.sx, c.sy, px, py) * inv_area;
        const float w1 = edge(c.sx, c.sy, a.sx, a.sy, px, py) * inv_area;
        const float w2 = 1.0f - w0 - w1;
        if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
        const float z = w0 * a.sz + w1 * b.sz + w2 * c.sz;
        const std::size_t idx = static_cast<std::size_t>(y * kSize + x);
        if (z <= zbuf[idx]) continue;
        zbuf[idx] = z;

        const float iz = w0 * a.inv_z + w1 * b.inv_z + w2 * c.inv_z;
        const float z_corr = (iz > 1e-7f) ? (1.0f / iz) : 1.0f;
        float cr = (w0 * a.r + w1 * b.r + w2 * c.r) * z_corr;
        float cg = (w0 * a.g + w1 * b.g + w2 * c.g) * z_corr;
        float cb_c = (w0 * a.b + w1 * b.b + w2 * c.b) * z_corr;
        if (has_texture) {
          float tu = (w0 * a.u + w1 * b.u + w2 * c.u) * z_corr;
          float tv = (w0 * a.v + w1 * b.v + w2 * c.v) * z_corr;
          tu = tu - std::floor(tu);
          tv = tv - std::floor(tv);
          const float fx = tu * 127.0f;
          const float fy = tv * 127.0f;
          const int tx0 = std::clamp(static_cast<int>(fx), 0, 127);
          const int ty0 = std::clamp(static_cast<int>(fy), 0, 127);
          const int tx1 = std::min(tx0 + 1, 127);
          const int ty1 = std::min(ty0 + 1, 127);
          const float wx = fx - static_cast<float>(tx0);
          const float wy = fy - static_cast<float>(ty0);
          const std::uint8_t* p00 = &tex_rgba[(ty0 * 128 + tx0) * 4];
          const std::uint8_t* p10 = &tex_rgba[(ty0 * 128 + tx1) * 4];
          const std::uint8_t* p01 = &tex_rgba[(ty1 * 128 + tx0) * 4];
          const std::uint8_t* p11 = &tex_rgba[(ty1 * 128 + tx1) * 4];
          auto bilerp_tex = [&](int ch) {
            const float top = static_cast<float>(p00[ch]) * (1.0f - wx) + static_cast<float>(p10[ch]) * wx;
            const float bot = static_cast<float>(p01[ch]) * (1.0f - wx) + static_cast<float>(p11[ch]) * wx;
            return (top * (1.0f - wy) + bot * wy) / 255.0f;
          };
          cr *= bilerp_tex(0);
          cg *= bilerp_tex(1);
          cb_c *= bilerp_tex(2);
        }
        std::uint8_t* dst = &rgba[idx * 4];
        dst[0] = static_cast<std::uint8_t>(std::clamp(cr, 0.0f, 1.0f) * 255.0f);
        dst[1] = static_cast<std::uint8_t>(std::clamp(cg, 0.0f, 1.0f) * 255.0f);
        dst[2] = static_cast<std::uint8_t>(std::clamp(cb_c, 0.0f, 1.0f) * 255.0f);
        dst[3] = 255u;
      }
    }
  }

  // 2x2 premultiplied box downsample (256x256 -> 128x128)
  std::vector<std::uint8_t> out_rgba(kOutSize * kOutSize * 4, 0);
  for (int y = 0; y < kOutSize; ++y) {
    for (int x = 0; x < kOutSize; ++x) {
      float pr = 0.0f, pg = 0.0f, pb = 0.0f, pa = 0.0f;
      for (int sy_i = 0; sy_i < 2; ++sy_i) {
        for (int sx_i = 0; sx_i < 2; ++sx_i) {
          const std::uint8_t* sp = &rgba[((y * 2 + sy_i) * kSize + (x * 2 + sx_i)) * 4];
          const float a = static_cast<float>(sp[3]) / 255.0f;
          pr += (static_cast<float>(sp[0]) / 255.0f) * a;
          pg += (static_cast<float>(sp[1]) / 255.0f) * a;
          pb += (static_cast<float>(sp[2]) / 255.0f) * a;
          pa += a;
        }
      }
      std::uint8_t* dst = &out_rgba[(y * kOutSize + x) * 4];
      const float avg_a = pa * 0.25f;
      if (pa > 1e-4f) {
        dst[0] = static_cast<std::uint8_t>(std::clamp(pr / pa, 0.0f, 1.0f) * 255.0f);
        dst[1] = static_cast<std::uint8_t>(std::clamp(pg / pa, 0.0f, 1.0f) * 255.0f);
        dst[2] = static_cast<std::uint8_t>(std::clamp(pb / pa, 0.0f, 1.0f) * 255.0f);
      }
      dst[3] = static_cast<std::uint8_t>(std::clamp(avg_a, 0.0f, 1.0f) * 255.0f);
    }
  }

  try {
    write_file_atomic(out_path, encode_rgba_png(out_rgba.data(), kOutSize, kOutSize));
    return out_path;
  } catch (...) {
    return {};
  }
}

// ============================================================================
// PS2 Hamming ECC (exact Sony / PCSX2 3-byte ECC per 128-byte chunk)
// ============================================================================

constexpr std::array<std::uint8_t, 256> make_parity_table() noexcept {
  std::array<std::uint8_t, 256> t{};
  for (int i = 0; i < 256; ++i) {
    int p = 0;
    for (int b = 0; b < 8; ++b) p ^= (i >> b) & 1;
    t[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(p);
  }
  return t;
}

constexpr auto kParity = make_parity_table();

void compute_ps2_ecc_128(const std::uint8_t* data, std::uint8_t ecc[3]) noexcept {
  static constexpr std::uint8_t kColumnParity[256] = {
      0x00,0x07,0x16,0x11,0x25,0x22,0x33,0x34,0x49,0x4E,0x5F,0x58,0x6C,0x6B,0x7A,0x7D,
      0x52,0x55,0x44,0x43,0x77,0x70,0x61,0x66,0x1B,0x1C,0x0D,0x0A,0x3E,0x39,0x28,0x2F,
      0x64,0x63,0x72,0x75,0x41,0x46,0x57,0x50,0x2D,0x2A,0x3B,0x3C,0x08,0x0F,0x1E,0x19,
      0x36,0x31,0x20,0x27,0x13,0x14,0x05,0x02,0x7F,0x78,0x69,0x6E,0x5A,0x5D,0x4C,0x4B,
      0x76,0x71,0x60,0x67,0x53,0x54,0x45,0x42,0x3F,0x38,0x29,0x2E,0x1A,0x1D,0x0C,0x0B,
      0x24,0x23,0x32,0x35,0x01,0x06,0x17,0x10,0x6D,0x6A,0x7B,0x7C,0x48,0x4F,0x5E,0x59,
      0x12,0x15,0x04,0x03,0x37,0x30,0x21,0x26,0x5B,0x5C,0x4D,0x4A,0x7E,0x79,0x68,0x6F,
      0x40,0x47,0x56,0x51,0x65,0x62,0x73,0x74,0x09,0x0E,0x1F,0x18,0x2C,0x2B,0x3A,0x3D,
      0x79,0x7E,0x6F,0x68,0x5C,0x5B,0x4A,0x4D,0x30,0x37,0x26,0x21,0x15,0x12,0x03,0x04,
      0x2B,0x2C,0x3D,0x3A,0x0E,0x09,0x18,0x1F,0x62,0x65,0x74,0x73,0x47,0x40,0x51,0x56,
      0x1D,0x1A,0x0B,0x0C,0x38,0x3F,0x2E,0x29,0x54,0x53,0x42,0x45,0x71,0x76,0x67,0x60,
      0x4F,0x48,0x59,0x5E,0x6A,0x6D,0x7C,0x7B,0x06,0x01,0x10,0x17,0x23,0x24,0x35,0x32,
      0x0F,0x08,0x19,0x1E,0x2A,0x2D,0x3C,0x3B,0x46,0x41,0x50,0x57,0x63,0x64,0x75,0x72,
      0x5D,0x5A,0x4B,0x4C,0x78,0x7F,0x6E,0x69,0x14,0x13,0x02,0x05,0x31,0x36,0x27,0x20,
      0x6B,0x6C,0x7D,0x7A,0x4E,0x49,0x58,0x5F,0x22,0x25,0x34,0x33,0x07,0x00,0x11,0x16,
      0x39,0x3E,0x2F,0x28,0x1C,0x1B,0x0A,0x0D,0x70,0x77,0x66,0x61,0x55,0x52,0x43,0x44,
  };
  std::uint8_t cp = 0, lp0 = 0, lp1 = 0;
  for (int i = 0; i < 128; ++i) {
    const std::uint8_t v = data[i];
    cp ^= kColumnParity[v];
    if (kParity[v]) {
      lp0 ^= static_cast<std::uint8_t>(~i);
      lp1 ^= static_cast<std::uint8_t>(i);
    }
  }
  ecc[0] = static_cast<std::uint8_t>(~cp) & 0x77u;
  ecc[1] = static_cast<std::uint8_t>(~lp0) & 0x7Fu;
  ecc[2] = static_cast<std::uint8_t>(~lp1) & 0x7Fu;
}

void write_ps2_page_ecc(std::uint8_t* raw_page, std::size_t page_len, bool has_ecc) noexcept {
  if (!has_ecc) return;
  const std::size_t chunks = page_len / 128;
  std::uint8_t* spare = raw_page + page_len;
  std::memset(spare, 0xFF, chunks * 4);
  for (std::size_t c = 0; c < chunks; ++c) {
    compute_ps2_ecc_128(raw_page + c * 128, spare + c * 3);
  }
}

void fill_ps2_timestamp(std::uint8_t out[8]) noexcept {
  const auto now = std::chrono::system_clock::now();
  const std::time_t tt = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &tt);
#else
  localtime_r(&tt, &tm);
#endif
  out[0] = 0;
  out[1] = static_cast<std::uint8_t>(tm.tm_sec);
  out[2] = static_cast<std::uint8_t>(tm.tm_min);
  out[3] = static_cast<std::uint8_t>(tm.tm_hour);
  out[4] = static_cast<std::uint8_t>(tm.tm_mday);
  out[5] = static_cast<std::uint8_t>(tm.tm_mon + 1);
  wr_u16(out + 6, static_cast<std::uint16_t>(tm.tm_year + 1900));
}

std::string format_ps2_timestamp(const std::uint8_t ts[8]) {
  const std::uint16_t year = rd_u16(ts + 6);
  const unsigned mon = ts[5];
  const unsigned day = ts[4];
  const unsigned hr = ts[3];
  const unsigned min = ts[2];
  if (year < 1995 || year > 2200 || mon < 1 || mon > 12 || day < 1 || day > 31) return {};
  char buf[32]{};
  std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u", year, mon, day, hr % 24, min % 60);
  return buf;
}

// ============================================================================
// PS1 Memory Card Helpers
// ============================================================================

std::uint8_t ps1_frame_xor(const std::uint8_t* frame) noexcept {
  std::uint8_t x = 0;
  for (std::size_t i = 0; i < 127; ++i) x ^= frame[i];
  return x;
}

std::vector<std::uint8_t> build_formatted_ps1_image() {
  std::vector<std::uint8_t> img(kPs1CardBytes, 0x00);
  // Frame 0: "MC" header
  img[0] = 'M';
  img[1] = 'C';
  img[127] = ps1_frame_xor(img.data());
  // Frames 1..15: free directory slots
  for (int slot = 1; slot <= 15; ++slot) {
    std::uint8_t* f = img.data() + slot * kPs1FrameBytes;
    f[0] = 0xA0;
    f[8] = 0xFF;
    f[9] = 0xFF;
    f[127] = ps1_frame_xor(f);
  }
  // Frames 16..35: broken sector list (none = 0xFFFFFFFF)
  for (int i = 16; i < 36; ++i) {
    std::uint8_t* f = img.data() + i * kPs1FrameBytes;
    f[0] = 0xFF;
    f[1] = 0xFF;
    f[2] = 0xFF;
    f[3] = 0xFF;
    f[8] = 0xFF;
    f[9] = 0xFF;
    f[127] = ps1_frame_xor(f);
  }
  return img;
}

MemoryCardInfo parse_ps1_card(const fs::path& path, const std::vector<std::uint8_t>& img) {
  MemoryCardInfo info;
  info.path = path;
  info.name = utf8_path(path.stem());
  info.display_name = pretty_memory_card_name(info.name, MemoryCardKind::ps1);
  info.kind = MemoryCardKind::ps1;
  info.total_bytes = 15 * kPs1BlockBytes;
  if (img.size() < kPs1CardBytes || img[0] != 'M' || img[1] != 'C') {
    info.formatted = false;
    info.free_blocks = 0;
    info.free_bytes = 0;
    return info;
  }
  info.formatted = true;
  int used_blocks = 0;
  for (int slot = 1; slot <= 15; ++slot) {
    const std::uint8_t* f = img.data() + slot * kPs1FrameBytes;
    const std::uint8_t state = f[0];
    if (state == 0x51 || state == 0x52 || state == 0x53) ++used_blocks;
    if (state != 0x51) continue;

    MemoryCardSave save;
    save.first_block = slot;
    // Count chain blocks
    std::uint32_t chain_blocks = 1;
    std::uint16_t next = rd_u16(f + 8);
    std::set<int> visited{slot};
    while (next < 15 && chain_blocks < 15) {
      const int next_slot = static_cast<int>(next) + 1;
      if (!visited.insert(next_slot).second) break;
      ++chain_blocks;
      next = rd_u16(img.data() + next_slot * kPs1FrameBytes + 8);
    }
    const std::uint32_t raw_size = rd_u32(f + 4);
    save.blocks = std::max<std::uint32_t>(1, chain_blocks);
    save.size_bytes = raw_size > 0 ? raw_size : save.blocks * static_cast<std::uint32_t>(kPs1BlockBytes);
    save.file_count = 1;

    char id_buf[21]{};
    std::memcpy(id_buf, f + 10, 20);
    save.id = trim_ws(id_buf);
    if (save.id.empty()) save.id = "SLOT-" + std::to_string(slot);

    const std::uint8_t* blk = img.data() + slot * kPs1BlockBytes;
    if (blk[0] == 'S' && blk[1] == 'C') {
      save.title = decode_sjis_title(blk + 4, 64);
      save.icon_path = render_ps1_save_icon(path, save.id, blk);
    }
    if (save.title.empty()) save.title = save.id;
    info.saves.push_back(std::move(save));
  }
  info.free_blocks = std::max(0, 15 - used_blocks);
  info.free_bytes = static_cast<std::uint64_t>(info.free_blocks) * kPs1BlockBytes;
  return info;
}

// ============================================================================
// PS2 Memory Card Image Helper (supports both 8 MB+ECC and 8 MB raw)
// ============================================================================

struct Ps2Image {
  std::vector<std::uint8_t> raw;
  bool formatted{false};
  bool has_ecc{true};
  std::uint16_t page_len{kPs2PageLen};
  std::uint16_t pages_per_cluster{kPs2PagesPerCluster};
  std::uint32_t clusters_per_card{kPs2ClustersPerCard};
  std::uint32_t alloc_offset{kPs2AllocOffset};
  std::uint32_t alloc_end{kPs2AllocEnd};
  std::uint32_t rootdir_cluster{0};
  std::size_t raw_page_stride{kPs2RawPageEcc};
  std::vector<std::uint32_t> fat_cluster_addrs;
  std::vector<std::uint32_t> fat;

  [[nodiscard]] std::size_t cluster_bytes() const noexcept {
    return static_cast<std::size_t>(page_len) * pages_per_cluster;
  }

  bool read_page(std::uint32_t page_idx, std::uint8_t* out) const noexcept {
    const std::size_t off = static_cast<std::size_t>(page_idx) * raw_page_stride;
    if (off + page_len > raw.size()) return false;
    std::memcpy(out, raw.data() + off, page_len);
    return true;
  }

  void write_page(std::uint32_t page_idx, const std::uint8_t* data) {
    const std::size_t off = static_cast<std::size_t>(page_idx) * raw_page_stride;
    if (off + raw_page_stride > raw.size())
      throw std::runtime_error("PS2 memory card page index out of bounds.");
    std::memcpy(raw.data() + off, data, page_len);
    write_ps2_page_ecc(raw.data() + off, page_len, has_ecc);
  }

  std::vector<std::uint8_t> read_cluster(std::uint32_t abs_cluster) const {
    std::vector<std::uint8_t> out(cluster_bytes(), 0);
    for (std::uint32_t p = 0; p < pages_per_cluster; ++p) {
      read_page(abs_cluster * pages_per_cluster + p, out.data() + p * page_len);
    }
    return out;
  }

  void write_cluster(std::uint32_t abs_cluster, const std::uint8_t* data) {
    for (std::uint32_t p = 0; p < pages_per_cluster; ++p) {
      write_page(abs_cluster * pages_per_cluster + p, data + p * page_len);
    }
  }

  void flush_fat() {
    const std::size_t entries_per_cluster = cluster_bytes() / 4;
    std::vector<std::uint8_t> buf(cluster_bytes(), 0);
    for (std::size_t i = 0; i < fat_cluster_addrs.size(); ++i) {
      for (std::size_t j = 0; j < entries_per_cluster; ++j) {
        const std::size_t idx = i * entries_per_cluster + j;
        const std::uint32_t val = idx < fat.size() ? fat[idx] : 0x7FFFFFFFu;
        wr_u32(buf.data() + j * 4, val);
      }
      write_cluster(fat_cluster_addrs[i], buf.data());
    }
  }

  std::vector<std::uint32_t> follow_chain(std::uint32_t start_cluster) const {
    std::vector<std::uint32_t> chain;
    std::set<std::uint32_t> seen;
    std::uint32_t c = start_cluster;
    while (c < fat.size() && c != 0xFFFFFFFFu && c != 0x7FFFFFFFu && seen.insert(c).second && chain.size() < 8192) {
      chain.push_back(c);
      const std::uint32_t nxt = fat[c];
      if (nxt == 0xFFFFFFFFu || (nxt & 0x80000000u) == 0) break;
      c = nxt & 0x7FFFFFFFu;
    }
    return chain;
  }

  std::vector<std::uint8_t> read_chain_bytes(std::uint32_t start_cluster) const {
    const auto chain = follow_chain(start_cluster);
    std::vector<std::uint8_t> out;
    out.reserve(chain.size() * cluster_bytes());
    for (const auto c : chain) {
      const auto clus = read_cluster(alloc_offset + c);
      out.insert(out.end(), clus.begin(), clus.end());
    }
    return out;
  }

  void free_chain(std::uint32_t start_cluster) {
    for (const auto c : follow_chain(start_cluster)) {
      if (c < fat.size()) fat[c] = 0x7FFFFFFFu;
    }
  }

  std::uint32_t count_free_clusters() const noexcept {
    std::uint32_t count = 0;
    const std::size_t limit = std::min<std::size_t>(fat.size(), alloc_end);
    for (std::size_t i = 0; i < limit; ++i) {
      if ((fat[i] & 0x80000000u) == 0) ++count;
    }
    return count;
  }

  std::vector<std::uint32_t> allocate_chain(std::size_t count) {
    if (count == 0) return {};
    std::vector<std::uint32_t> allocated;
    allocated.reserve(count);
    const std::size_t limit = std::min<std::size_t>(fat.size(), alloc_end);
    for (std::size_t i = 0; i < limit && allocated.size() < count; ++i) {
      if ((fat[i] & 0x80000000u) == 0) allocated.push_back(static_cast<std::uint32_t>(i));
    }
    if (allocated.size() < count)
      throw std::runtime_error("Not enough free space on the destination PS2 memory card.");
    for (std::size_t i = 0; i < allocated.size(); ++i) {
      fat[allocated[i]] = (i + 1 < allocated.size()) ? (0x80000000u | allocated[i + 1]) : 0xFFFFFFFFu;
    }
    return allocated;
  }

  std::uint32_t write_new_file(const std::vector<std::uint8_t>& data) {
    if (data.empty()) return 0xFFFFFFFFu;
    const std::size_t cb = cluster_bytes();
    const std::size_t needed = (data.size() + cb - 1) / cb;
    const auto chain = allocate_chain(needed);
    std::vector<std::uint8_t> clus(cb, 0);
    for (std::size_t i = 0; i < chain.size(); ++i) {
      std::fill(clus.begin(), clus.end(), 0);
      const std::size_t offset = i * cb;
      const std::size_t n = std::min(cb, data.size() - offset);
      std::memcpy(clus.data(), data.data() + offset, n);
      write_cluster(alloc_offset + chain[i], clus.data());
    }
    return chain.front();
  }
};

Ps2Image load_ps2_image(const fs::path& path) {
  Ps2Image img;
  img.raw = read_file_bytes(path, 64 * 1024 * 1024);
  if (img.raw.size() < 340 || std::memcmp(img.raw.data(), kPs2Magic.data(), kPs2Magic.size()) != 0) {
    img.formatted = false;
    return img;
  }
  img.page_len = rd_u16(img.raw.data() + 40);
  img.pages_per_cluster = rd_u16(img.raw.data() + 42);
  img.clusters_per_card = rd_u32(img.raw.data() + 48);
  img.alloc_offset = rd_u32(img.raw.data() + 52);
  img.alloc_end = rd_u32(img.raw.data() + 56);
  img.rootdir_cluster = rd_u32(img.raw.data() + 60);

  if (img.page_len != 512 || img.pages_per_cluster == 0 || img.clusters_per_card == 0 ||
      img.clusters_per_card > 65536 || img.alloc_offset >= img.clusters_per_card) {
    img.formatted = false;
    return img;
  }
  const std::size_t total_pages = static_cast<std::size_t>(img.clusters_per_card) * img.pages_per_cluster;
  const std::size_t ecc_stride = img.page_len + (img.page_len / 128) * 4;
  if (img.raw.size() == total_pages * ecc_stride) {
    img.has_ecc = true;
    img.raw_page_stride = ecc_stride;
  } else if (img.raw.size() == total_pages * img.page_len) {
    img.has_ecc = false;
    img.raw_page_stride = img.page_len;
  } else {
    img.formatted = false;
    return img;
  }

  for (int i = 0; i < 32; ++i) {
    const std::uint32_t ifc = rd_u32(img.raw.data() + 80 + i * 4);
    if (ifc == 0 || ifc == 0xFFFFFFFFu || ifc >= img.clusters_per_card) break;
    const auto ifc_buf = img.read_cluster(ifc);
    for (std::size_t j = 0; j + 4 <= ifc_buf.size(); j += 4) {
      const std::uint32_t fc = rd_u32(ifc_buf.data() + j);
      if (fc == 0 || fc == 0xFFFFFFFFu || fc >= img.clusters_per_card) break;
      img.fat_cluster_addrs.push_back(fc);
      const auto fat_buf = img.read_cluster(fc);
      for (std::size_t k = 0; k + 4 <= fat_buf.size(); k += 4) {
        img.fat.push_back(rd_u32(fat_buf.data() + k));
      }
    }
  }
  img.formatted = !img.fat.empty();
  return img;
}

std::vector<std::uint8_t> build_formatted_ps2_image() {
  Ps2Image img;
  img.raw.assign(kPs2CardBytesEcc, 0xFF);
  img.has_ecc = true;
  img.page_len = kPs2PageLen;
  img.pages_per_cluster = kPs2PagesPerCluster;
  img.clusters_per_card = kPs2ClustersPerCard;
  img.alloc_offset = kPs2AllocOffset;
  img.alloc_end = kPs2AllocEnd;
  img.rootdir_cluster = 0;
  img.raw_page_stride = kPs2RawPageEcc;

  // Page 0: Superblock
  std::array<std::uint8_t, kPs2PageLen> sb{};
  std::memcpy(sb.data(), kPs2Magic.data(), kPs2Magic.size());
  std::memcpy(sb.data() + 28, "1.2.0.0", 7);
  wr_u16(sb.data() + 40, kPs2PageLen);
  wr_u16(sb.data() + 42, kPs2PagesPerCluster);
  wr_u16(sb.data() + 44, kPs2PagesPerBlock);
  wr_u16(sb.data() + 46, 0xFF00u);
  wr_u32(sb.data() + 48, kPs2ClustersPerCard);
  wr_u32(sb.data() + 52, kPs2AllocOffset);
  wr_u32(sb.data() + 56, kPs2AllocEnd);
  wr_u32(sb.data() + 60, 0); // rootdir_cluster
  wr_u32(sb.data() + 64, kPs2BackupBlock1);
  wr_u32(sb.data() + 68, kPs2BackupBlock2);
  for (int i = 0; i < 32; ++i) wr_u32(sb.data() + 80 + i * 4, 0xFFFFFFFFu);
  wr_u32(sb.data() + 80, 8u); // ifc_list[0] = cluster 8
  for (int i = 0; i < 32; ++i) wr_u32(sb.data() + 208 + i * 4, 0xFFFFFFFFu);
  sb[336] = 2u;    // PS2 card type
  sb[337] = 0x2Bu; // ECC + bad-block + erase flags
  img.write_page(0, sb.data());

  // Cluster 8: Indirect FAT pointing to FAT clusters 9..40
  std::vector<std::uint8_t> ifc(img.cluster_bytes(), 0xFF);
  for (std::uint32_t i = 0; i < 32; ++i) {
    wr_u32(ifc.data() + i * 4, 9u + i);
    img.fat_cluster_addrs.push_back(9u + i);
  }
  img.write_cluster(8, ifc.data());

  // Clusters 9..40: FAT (cluster 0 = root dir EOF, 1..8191 = free)
  img.fat.assign(kPs2ClustersPerCard, 0x7FFFFFFFu);
  img.fat[0] = 0xFFFFFFFFu;
  img.flush_fat();

  // Cluster 41 + 0: Root directory with '.' and '..'
  std::vector<std::uint8_t> root(img.cluster_bytes(), 0);
  std::uint8_t ts[8]{};
  fill_ps2_timestamp(ts);
  // '.'
  wr_u16(root.data() + 0, 0x8427u);
  wr_u32(root.data() + 4, 2u);
  std::memcpy(root.data() + 8, ts, 8);
  wr_u32(root.data() + 16, 0u);
  std::memcpy(root.data() + 24, ts, 8);
  root[64] = '.';
  // '..'
  std::uint8_t* dotdot = root.data() + 512;
  wr_u16(dotdot + 0, 0x8427u);
  wr_u32(dotdot + 4, 0u);
  std::memcpy(dotdot + 8, ts, 8);
  wr_u32(dotdot + 16, 0u);
  std::memcpy(dotdot + 24, ts, 8);
  dotdot[64] = '.';
  dotdot[65] = '.';
  img.write_cluster(kPs2AllocOffset + 0, root.data());

  return img.raw;
}

MemoryCardInfo parse_ps2_card(const fs::path& path) {
  MemoryCardInfo info;
  info.path = path;
  info.name = utf8_path(path.stem());
  info.display_name = pretty_memory_card_name(info.name, MemoryCardKind::ps2);
  info.kind = MemoryCardKind::ps2;
  info.total_bytes = static_cast<std::uint64_t>(kPs2AllocEnd) * kPs2PageLen * kPs2PagesPerCluster;

  const auto img = load_ps2_image(path);
  info.formatted = img.formatted;
  if (!img.formatted) {
    info.free_bytes = 0;
    return info;
  }
  info.total_bytes = static_cast<std::uint64_t>(img.alloc_end) * img.cluster_bytes();
  info.free_bytes = static_cast<std::uint64_t>(img.count_free_clusters()) * img.cluster_bytes();

  const auto root = img.read_chain_bytes(img.rootdir_cluster);
  if (root.size() < 512) return info;
  const std::uint32_t root_count =
      std::min<std::uint32_t>(rd_u32(root.data() + 4), static_cast<std::uint32_t>(root.size() / 512));

  for (std::uint32_t i = 0; i < root_count; ++i) {
    const std::uint8_t* e = root.data() + i * 512;
    const std::uint16_t mode = rd_u16(e);
    if ((mode & 0x8000u) == 0 || (mode & 0x0020u) == 0) continue; // not an existing directory
    char name_buf[33]{};
    std::memcpy(name_buf, e + 64, 32);
    const std::string dirname(name_buf);
    if (dirname.empty() || dirname == "." || dirname == "..") continue;

    MemoryCardSave save;
    save.id = dirname;
    save.dir_index = i;
    save.modified = format_ps2_timestamp(e + 24);
    const std::uint32_t sub_len = rd_u32(e + 4);
    const std::uint32_t sub_cluster = rd_u32(e + 16);
    const auto sub = img.read_chain_bytes(sub_cluster);
    const std::uint32_t sub_count =
        std::min<std::uint32_t>(sub_len, static_cast<std::uint32_t>(sub.size() / 512));

    std::uint32_t total_sz = 0;
    std::uint32_t files = 0;
    std::vector<std::uint8_t> icon_sys_bytes;
    std::string ico_filename;
    std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> file_map; // lower_name -> (cluster, len)
    for (std::uint32_t j = 0; j < sub_count; ++j) {
      const std::uint8_t* se = sub.data() + j * 512;
      const std::uint16_t smode = rd_u16(se);
      if ((smode & 0x8000u) == 0 || (smode & 0x0020u) != 0) continue; // skip deleted or subdirs
      const std::uint32_t slen = rd_u32(se + 4);
      const std::uint32_t sclus = rd_u32(se + 16);
      char sname_buf[33]{};
      std::memcpy(sname_buf, se + 64, 32);
      const std::string sname(sname_buf);
      ++files;
      total_sz += slen;
      const auto low_name = lower_ascii(sname);
      file_map[low_name] = {sclus, slen};

      if (low_name == "icon.sys" && slen >= 260) {
        auto ic = img.read_chain_bytes(sclus);
        if (ic.size() > slen) ic.resize(slen);
        if (ic.size() >= 260 && std::memcmp(ic.data(), "PS2D", 4) == 0) {
          const std::size_t off2 = std::min<std::size_t>(rd_u16(ic.data() + 6), 68);
          save.title = decode_sjis_title(ic.data() + 192, off2);
          if (off2 < 68) {
            save.subtitle = decode_sjis_title(ic.data() + 192 + off2, 68 - off2);
          }
          if (ic.size() >= 324) {
            char ico_buf[65]{};
            std::memcpy(ico_buf, ic.data() + 260, 64);
            ico_filename = lower_ascii(trim_ws(ico_buf));
          }
          icon_sys_bytes = std::move(ic);
        }
      }
    }
    if (!ico_filename.empty()) {
      if (const auto fit = file_map.find(ico_filename); fit != file_map.end() && fit->second.second >= 20) {
        auto ico_bytes = img.read_chain_bytes(fit->second.first);
        if (ico_bytes.size() > fit->second.second) ico_bytes.resize(fit->second.second);
        save.icon_path = render_ps2_3d_save_icon(path, save.id, icon_sys_bytes, ico_bytes);
      }
    }
    if (save.title.empty()) save.title = save.id;
    save.size_bytes = total_sz;
    save.blocks = std::max<std::uint32_t>(1, (total_sz + 1023u) / 1024u);
    save.file_count = files;
    info.saves.push_back(std::move(save));
  }
  return info;
}

// ============================================================================
// Emulator INI Slot Read/Write (PCSX2.ini & DuckStation settings.ini)
// ============================================================================

struct SlotBindings {
  std::string slot1;
  std::string slot2;
};

SlotBindings read_ini_slots(const fs::path& ini, const std::string& section,
                            const std::string& k1_en, const std::string& k1_file,
                            const std::string& k2_en, const std::string& k2_file) {
  SlotBindings out;
  std::ifstream in(ini);
  if (!in) return out;
  std::string line;
  bool in_sec = false;
  bool en1 = true, en2 = true;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto t = trim_ws(line);
    if (t.empty() || t[0] == '#' || t[0] == ';') continue;
    if (t.front() == '[' && t.back() == ']') {
      in_sec = lower_ascii(t.substr(1, t.size() - 2)) == lower_ascii(section);
      continue;
    }
    if (!in_sec) continue;
    const auto eq = t.find('=');
    if (eq == std::string::npos) continue;
    const auto k = lower_ascii(trim_ws(t.substr(0, eq)));
    const auto v = trim_ws(t.substr(eq + 1));
    if (k == lower_ascii(k1_en)) en1 = (lower_ascii(v) != "false" && lower_ascii(v) != "none");
    else if (k == lower_ascii(k2_en)) en2 = (lower_ascii(v) != "false" && lower_ascii(v) != "none");
    else if (k == lower_ascii(k1_file)) out.slot1 = v;
    else if (k == lower_ascii(k2_file)) out.slot2 = v;
  }
  if (!en1) out.slot1.clear();
  if (!en2) out.slot2.clear();
  return out;
}

void update_ini_section_keys(const fs::path& ini, const std::string& section,
                             const std::map<std::string, std::string>& updates) {
  std::vector<std::string> lines;
  {
    std::ifstream in(ini);
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      lines.push_back(std::move(line));
    }
  }

  std::map<std::string, std::pair<std::string, std::string>> wanted;
  for (const auto& [k, v] : updates) wanted[lower_ascii(k)] = {k, v};
  std::set<std::string> written;

  bool in_sec = false;
  bool found_sec = false;
  std::size_t sec_end_idx = lines.size();

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto t = trim_ws(lines[i]);
    if (!t.empty() && t.front() == '[' && t.back() == ']') {
      if (in_sec) {
        sec_end_idx = i;
        in_sec = false;
      }
      if (lower_ascii(t.substr(1, t.size() - 2)) == lower_ascii(section)) {
        in_sec = true;
        found_sec = true;
      }
      continue;
    }
    if (!in_sec) continue;
    const auto eq = t.find('=');
    if (eq == std::string::npos) continue;
    const auto lk = lower_ascii(trim_ws(t.substr(0, eq)));
    if (const auto it = wanted.find(lk); it != wanted.end()) {
      lines[i] = it->second.first + " = " + it->second.second;
      written.insert(lk);
    }
  }

  std::vector<std::string> missing;
  for (const auto& [lk, kv] : wanted) {
    if (!written.contains(lk)) missing.push_back(kv.first + " = " + kv.second);
  }
  if (!found_sec) {
    if (!lines.empty() && !lines.back().empty()) lines.emplace_back();
    lines.push_back("[" + section + "]");
    for (const auto& m : missing) lines.push_back(m);
  } else if (!missing.empty()) {
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(sec_end_idx), missing.begin(), missing.end());
  }

  std::string out_text;
  for (const auto& l : lines) {
    out_text += l;
    out_text += '\n';
  }
  std::vector<std::uint8_t> bytes(out_text.begin(), out_text.end());
  write_file_atomic(ini, bytes);
}

bool same_card_ref(const fs::path& card_path, const std::string& ini_val) {
  if (ini_val.empty()) return false;
  const auto p = path_utf8(ini_val);
  if (lower_ascii(utf8_path(p.filename())) == lower_ascii(utf8_path(card_path.filename()))) return true;
  std::error_code ec;
  return fs::weakly_canonical(p, ec) == fs::weakly_canonical(card_path, ec);
}

MemoryCardKind kind_from_extension(const fs::path& p) {
  const auto ext = lower_ascii(utf8_path(p.extension()));
  if (ext == ".ps2") return MemoryCardKind::ps2;
  if (ext == ".mcd" || ext == ".mcr" || ext == ".srm" || ext == ".mc") return MemoryCardKind::ps1;
  throw std::runtime_error("Unsupported memory card file extension.");
}

} // namespace

MemoryCardInfo inspect_memory_card(const fs::path& path) {
  const auto kind = kind_from_extension(path);
  if (kind == MemoryCardKind::ps1) {
    return parse_ps1_card(path, read_file_bytes(path, 2 * 1024 * 1024));
  }
  return parse_ps2_card(path);
}

fs::path default_memory_card_directory(MemoryCardKind kind, const MemoryCardDirectoryOptions& options) {
  if (!options.extra_directories.empty()) return options.extra_directories.front();
  if (options.include_defaults) {
    if (kind == MemoryCardKind::ps2) {
      const auto dirs = pcsx2_data_directories(options.pcsx2_executable);
      if (!dirs.empty()) return dirs.front() / "memcards";
    } else {
      const auto dirs = duckstation_data_directories(options.duckstation_executable);
      if (!dirs.empty()) return dirs.front() / "memcards";
    }
  }
  return integrations::user_data_directory() / "memcards" / (kind == MemoryCardKind::ps2 ? "PS2" : "PS1");
}

std::vector<MemoryCardInfo> discover_memory_cards(const MemoryCardDirectoryOptions& options) {
  std::vector<fs::path> search_dirs = options.extra_directories;
  SlotBindings ps2_slots, ps1_slots;

  if (options.include_defaults) {
    const auto pcsx2_dirs = pcsx2_data_directories(options.pcsx2_executable);
    for (const auto& d : pcsx2_dirs) {
      search_dirs.push_back(d / "memcards");
      if (ps2_slots.slot1.empty() && ps2_slots.slot2.empty()) {
        ps2_slots = read_ini_slots(d / "inis/PCSX2.ini", "MemoryCards",
                                   "Slot1_Enable", "Slot1_Filename", "Slot2_Enable", "Slot2_Filename");
      }
    }
    const auto ds_dirs = duckstation_data_directories(options.duckstation_executable);
    for (const auto& d : ds_dirs) {
      search_dirs.push_back(d / "memcards");
      if (ps1_slots.slot1.empty() && ps1_slots.slot2.empty()) {
        ps1_slots = read_ini_slots(d / "settings.ini", "MemoryCards",
                                   "Card1Type", "Card1Path", "Card2Type", "Card2Path");
      }
    }
    search_dirs.push_back(integrations::user_data_directory() / "memcards/PS2");
    search_dirs.push_back(integrations::user_data_directory() / "memcards/PS1");
  }

  std::set<std::string> seen;
  std::vector<MemoryCardInfo> result;
  for (const auto& dir : search_dirs) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec) || ec) continue;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const auto ext = lower_ascii(utf8_path(it->path().extension()));
      if (ext != ".ps2" && ext != ".mcd" && ext != ".mcr" && ext != ".srm") continue;
      const auto canonical = fs::weakly_canonical(it->path(), ec);
      const auto key = lower_ascii(utf8_path(canonical));
      if (!seen.insert(key).second) continue;
      try {
        auto card = inspect_memory_card(canonical);
        const auto& slots = (card.kind == MemoryCardKind::ps2) ? ps2_slots : ps1_slots;
        if (same_card_ref(card.path, slots.slot1)) card.assigned_slot = 1;
        else if (same_card_ref(card.path, slots.slot2)) card.assigned_slot = 2;
        result.push_back(std::move(card));
      } catch (const std::exception&) {
        continue;
      }
    }
  }

  std::ranges::sort(result, [](const MemoryCardInfo& a, const MemoryCardInfo& b) {
    if (a.assigned_slot != b.assigned_slot) {
      if (a.assigned_slot == 0) return false;
      if (b.assigned_slot == 0) return true;
      return a.assigned_slot < b.assigned_slot;
    }
    if (a.kind != b.kind) return a.kind == MemoryCardKind::ps2;
    return lower_ascii(a.name) < lower_ascii(b.name);
  });
  return result;
}

fs::path create_memory_card(MemoryCardKind kind, const std::string& name,
                            const fs::path& directory,
                            const MemoryCardDirectoryOptions& options) {
  const std::string clean = sanitize_card_filename(name);
  const fs::path dir = directory.empty() ? default_memory_card_directory(kind, options) : directory;
  const std::string ext = (kind == MemoryCardKind::ps2) ? ".ps2" : ".mcd";
  std::string filename = clean;
  if (!lower_ascii(filename).ends_with(ext)) filename += ext;
  const fs::path target = dir / path_utf8(filename);
  std::error_code ec;
  if (fs::exists(target, ec))
    throw std::runtime_error("A memory card with that name already exists.");
  const auto bytes = (kind == MemoryCardKind::ps2) ? build_formatted_ps2_image() : build_formatted_ps1_image();
  write_file_atomic(target, bytes);
  return fs::weakly_canonical(target, ec);
}

void format_memory_card(const fs::path& path, MemoryCardKind kind) {
  const auto bytes = (kind == MemoryCardKind::ps2) ? build_formatted_ps2_image() : build_formatted_ps1_image();
  write_file_atomic(path, bytes);
}

fs::path rename_memory_card(const fs::path& path, const std::string& new_name) {
  const auto kind = kind_from_extension(path);
  const std::string clean = sanitize_card_filename(new_name);
  const std::string ext = (kind == MemoryCardKind::ps2) ? ".ps2" : utf8_path(path.extension());
  std::string filename = clean;
  if (!lower_ascii(filename).ends_with(lower_ascii(ext))) filename += ext;
  const fs::path dest = path.parent_path() / path_utf8(filename);
  std::error_code ec;
  if (fs::exists(dest, ec))
    throw std::runtime_error("A memory card with that name already exists.");
  fs::rename(path, dest, ec);
  if (ec) throw std::runtime_error("Could not rename memory card: " + ec.message());
  return dest;
}

void delete_memory_card(const fs::path& path) {
  std::error_code ec;
  if (!fs::remove(path, ec) || ec)
    throw std::runtime_error("Could not delete memory card.");
}

void delete_memory_card_save(const fs::path& card_path, const std::string& save_id) {
  const auto kind = kind_from_extension(card_path);
  if (kind == MemoryCardKind::ps1) {
    auto img = read_file_bytes(card_path, 2 * 1024 * 1024);
    const auto info = parse_ps1_card(card_path, img);
    const auto it = std::ranges::find_if(info.saves, [&](const auto& s) { return s.id == save_id; });
    if (it == info.saves.end() || it->first_block < 1 || it->first_block > 15)
      throw std::runtime_error("Save entry not found on this PS1 memory card.");
    int cur = it->first_block;
    std::set<int> visited;
    while (cur >= 1 && cur <= 15 && visited.insert(cur).second) {
      std::uint8_t* f = img.data() + cur * kPs1FrameBytes;
      const std::uint16_t nxt = rd_u16(f + 8);
      std::memset(f, 0, kPs1FrameBytes);
      f[0] = 0xA0;
      f[8] = 0xFF;
      f[9] = 0xFF;
      f[127] = ps1_frame_xor(f);
      cur = (nxt < 15) ? (static_cast<int>(nxt) + 1) : -1;
    }
    write_file_atomic(card_path, img);
    return;
  }

  auto img = load_ps2_image(card_path);
  if (!img.formatted) throw std::runtime_error("PS2 memory card is not formatted.");
  const auto root_chain = img.follow_chain(img.rootdir_cluster);
  auto root = img.read_chain_bytes(img.rootdir_cluster);
  const std::uint32_t root_count =
      std::min<std::uint32_t>(rd_u32(root.data() + 4), static_cast<std::uint32_t>(root.size() / 512));

  bool deleted = false;
  for (std::uint32_t i = 0; i < root_count; ++i) {
    std::uint8_t* e = root.data() + i * 512;
    const std::uint16_t mode = rd_u16(e);
    if ((mode & 0x8000u) == 0 || (mode & 0x0020u) == 0) continue;
    char name_buf[33]{};
    std::memcpy(name_buf, e + 64, 32);
    if (save_id != name_buf) continue;

    const std::uint32_t sub_len = rd_u32(e + 4);
    const std::uint32_t sub_clus = rd_u32(e + 16);
    const auto sub = img.read_chain_bytes(sub_clus);
    const std::uint32_t sub_count =
        std::min<std::uint32_t>(sub_len, static_cast<std::uint32_t>(sub.size() / 512));
    for (std::uint32_t j = 0; j < sub_count; ++j) {
      const std::uint8_t* se = sub.data() + j * 512;
      const std::uint16_t smode = rd_u16(se);
      if ((smode & 0x8000u) == 0 || (smode & 0x0020u) != 0) continue;
      if (rd_u32(se + 4) > 0) img.free_chain(rd_u32(se + 16));
    }
    img.free_chain(sub_clus);
    wr_u16(e, static_cast<std::uint16_t>(mode & ~0x8000u));
    deleted = true;
    break;
  }
  if (!deleted) throw std::runtime_error("Save entry not found on this PS2 memory card.");

  // Flush updated root directory & FAT back to image
  const std::size_t cb = img.cluster_bytes();
  for (std::size_t idx = 0; idx < root_chain.size(); ++idx) {
    img.write_cluster(img.alloc_offset + root_chain[idx], root.data() + idx * cb);
  }
  img.flush_fat();
  write_file_atomic(card_path, img.raw);
}

void copy_memory_card_save(const fs::path& source_card, const std::string& save_id,
                           const fs::path& dest_card) {
  const auto src_kind = kind_from_extension(source_card);
  const auto dst_kind = kind_from_extension(dest_card);
  if (src_kind != dst_kind)
    throw std::runtime_error("Saves can only be copied between memory cards of the same format (PS1 to PS1, or PS2 to PS2).");
  std::error_code ec;
  if (fs::weakly_canonical(source_card, ec) == fs::weakly_canonical(dest_card, ec))
    throw std::runtime_error("Choose a different destination memory card.");

  if (src_kind == MemoryCardKind::ps1) {
    const auto src = read_file_bytes(source_card, 2 * 1024 * 1024);
    auto dst = read_file_bytes(dest_card, 2 * 1024 * 1024);
    const auto src_info = parse_ps1_card(source_card, src);
    const auto dst_info = parse_ps1_card(dest_card, dst);
    if (!src_info.formatted || !dst_info.formatted)
      throw std::runtime_error("Both PS1 memory cards must be formatted.");
    for (const auto& existing : dst_info.saves) {
      if (existing.id == save_id)
        throw std::runtime_error("This save already exists on the destination memory card.");
    }
    const auto it = std::ranges::find_if(src_info.saves, [&](const auto& s) { return s.id == save_id; });
    if (it == src_info.saves.end()) throw std::runtime_error("Source save not found.");

    // Collect source block chain
    std::vector<int> src_blocks;
    int cur = it->first_block;
    std::set<int> visited;
    while (cur >= 1 && cur <= 15 && visited.insert(cur).second) {
      src_blocks.push_back(cur);
      const std::uint16_t nxt = rd_u16(src.data() + cur * kPs1FrameBytes + 8);
      cur = (nxt < 15) ? (static_cast<int>(nxt) + 1) : -1;
    }

    // Find free slots on destination
    std::vector<int> dst_slots;
    for (int s = 1; s <= 15 && dst_slots.size() < src_blocks.size(); ++s) {
      const std::uint8_t st = dst[s * kPs1FrameBytes];
      if (st == 0xA0 || st == 0xA1 || st == 0xA2 || st == 0xA3) dst_slots.push_back(s);
    }
    if (dst_slots.size() < src_blocks.size())
      throw std::runtime_error("Not enough free blocks on the destination PS1 memory card.");

    for (std::size_t i = 0; i < src_blocks.size(); ++i) {
      const int sb = src_blocks[i];
      const int db = dst_slots[i];
      std::memcpy(dst.data() + db * kPs1BlockBytes, src.data() + sb * kPs1BlockBytes, kPs1BlockBytes);
      std::uint8_t* df = dst.data() + db * kPs1FrameBytes;
      std::memcpy(df, src.data() + sb * kPs1FrameBytes, kPs1FrameBytes);
      if (i == 0) df[0] = 0x51;
      else if (i + 1 < src_blocks.size()) df[0] = 0x52;
      else df[0] = 0x53;
      wr_u16(df + 8, (i + 1 < dst_slots.size()) ? static_cast<std::uint16_t>(dst_slots[i + 1] - 1) : 0xFFFFu);
      df[127] = ps1_frame_xor(df);
    }
    write_file_atomic(dest_card, dst);
    return;
  }

  // PS2 copy
  const auto src = load_ps2_image(source_card);
  auto dst = load_ps2_image(dest_card);
  if (!src.formatted || !dst.formatted)
    throw std::runtime_error("Both PS2 memory cards must be formatted.");

  // Check if already exists on destination
  const auto dst_info = parse_ps2_card(dest_card);
  for (const auto& existing : dst_info.saves) {
    if (existing.id == save_id)
      throw std::runtime_error("This save already exists on the destination memory card.");
  }

  // Read source save directory & all its files
  const auto src_root = src.read_chain_bytes(src.rootdir_cluster);
  const std::uint32_t src_root_count =
      std::min<std::uint32_t>(rd_u32(src_root.data() + 4), static_cast<std::uint32_t>(src_root.size() / 512));
  struct CopiedFile {
    std::array<std::uint8_t, 512> dirent{};
    std::vector<std::uint8_t> data;
  };
  std::array<std::uint8_t, 512> src_dir_entry{};
  std::vector<CopiedFile> files;
  bool found = false;

  for (std::uint32_t i = 0; i < src_root_count; ++i) {
    const std::uint8_t* e = src_root.data() + i * 512;
    const std::uint16_t mode = rd_u16(e);
    if ((mode & 0x8000u) == 0 || (mode & 0x0020u) == 0) continue;
    char name_buf[33]{};
    std::memcpy(name_buf, e + 64, 32);
    if (save_id != name_buf) continue;
    std::memcpy(src_dir_entry.data(), e, 512);
    const std::uint32_t sub_len = rd_u32(e + 4);
    const auto sub = src.read_chain_bytes(rd_u32(e + 16));
    const std::uint32_t sub_count =
        std::min<std::uint32_t>(sub_len, static_cast<std::uint32_t>(sub.size() / 512));
    for (std::uint32_t j = 0; j < sub_count; ++j) {
      const std::uint8_t* se = sub.data() + j * 512;
      const std::uint16_t smode = rd_u16(se);
      if ((smode & 0x8000u) == 0 || (smode & 0x0020u) != 0) continue;
      CopiedFile f;
      std::memcpy(f.dirent.data(), se, 512);
      const std::uint32_t slen = rd_u32(se + 4);
      if (slen > 0) {
        auto raw_f = src.read_chain_bytes(rd_u32(se + 16));
        raw_f.resize(std::min<std::size_t>(raw_f.size(), slen));
        f.data = std::move(raw_f);
      }
      files.push_back(std::move(f));
    }
    found = true;
    break;
  }
  if (!found) throw std::runtime_error("Source save not found.");

  // Write every file into destination card
  const std::uint32_t sub_entries = static_cast<std::uint32_t>(2 + files.size());
  std::vector<std::uint8_t> sub_buf(static_cast<std::size_t>(sub_entries) * 512, 0);
  // '.' and '..'
  wr_u16(sub_buf.data(), 0x8427u);
  wr_u32(sub_buf.data() + 4, 0u);
  std::memcpy(sub_buf.data() + 8, src_dir_entry.data() + 8, 8);
  std::memcpy(sub_buf.data() + 24, src_dir_entry.data() + 24, 8);
  sub_buf[64] = '.';
  wr_u16(sub_buf.data() + 512, 0x8427u);
  std::memcpy(sub_buf.data() + 512 + 8, src_dir_entry.data() + 8, 8);
  std::memcpy(sub_buf.data() + 512 + 24, src_dir_entry.data() + 24, 8);
  sub_buf[512 + 64] = '.';
  sub_buf[512 + 65] = '.';

  for (std::size_t idx = 0; idx < files.size(); ++idx) {
    const std::uint32_t first_c = dst.write_new_file(files[idx].data);
    std::uint8_t* de = sub_buf.data() + (2 + idx) * 512;
    std::memcpy(de, files[idx].dirent.data(), 512);
    wr_u32(de + 4, static_cast<std::uint32_t>(files[idx].data.size()));
    wr_u32(de + 16, first_c);
  }
  const std::uint32_t new_sub_cluster = dst.write_new_file(sub_buf);

  // Insert root directory entry (reuse a deleted slot or append)
  auto root_chain = dst.follow_chain(dst.rootdir_cluster);
  auto root = dst.read_chain_bytes(dst.rootdir_cluster);
  std::uint32_t root_count = rd_u32(root.data() + 4);
  int slot = -1;
  for (std::uint32_t i = 2; i < root_count && i < root.size() / 512; ++i) {
    if ((rd_u16(root.data() + i * 512) & 0x8000u) == 0) {
      slot = static_cast<int>(i);
      break;
    }
  }
  if (slot < 0) {
    slot = static_cast<int>(root_count);
    ++root_count;
    if (static_cast<std::size_t>(root_count) * 512 > root.size()) {
      const auto extra = dst.allocate_chain(1);
      dst.fat[root_chain.back()] = 0x80000000u | extra.front();
      root_chain.push_back(extra.front());
      root.resize(root.size() + dst.cluster_bytes(), 0);
    }
    wr_u32(root.data() + 4, root_count);
  }
  std::uint8_t* re = root.data() + static_cast<std::size_t>(slot) * 512;
  std::memcpy(re, src_dir_entry.data(), 512);
  wr_u16(re, static_cast<std::uint16_t>(rd_u16(re) | 0x8000u));
  wr_u32(re + 4, sub_entries);
  wr_u32(re + 16, new_sub_cluster);

  const std::size_t cb = dst.cluster_bytes();
  for (std::size_t idx = 0; idx < root_chain.size(); ++idx) {
    dst.write_cluster(dst.alloc_offset + root_chain[idx], root.data() + idx * cb);
  }
  dst.flush_fat();
  write_file_atomic(dest_card, dst.raw);
}

void assign_memory_card_slot(const fs::path& card_path, MemoryCardKind kind, int slot,
                             const MemoryCardDirectoryOptions& options) {
  if (slot < 0 || slot > 2) throw std::runtime_error("Choose Slot 1, Slot 2, or Not Assigned.");
  if (kind == MemoryCardKind::ps2) {
    const auto dirs = pcsx2_data_directories(options.pcsx2_executable);
    if (dirs.empty()) throw std::runtime_error("PCSX2 configuration directory was not found.");
    const fs::path ini = dirs.front() / "inis/PCSX2.ini";
    const auto current = read_ini_slots(ini, "MemoryCards",
                                        "Slot1_Enable", "Slot1_Filename", "Slot2_Enable", "Slot2_Filename");
    const std::string fname = utf8_path(card_path.filename());
    std::map<std::string, std::string> updates;
    if (slot == 1) {
      updates["Slot1_Enable"] = "true";
      updates["Slot1_Filename"] = fname;
      if (same_card_ref(card_path, current.slot2)) updates["Slot2_Enable"] = "false";
    } else if (slot == 2) {
      updates["Slot2_Enable"] = "true";
      updates["Slot2_Filename"] = fname;
      if (same_card_ref(card_path, current.slot1)) updates["Slot1_Enable"] = "false";
    } else {
      if (same_card_ref(card_path, current.slot1)) updates["Slot1_Enable"] = "false";
      if (same_card_ref(card_path, current.slot2)) updates["Slot2_Enable"] = "false";
    }
    if (!updates.empty()) update_ini_section_keys(ini, "MemoryCards", updates);
    return;
  }

  // PS1 -> DuckStation settings.ini
  const auto dirs = duckstation_data_directories(options.duckstation_executable);
  if (dirs.empty()) throw std::runtime_error("DuckStation configuration directory was not found.");
  const fs::path ini = dirs.front() / "settings.ini";
  const auto current = read_ini_slots(ini, "MemoryCards",
                                      "Card1Type", "Card1Path", "Card2Type", "Card2Path");
  const std::string fpath = utf8_path(card_path);
  std::map<std::string, std::string> updates;
  if (slot == 1) {
    updates["Card1Type"] = "Shared";
    updates["Card1Path"] = fpath;
    if (same_card_ref(card_path, current.slot2)) updates["Card2Type"] = "None";
  } else if (slot == 2) {
    updates["Card2Type"] = "Shared";
    updates["Card2Path"] = fpath;
    if (same_card_ref(card_path, current.slot1)) updates["Card1Type"] = "None";
  } else {
    if (same_card_ref(card_path, current.slot1)) updates["Card1Type"] = "None";
    if (same_card_ref(card_path, current.slot2)) updates["Card2Type"] = "None";
  }
  if (!updates.empty()) update_ini_section_keys(ini, "MemoryCards", updates);
}

} // namespace openxmb::desktop
