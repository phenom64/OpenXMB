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

#include "openxmb/xmb/ps2_logo_intro.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace openxmb::xmb {
namespace {

// PS2LOGO is linked at the EE's usual user base.
constexpr std::uint32_t kLoadAddress = 0x100000;
constexpr std::size_t kRecord = 48;   // {x0,y0,x1,y1,x2,y2, pad, type, pad[3]}

[[nodiscard]] std::uint32_t u32(std::span<const std::uint8_t> b, std::size_t o) noexcept {
  return static_cast<std::uint32_t>(b[o]) | (static_cast<std::uint32_t>(b[o + 1]) << 8) |
         (static_cast<std::uint32_t>(b[o + 2]) << 16) | (static_cast<std::uint32_t>(b[o + 3]) << 24);
}
[[nodiscard]] std::int32_t i32(std::span<const std::uint8_t> b, std::size_t o) noexcept {
  return static_cast<std::int32_t>(u32(b, o));
}
[[nodiscard]] float f32(std::span<const std::uint8_t> b, std::size_t o) noexcept {
  const std::uint32_t bits = u32(b, o);
  float value;
  std::memcpy(&value, &bits, sizeof value);
  return value;
}

[[nodiscard]] std::optional<std::size_t> to_offset(std::span<const std::uint8_t> b, std::uint32_t address) noexcept {
  if(address < kLoadAddress || address - kLoadAddress + kRecord > b.size()) return std::nullopt;
  return address - kLoadAddress;
}

// A subpath: a move record (type 0) then curve records (type 2), ended by
// any other type (3 closes it).
[[nodiscard]] std::optional<Ps2LogoPath> parse_path(std::span<const std::uint8_t> b, std::size_t off) {
  Ps2LogoPath path;
  for(std::size_t o = off; o + kRecord <= b.size() && path.size() < 512; o += kRecord) {
    const std::int32_t type = i32(b, o + 32);
    Ps2LogoSegment s;
    for(int k = 0; k < 3; ++k) s.p[k] = {f32(b, o + 8 * static_cast<std::size_t>(k)), f32(b, o + 8 * static_cast<std::size_t>(k) + 4)};
    for(const auto& p : s.p)
      if(!std::isfinite(p.x) || !std::isfinite(p.y) || std::abs(p.x) > 4096.0F || std::abs(p.y) > 4096.0F) return std::nullopt;
    if(type == 0 && path.empty()) {
      s.move = true;
      path.push_back(s);
    } else if(type == 2 && !path.empty()) {
      path.push_back(s);
    } else {
      break;
    }
  }
  if(path.size() < 2) return std::nullopt;
  return path;
}

[[nodiscard]] std::optional<Ps2LogoKeyframe> parse_keyframe(std::span<const std::uint8_t> b, int tick, std::uint32_t address,
                                                            std::uint32_t count) {
  const auto header = to_offset(b, address);
  if(!header || count == 0 || count > 64 || *header + 4 * count > b.size()) return std::nullopt;
  Ps2LogoKeyframe key{tick, {}};
  for(std::uint32_t i = 0; i < count; ++i) {
    const auto at = to_offset(b, u32(b, *header + 4 * i));
    if(!at) return std::nullopt;
    auto path = parse_path(b, *at);
    if(!path) return std::nullopt;
    key.paths.push_back(std::move(*path));
  }
  return key;
}

[[nodiscard]] bool same_shape(const Ps2LogoKeyframe& a, const Ps2LogoKeyframe& b) noexcept {
  if(a.paths.size() != b.paths.size()) return false;
  for(std::size_t i = 0; i < a.paths.size(); ++i)
    if(a.paths[i].size() != b.paths[i].size()) return false;
  return true;
}

struct Box { float l{1e9F}, r{-1e9F}, b{1e9F}, t{-1e9F}; };
[[nodiscard]] Box bounds(const Ps2LogoKeyframe& k) noexcept {
  Box box;
  for(const auto& path : k.paths)
    for(const auto& s : path)
      for(int i = 0; i < (s.move ? 1 : 3); ++i) {
        box.l = std::min(box.l, s.p[i].x); box.r = std::max(box.r, s.p[i].x);
        box.b = std::min(box.b, s.p[i].y); box.t = std::max(box.t, s.p[i].y);
      }
  return box;
}

// Keyframe interpolation. The outline group (two keys) eases out cubically,
// which is how the console's wordmark outline arrives nearly full size.
[[nodiscard]] std::vector<Ps2LogoPath> sample_group(const Ps2LogoGroup& g, double tick) {
  const auto& keys = g.keys;
  std::size_t i = 0;
  double u = 0.0;
  if(tick >= keys.back().tick) { i = keys.size() - 2; u = 1.0; }
  else if(tick > keys.front().tick) {
    while(i + 2 < keys.size() && keys[i + 1].tick <= tick) ++i;
    u = (tick - keys[i].tick) / std::max(1, keys[i + 1].tick - keys[i].tick);
  }
  if(g.outline) u = 1.0 - std::pow(1.0 - u, 3.0);
  const auto lerp = [u](float a, float b) { return static_cast<float>(static_cast<double>(a) + static_cast<double>(b - a) * u); };
  std::vector<Ps2LogoPath> out = keys[i].paths;
  for(std::size_t p = 0; p < out.size(); ++p)
    for(std::size_t s = 0; s < out[p].size(); ++s)
      for(int k = 0; k < 3; ++k) {
        out[p][s].p[k].x = lerp(keys[i].paths[p][s].p[k].x, keys[i + 1].paths[p][s].p[k].x);
        out[p][s].p[k].y = lerp(keys[i].paths[p][s].p[k].y, keys[i + 1].paths[p][s].p[k].y);
      }
  return out;
}

struct Mapping {
  float sx, sy, ox, oy;   // pixel = (x * sx + ox, y * sy + oy)
  [[nodiscard]] Ps2LogoPoint operator()(Ps2LogoPoint p) const noexcept { return {p.x * sx + ox, p.y * sy + oy}; }
};

[[nodiscard]] std::vector<Ps2LogoPoint> flatten(const Ps2LogoPath& path, const Mapping& m) {
  std::vector<Ps2LogoPoint> pts;
  Ps2LogoPoint cur = m(path.front().p[0]);
  pts.push_back(cur);
  for(std::size_t s = 1; s < path.size(); ++s) {
    const auto a = cur, b = m(path[s].p[0]), c = m(path[s].p[1]), d = m(path[s].p[2]);
    for(int k = 1; k <= 12; ++k) {
      const float t = static_cast<float>(k) / 12.0F, v = 1.0F - t;
      pts.push_back({v * v * v * a.x + 3 * v * v * t * b.x + 3 * v * t * t * c.x + t * t * t * d.x,
                     v * v * v * a.y + 3 * v * v * t * b.y + 3 * v * t * t * c.y + t * t * t * d.y});
    }
    cur = d;
  }
  return pts;
}

using Plane = std::vector<float>;

// Even-odd fill of every polygon together, 4x4 supersampled.
void fill_even_odd(Plane& dst, std::uint32_t w, std::uint32_t h, const std::vector<std::vector<Ps2LogoPoint>>& polys) {
  constexpr int kSS = 4;
  std::vector<float> xs;
  for(std::uint32_t y = 0; y < h; ++y) {
    for(int sy = 0; sy < kSS; ++sy) {
      const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5F) / kSS;
      xs.clear();
      for(const auto& poly : polys)
        for(std::size_t i = 0; i < poly.size(); ++i) {
          const auto& a = poly[i];
          const auto& b = poly[(i + 1) % poly.size()];
          if((a.y <= py) != (b.y <= py)) xs.push_back(a.x + (py - a.y) / (b.y - a.y) * (b.x - a.x));
        }
      std::sort(xs.begin(), xs.end());
      for(std::size_t i = 0; i + 1 < xs.size(); i += 2) {
        const float x0 = std::clamp(xs[i], 0.0F, static_cast<float>(w)), x1 = std::clamp(xs[i + 1], 0.0F, static_cast<float>(w));
        for(auto x = static_cast<std::uint32_t>(x0); x < w && static_cast<float>(x) < x1; ++x) {
          const float cover = std::min(x1, static_cast<float>(x + 1)) - std::max(x0, static_cast<float>(x));
          if(cover > 0.0F) dst[static_cast<std::size_t>(y) * w + x] += cover / kSS;
        }
      }
    }
  }
}

// Thin anti-aliased strokes: splats along each edge.
void stroke(Plane& dst, std::uint32_t w, std::uint32_t h, const std::vector<std::vector<Ps2LogoPoint>>& polys) {
  for(const auto& poly : polys)
    for(std::size_t i = 0; i < poly.size(); ++i) {
      const auto& a = poly[i];
      const auto& b = poly[(i + 1) % poly.size()];
      const float len = std::hypot(b.x - a.x, b.y - a.y);
      const int steps = std::max(1, static_cast<int>(len * 3.0F));
      for(int k = 0; k < steps; ++k) {
        const float t = static_cast<float>(k) / static_cast<float>(steps);
        const float x = a.x + (b.x - a.x) * t - 0.5F, y = a.y + (b.y - a.y) * t - 0.5F;
        const auto ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
        const float fx = x - static_cast<float>(ix), fy = y - static_cast<float>(iy);
        const float weight = 1.0F / 3.0F;
        for(int dy = 0; dy < 2; ++dy)
          for(int dx = 0; dx < 2; ++dx) {
            const int px = ix + dx, py = iy + dy;
            if(px < 0 || py < 0 || px >= static_cast<int>(w) || py >= static_cast<int>(h)) continue;
            dst[static_cast<std::size_t>(py) * w + static_cast<std::size_t>(px)] +=
                weight * (dx ? fx : 1.0F - fx) * (dy ? fy : 1.0F - fy);
          }
      }
    }
  for(auto& v : dst) v = std::min(v, 1.0F);
}

void blur(Plane& p, std::uint32_t w, std::uint32_t h, float sigma) {
  if(sigma <= 0.05F) return;
  const int r = std::max(1, static_cast<int>(std::ceil(sigma * 3.0F)));
  std::vector<float> k(static_cast<std::size_t>(2 * r + 1));
  float sum = 0.0F;
  for(int i = -r; i <= r; ++i) sum += k[static_cast<std::size_t>(i + r)] = std::exp(-0.5F * static_cast<float>(i * i) / (sigma * sigma));
  for(auto& v : k) v /= sum;
  Plane tmp(p.size());
  const auto W = static_cast<int>(w), H = static_cast<int>(h);
  for(int y = 0; y < H; ++y)
    for(int x = 0; x < W; ++x) {
      float acc = 0.0F;
      for(int i = -r; i <= r; ++i) {
        const int xx = x + i;
        if(xx >= 0 && xx < W) acc += p[static_cast<std::size_t>(y * W + xx)] * k[static_cast<std::size_t>(i + r)];
      }
      tmp[static_cast<std::size_t>(y * W + x)] = acc;
    }
  for(int y = 0; y < H; ++y)
    for(int x = 0; x < W; ++x) {
      float acc = 0.0F;
      for(int i = -r; i <= r; ++i) {
        const int yy = y + i;
        if(yy >= 0 && yy < H) acc += tmp[static_cast<std::size_t>(yy * W + x)] * k[static_cast<std::size_t>(i + r)];
      }
      p[static_cast<std::size_t>(y * W + x)] = acc;
    }
}

// Feedback step: content scaled by `zoom` about (cx, cy), moved by (dx, dy), faded.
void feedback(std::array<Plane, 3>& rgb, std::uint32_t w, std::uint32_t h, float cx, float cy, float zoom, float dx, float dy,
              float decay) {
  for(auto& plane : rgb) {
    Plane out(plane.size(), 0.0F);
    for(std::uint32_t y = 0; y < h; ++y)
      for(std::uint32_t x = 0; x < w; ++x) {
        const float sx = cx + (static_cast<float>(x) - dx - cx) / zoom, sy = cy + (static_cast<float>(y) - dy - cy) / zoom;
        const auto ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
        if(ix < 0 || iy < 0 || ix + 1 >= static_cast<int>(w) || iy + 1 >= static_cast<int>(h)) continue;
        const float fx = sx - static_cast<float>(ix), fy = sy - static_cast<float>(iy);
        const auto at = [&](int xx, int yy) { return plane[static_cast<std::size_t>(yy) * w + static_cast<std::size_t>(xx)]; };
        out[static_cast<std::size_t>(y) * w + x] =
            decay * ((at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) + (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy);
      }
    plane = std::move(out);
  }
}

} // namespace

std::optional<Ps2LogoVectors> parse_ps2_logo_vectors(std::span<const std::uint8_t> b) {
  // The table is a run of {tick, keyframe address, path count} triples: the
  // NTSC groups (each starting at tick 0), then the PAL ones.
  for(std::size_t start = 0; start + 12 * 8 <= b.size(); start += 4) {
    const auto valid = [&](std::size_t o) {
      const std::int32_t t = i32(b, o);
      const std::uint32_t a = u32(b, o + 4), n = u32(b, o + 8);
      return t >= 0 && t <= 240 && a >= kLoadAddress && a - kLoadAddress < b.size() && n >= 1 && n <= 64;
    };
    if(!valid(start) || i32(b, start) != 0) continue;
    std::vector<std::array<std::int64_t, 3>> run;
    for(std::size_t o = start; o + 12 <= b.size() && valid(o); o += 12) {
      const std::int32_t t = i32(b, o);
      if(!run.empty() && t != 0 && t <= run.back()[0]) break;
      run.push_back({t, u32(b, o + 4), u32(b, o + 8)});
    }
    if(run.size() < 8) continue;
    Ps2LogoVectors v;
    bool ok = true;
    for(std::size_t i = 0; i < run.size() && ok; ++i) {
      if(run[i][0] == 0) {
        if(v.groups.size() == 4) break;     // the PAL copy follows
        v.groups.emplace_back();
      }
      auto key = parse_keyframe(b, static_cast<int>(run[i][0]), static_cast<std::uint32_t>(run[i][1]), static_cast<std::uint32_t>(run[i][2]));
      if(!key || (!v.groups.back().keys.empty() && !same_shape(v.groups.back().keys.front(), *key))) ok = false;
      else v.groups.back().keys.push_back(std::move(*key));
    }
    if(!ok || v.groups.size() < 2) continue;
    if(std::any_of(v.groups.begin(), v.groups.end(), [](const auto& g) { return g.keys.size() < 2; })) continue;
    // The outline starts as a point and ends as the whole wordmark.
    Ps2LogoGroup* outline = nullptr;
    for(auto& g : v.groups) {
      const Box first = bounds(g.keys.front());
      if(first.r - first.l < 8.0F && first.t - first.b < 8.0F) outline = &g;
    }
    if(!outline) continue;
    outline->outline = true;
    const Box ink = bounds(outline->keys.back());
    if(ink.r - ink.l < 32.0F || ink.t - ink.b < 8.0F) continue;
    v.ink_left = ink.l; v.ink_right = ink.r; v.ink_bottom = ink.b; v.ink_top = ink.t;
    return v;
  }
  return std::nullopt;
}

Ps2LogoIntroFrames render_ps2_logo_intro(const Ps2LogoVectors& v, Ps2LogoScreenFit fit, std::uint32_t w, std::uint32_t h) {
  Ps2LogoIntroFrames out;
  if(v.groups.empty() || w < 16 || h < 16) return out;
  out.width = w;
  out.height = h;
  // Canvas = the 4:3 picture, centred on the finished ink box.
  const float ink_px_w = static_cast<float>(w) * fit.ink_width, ink_px_h = static_cast<float>(h) * fit.ink_height;
  const float cx = static_cast<float>(w) * 0.5F, cy = static_cast<float>(h) * 0.5F;
  Mapping m{};
  m.sx = ink_px_w / (v.ink_right - v.ink_left);
  m.sy = -ink_px_h / (v.ink_top - v.ink_bottom);
  m.ox = cx - (v.ink_left + v.ink_right) * 0.5F * m.sx;
  m.oy = cy - (v.ink_bottom + v.ink_top) * 0.5F * m.sy;
  // Feedback and softness, fitted to a capture of the BIOS (in units of the
  // ink box's on-screen width / 200 px, the fit's working scale).
  const float px = ink_px_w / 198.75F;
  constexpr float kZoom = 1.03F, kDecay = 0.5F, kSmoke = 0.18F, kOutline = 0.3F, kSolid = 0.7F;
  const float shift_x = -1.0F * px, shift_y = -2.0F * px;
  const std::array<float, 3> purple{0.46F, 0.40F, 0.95F}, pale{0.55F, 0.70F, 0.85F}, grey{0.75F, 0.75F, 0.82F};

  std::vector<Ps2LogoPath> wordmark;
  for(const auto& g : v.groups)
    if(g.outline) wordmark = g.keys.back().paths;

  std::array<Plane, 3> rgb;
  for(auto& p : rgb) p.assign(static_cast<std::size_t>(w) * h, 0.0F);
  out.first_tick = kPs2IntroFirstTick;
  for(int tick = 0; tick <= kPs2IntroLastTick; ++tick) {
    if(tick > 0) feedback(rgb, w, h, cx, cy, kZoom, shift_x, shift_y, kDecay);
    Plane fill(rgb[0].size(), 0.0F), line(rgb[0].size(), 0.0F);
    std::vector<std::vector<Ps2LogoPoint>> smoke_polys, outline_polys;
    for(const auto& g : v.groups)
      for(const auto& path : sample_group(g, tick)) (g.outline ? outline_polys : smoke_polys).push_back(flatten(path, m));
    fill_even_odd(fill, w, h, smoke_polys);
    stroke(line, w, h, outline_polys);
    // The finished wordmark, posed as it arrives.
    const Ps2WordmarkPose pose = ps2_wordmark_pose(tick);
    Plane solid(rgb[0].size(), 0.0F);
    if(pose.alpha > 0.0F) {
      std::vector<std::vector<Ps2LogoPoint>> word;
      for(const auto& path : wordmark) {
        auto poly = flatten(path, m);
        for(auto& p : poly)
          p = {cx + (p.x - cx) * pose.scale + pose.dx * ink_px_w, cy + (p.y - cy) * pose.scale + pose.dy * ink_px_w};
        word.push_back(std::move(poly));
      }
      fill_even_odd(solid, w, h, word);
      blur(solid, w, h, 0.5F * px);
    }
    Plane soft = fill, fine = fill, wide = fill;
    blur(soft, w, h, 2.4F * px);
    blur(fine, w, h, 0.7F * px);
    blur(wide, w, h, 2.0F * px);
    blur(line, w, h, 0.6F * px);
    const float fade = std::clamp(1.0F - (static_cast<float>(tick) - 16.0F) / 5.0F, 0.0F, 1.0F);
    for(std::size_t i = 0; i < rgb[0].size(); ++i) {
      const float s = soft[i], edge = std::abs(fine[i] - wide[i]);
      for(std::size_t c = 0; c < 3; ++c)
        rgb[c][i] += fade * (kSmoke * (s * purple[c] + 0.6F * s * s * pale[c] + 0.8F * edge * pale[c]) + kOutline * line[i] * grey[c]) +
                     fade * kSolid * pose.alpha * solid[i] * grey[c];
    }
    if(tick < out.first_tick) continue;
    // Straight alpha for a renderer that blends in linear light: the sRGB
    // colour is scaled to full strength and alpha is the linear-light
    // brightness, so the frame over black reproduces the buffer's sRGB values
    // (lin(v / peak) * lin(peak) == lin(v) for a power-law transfer).
    std::vector<std::uint8_t> frame(rgb[0].size() * 4);
    for(std::size_t i = 0; i < rgb[0].size(); ++i) {
      float peak = 0.0F;
      for(std::size_t c = 0; c < 3; ++c) peak = std::max(peak, std::clamp(rgb[c][i], 0.0F, 1.0F));
      for(std::size_t c = 0; c < 3; ++c)
        frame[i * 4 + c] = static_cast<std::uint8_t>(std::lround(peak > 0.0F ? std::clamp(rgb[c][i], 0.0F, 1.0F) / peak * 255.0F : 0.0F));
      frame[i * 4 + 3] = static_cast<std::uint8_t>(std::lround(std::pow(peak, 2.2F) * 255.0F));
    }
    out.frames.push_back(std::move(frame));
  }
  return out;
}

} // namespace openxmb::xmb
