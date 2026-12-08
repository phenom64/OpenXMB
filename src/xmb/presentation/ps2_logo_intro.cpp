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
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>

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

// Cubic segments are split finely enough that chords stay within about a
// third of a pixel of the curve at any output size.
[[nodiscard]] std::vector<Ps2LogoPoint> flatten(const Ps2LogoPath& path, const Mapping& m) {
  std::vector<Ps2LogoPoint> pts;
  Ps2LogoPoint cur = m(path.front().p[0]);
  pts.push_back(cur);
  const auto dist = [](Ps2LogoPoint a, Ps2LogoPoint b) { return std::hypot(b.x - a.x, b.y - a.y); };
  for(std::size_t s = 1; s < path.size(); ++s) {
    const auto a = cur, b = m(path[s].p[0]), c = m(path[s].p[1]), d = m(path[s].p[2]);
    const float hull = dist(a, b) + dist(b, c) + dist(c, d);
    const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(hull) * 1.5F)), 4, 128);
    for(int k = 1; k <= steps; ++k) {
      const float t = static_cast<float>(k) / static_cast<float>(steps), v = 1.0F - t;
      pts.push_back({v * v * v * a.x + 3 * v * v * t * b.x + 3 * v * t * t * c.x + t * t * t * d.x,
                     v * v * v * a.y + 3 * v * v * t * b.y + 3 * v * t * t * c.y + t * t * t * d.y});
    }
    cur = d;
  }
  return pts;
}

using Plane = std::vector<float>;

// A small fixed pool that splits a row range across the machine's cores for
// the duration of one render. Rendering runs off the UI thread, and the
// intro has to be ready within half a second of the launch.
class Rows {
public:
  Rows() {
    const unsigned n = std::clamp(std::thread::hardware_concurrency(), 1U, 32U);
    for(unsigned i = 1; i < n; ++i) workers_.emplace_back([this] { work(); });
  }
  ~Rows() {
    {
      std::lock_guard lock(mutex_);
      stop_ = true;
    }
    wake_.notify_all();
    for(auto& t : workers_) t.join();
  }
  Rows(const Rows&) = delete;
  Rows& operator=(const Rows&) = delete;

  // Calls fn(first, last) over [0, count) in chunks, on every core; returns
  // when all chunks are done.
  void run(std::size_t count, const std::function<void(std::size_t, std::size_t)>& fn) {
    if(count == 0) return;
    const std::size_t chunk = std::max<std::size_t>(1, count / ((workers_.size() + 1) * 4));
    {
      std::lock_guard lock(mutex_);
      job_ = &fn; count_ = count; chunk_ = chunk; next_ = 0; pending_ = (count + chunk - 1) / chunk;
      ++generation_;
    }
    wake_.notify_all();
    drain();
    std::unique_lock lock(mutex_);
    done_.wait(lock, [this] { return pending_ == 0; });
    job_ = nullptr;
  }

private:
  void drain() {
    for(;;) {
      std::size_t first = 0, last = 0;
      const std::function<void(std::size_t, std::size_t)>* job = nullptr;
      {
        std::lock_guard lock(mutex_);
        if(!job_ || next_ >= count_) return;
        first = next_; last = std::min(count_, next_ + chunk_); next_ = last; job = job_;
      }
      (*job)(first, last);
      std::lock_guard lock(mutex_);
      if(--pending_ == 0) done_.notify_all();
    }
  }
  void work() {
    std::uint64_t seen = 0;
    for(;;) {
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [&] { return stop_ || generation_ != seen; });
        if(stop_) return;
        seen = generation_;
      }
      drain();
    }
  }
  std::vector<std::thread> workers_;
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  const std::function<void(std::size_t, std::size_t)>* job_{};
  std::size_t count_{}, chunk_{}, next_{}, pending_{};
  std::uint64_t generation_{};
  bool stop_{};
};

struct Edge { float x0, y0, x1, y1; };

// Even-odd fill of every polygon together: exact horizontal coverage, 4
// sub-scanlines per row. Edges are bucketed by row so each row only visits
// the edges that cross it.
void fill_even_odd(Rows& rows, Plane& dst, std::uint32_t w, std::uint32_t h, const std::vector<std::vector<Ps2LogoPoint>>& polys,
                   float gain = 1.0F) {
  constexpr int kSS = 4;
  std::vector<Edge> edges;
  std::vector<std::vector<std::uint32_t>> bucket(h);
  for(const auto& poly : polys)
    for(std::size_t i = 0; i < poly.size(); ++i) {
      const auto& a = poly[i];
      const auto& b = poly[(i + 1) % poly.size()];
      if(a.y == b.y) continue;
      const float lo = std::min(a.y, b.y), hi = std::max(a.y, b.y);
      if(hi < 0.0F || lo >= static_cast<float>(h)) continue;
      const auto first = static_cast<std::uint32_t>(std::max(0.0F, std::floor(lo)));
      const auto last = static_cast<std::uint32_t>(std::min(static_cast<float>(h - 1), std::floor(hi)));
      const auto index = static_cast<std::uint32_t>(edges.size());
      edges.push_back({a.x, a.y, b.x, b.y});
      for(auto y = first; y <= last; ++y) bucket[y].push_back(index);
    }
  rows.run(h, [&](std::size_t y0, std::size_t y1) {
    std::vector<float> xs;
    for(std::size_t y = y0; y < y1; ++y) {
      if(bucket[y].empty()) continue;
      for(int sy = 0; sy < kSS; ++sy) {
        const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5F) / kSS;
        xs.clear();
        for(const auto i : bucket[y]) {
          const auto& e = edges[i];
          if((e.y0 <= py) != (e.y1 <= py)) xs.push_back(e.x0 + (py - e.y0) / (e.y1 - e.y0) * (e.x1 - e.x0));
        }
        std::sort(xs.begin(), xs.end());
        for(std::size_t i = 0; i + 1 < xs.size(); i += 2) {
          const float x0 = std::clamp(xs[i], 0.0F, static_cast<float>(w)), x1 = std::clamp(xs[i + 1], 0.0F, static_cast<float>(w));
          for(auto x = static_cast<std::uint32_t>(x0); x < w && static_cast<float>(x) < x1; ++x) {
            const float cover = std::min(x1, static_cast<float>(x + 1)) - std::max(x0, static_cast<float>(x));
            if(cover > 0.0F) dst[y * w + x] += gain * cover / kSS;
          }
        }
      }
    }
  });
}

// Anti-aliased strokes `width` pixels wide, by distance to each edge.
void stroke(Rows& rows, Plane& dst, std::uint32_t w, std::uint32_t h, const std::vector<std::vector<Ps2LogoPoint>>& polys, float width) {
  std::vector<Edge> edges;
  std::vector<std::vector<std::uint32_t>> bucket(h);
  const float reach = width * 0.5F + 1.0F;
  for(const auto& poly : polys)
    for(std::size_t i = 0; i < poly.size(); ++i) {
      const auto& a = poly[i];
      const auto& b = poly[(i + 1) % poly.size()];
      const float lo = std::min(a.y, b.y) - reach, hi = std::max(a.y, b.y) + reach;
      if(hi < 0.0F || lo >= static_cast<float>(h)) continue;
      const auto first = static_cast<std::uint32_t>(std::max(0.0F, std::floor(lo)));
      const auto last = static_cast<std::uint32_t>(std::min(static_cast<float>(h - 1), std::floor(hi)));
      const auto index = static_cast<std::uint32_t>(edges.size());
      edges.push_back({a.x, a.y, b.x, b.y});
      for(auto y = first; y <= last; ++y) bucket[y].push_back(index);
    }
  rows.run(h, [&](std::size_t y0, std::size_t y1) {
    for(std::size_t y = y0; y < y1; ++y) {
      const float py = static_cast<float>(y) + 0.5F;
      for(const auto i : bucket[y]) {
        const auto& e = edges[i];
        const float lo = std::max(0.0F, std::floor(std::min(e.x0, e.x1) - reach));
        const float hi = std::min(static_cast<float>(w - 1), std::ceil(std::max(e.x0, e.x1) + reach));
        const float dx = e.x1 - e.x0, dy = e.y1 - e.y0, len2 = dx * dx + dy * dy;
        for(auto x = static_cast<std::uint32_t>(lo); static_cast<float>(x) <= hi; ++x) {
          const float px = static_cast<float>(x) + 0.5F;
          const float t = len2 > 0.0F ? std::clamp(((px - e.x0) * dx + (py - e.y0) * dy) / len2, 0.0F, 1.0F) : 0.0F;
          const float d = std::hypot(px - (e.x0 + t * dx), py - (e.y0 + t * dy));
          const float cover = std::clamp(width * 0.5F + 0.5F - d, 0.0F, std::min(width, 1.0F));
          auto& v = dst[y * w + x];
          v = std::max(v, cover);
        }
      }
    }
  });
}

// Gaussian blur. Small radii run the exact kernel; larger ones three box
// passes, whose cost does not grow with the radius. Rows are filtered in
// place; columns are gathered 16 at a time so every pass reads memory in order.
void blur(Rows& rows, Plane& p, std::uint32_t w, std::uint32_t h, float sigma) {
  if(sigma <= 0.05F) return;
  const auto W = static_cast<std::size_t>(w), H = static_cast<std::size_t>(h);
  // filter(data, scratch, n) filters n values in place.
  std::function<void(float*, float*, std::size_t)> filter;
  std::vector<float> k;
  int r = 0;
  std::array<int, 3> radius{};
  if(sigma < 2.0F) {
    r = std::max(1, static_cast<int>(std::ceil(sigma * 3.0F)));
    k.resize(static_cast<std::size_t>(2 * r + 1));
    float sum = 0.0F;
    for(int i = -r; i <= r; ++i) sum += k[static_cast<std::size_t>(i + r)] = std::exp(-0.5F * static_cast<float>(i * i) / (sigma * sigma));
    for(auto& v : k) v /= sum;
    filter = [&](float* data, float* scratch, std::size_t n) {
      std::copy(data, data + n, scratch);
      const auto N = static_cast<int>(n);
      for(int x = 0; x < N; ++x) {
        float acc = 0.0F;
        for(int i = std::max(-r, -x); i <= std::min(r, N - 1 - x); ++i) acc += scratch[x + i] * k[static_cast<std::size_t>(i + r)];
        data[x] = acc;
      }
    };
  } else {
    // Box widths approximating the Gaussian (Kovesi): three passes per axis.
    const float ideal = std::sqrt(12.0F * sigma * sigma / 3.0F + 1.0F);
    int lower = static_cast<int>(std::floor(ideal));
    if(lower % 2 == 0) --lower;
    const int upper = lower + 2;
    const int m = static_cast<int>(std::lround((12.0F * sigma * sigma - 3.0F * static_cast<float>(lower * lower) - 12.0F * static_cast<float>(lower) - 9.0F) /
                                               (-4.0F * static_cast<float>(lower) - 4.0F)));
    for(int i = 0; i < 3; ++i) radius[static_cast<std::size_t>(i)] = ((i < m ? lower : upper) - 1) / 2;
    filter = [&](float* data, float* scratch, std::size_t n) {
      const auto N = static_cast<int>(n);
      float* src = data;
      float* dst = scratch;
      for(const int br : radius) {
        const float scale = 1.0F / static_cast<float>(2 * br + 1);
        float acc = 0.0F;
        for(int i = 0; i <= std::min(br, N - 1); ++i) acc += src[i];
        for(int x = 0; x < N; ++x) {
          dst[x] = acc * scale;
          if(x + br + 1 < N) acc += src[x + br + 1];
          if(x - br >= 0) acc -= src[x - br];
        }
        std::swap(src, dst);
      }
      if(src != data) std::copy(src, src + n, data);
    };
  }
  rows.run(H, [&](std::size_t a, std::size_t b) {
    std::vector<float> scratch(W);
    for(std::size_t y = a; y < b; ++y) filter(p.data() + y * W, scratch.data(), W);
  });
  constexpr std::size_t B = 16;
  rows.run((W + B - 1) / B, [&](std::size_t a, std::size_t b) {
    std::vector<float> block(B * H), scratch(H);
    for(std::size_t c = a; c < b; ++c) {
      const std::size_t x0 = c * B, n = std::min(B, W - x0);
      for(std::size_t y = 0; y < H; ++y)
        for(std::size_t i = 0; i < n; ++i) block[i * H + y] = p[y * W + x0 + i];
      for(std::size_t i = 0; i < n; ++i) filter(block.data() + i * H, scratch.data(), H);
      for(std::size_t y = 0; y < H; ++y)
        for(std::size_t i = 0; i < n; ++i) p[y * W + x0 + i] = block[i * H + y];
    }
  });
}

// Feedback step: content scaled by `zoom` about (cx, cy), moved by (dx, dy),
// faded. The source position of every pixel is the same each tick, so it is
// worked out once.
class Feedback {
public:
  Feedback(std::uint32_t w, std::uint32_t h, float cx, float cy, float zoom, float dx, float dy, float decay)
      : w_(w), decay_(decay), taps_(static_cast<std::size_t>(w) * h) {
    for(std::uint32_t y = 0; y < h; ++y)
      for(std::uint32_t x = 0; x < w; ++x) {
        const float sx = cx + (static_cast<float>(x) - dx - cx) / zoom, sy = cy + (static_cast<float>(y) - dy - cy) / zoom;
        const auto ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
        auto& tap = taps_[static_cast<std::size_t>(y) * w + x];
        if(ix < 0 || iy < 0 || ix + 1 >= static_cast<int>(w) || iy + 1 >= static_cast<int>(h)) continue;
        tap = {static_cast<std::int32_t>(static_cast<std::size_t>(iy) * w + static_cast<std::size_t>(ix)), sx - static_cast<float>(ix),
               sy - static_cast<float>(iy)};
      }
  }
  void apply(Rows& rows, std::array<Plane, 3>& rgb, std::array<Plane, 3>& spare) const {
    for(std::size_t c = 0; c < 3; ++c) {
      const Plane& src = rgb[c];
      Plane& dst = spare[c];
      dst.resize(src.size());
      rows.run(taps_.size() / w_, [&](std::size_t y0, std::size_t y1) {
        for(std::size_t i = y0 * w_; i < y1 * w_; ++i) {
          const Tap& t = taps_[i];
          if(t.at < 0) {
            dst[i] = 0.0F;
            continue;
          }
          const auto a = static_cast<std::size_t>(t.at);
          const float top = src[a] + (src[a + 1] - src[a]) * t.fx;
          const float bottom = src[a + w_] + (src[a + w_ + 1] - src[a + w_]) * t.fx;
          dst[i] = decay_ * (top + (bottom - top) * t.fy);
        }
      });
      std::swap(rgb[c], spare[c]);
    }
  }

private:
  struct Tap { std::int32_t at{-1}; float fx{}, fy{}; };
  std::size_t w_;
  float decay_;
  std::vector<Tap> taps_;
};

// The registered-trademark mark the disc logo images carry in the gap
// between "n" and "2"; the BIOS outline has none. Placed and sized from the
// disc logo (centre at 86.4% x 67.3% of the ink box, 21% of its height
// across), drawn as polygons in pixel space for the even-odd fill.
[[nodiscard]] std::vector<std::vector<Ps2LogoPoint>> registered_mark(float left, float top, float ink_w, float ink_h) {
  const float r = 0.105F * ink_h;
  const float cx = left + 0.864F * ink_w, cy = top + 0.673F * ink_h;
  const int segments = std::clamp(static_cast<int>(r * 2.0F), 16, 96);
  constexpr float kPi = 3.14159265F;
  const auto circle = [&](float radius) {
    std::vector<Ps2LogoPoint> c;
    for(int i = 0; i < segments; ++i) {
      const float a = 2.0F * kPi * static_cast<float>(i) / static_cast<float>(segments);
      c.push_back({cx + radius * std::cos(a), cy + radius * std::sin(a)});
    }
    return c;
  };
  // The R in a unit box (y down), as one outline plus its counter.
  const float bw = 0.84F * r, bh = 1.04F * r;
  const float bx = cx - bw * 0.46F, by = cy - bh * 0.5F;
  const auto at = [&](float u, float v) { return Ps2LogoPoint{bx + u * bw, by + v * bh}; };
  const auto arc = [&](std::vector<Ps2LogoPoint>& out, float u, float v, float radius, bool clockwise) {
    for(int i = 0; i <= 8; ++i) {
      const float a = kPi * (static_cast<float>(clockwise ? i : 8 - i) / 8.0F - 0.5F);
      out.push_back(at(u + radius * std::cos(a) * (bh / bw), v + radius * std::sin(a)));
    }
  };
  std::vector<Ps2LogoPoint> letter{at(0.0F, 0.0F)};
  arc(letter, 0.52F, 0.28F, 0.28F, true);
  for(const auto& q : {at(1.0F, 1.0F), at(0.70F, 1.0F), at(0.33F, 0.60F), at(0.24F, 0.60F), at(0.24F, 1.0F), at(0.0F, 1.0F)}) letter.push_back(q);
  std::vector<Ps2LogoPoint> counter{at(0.24F, 0.18F)};
  arc(counter, 0.52F, 0.29F, 0.11F, true);
  counter.push_back(at(0.24F, 0.40F));
  return {circle(r), circle(0.86F * r), std::move(letter), std::move(counter)};
}

// The finished wordmark: the outline group's last keyframe.
[[nodiscard]] const std::vector<Ps2LogoPath>* final_wordmark(const Ps2LogoVectors& v) {
  for(const auto& g : v.groups)
    if(g.outline) return &g.keys.back().paths;
  return nullptr;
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
  Rows rows;
  // Canvas = the 4:3 picture, centred on the finished ink box.
  const float ink_px_w = static_cast<float>(w) * fit.ink_width, ink_px_h = static_cast<float>(h) * fit.ink_height;
  const float cx = static_cast<float>(w) * 0.5F, cy = static_cast<float>(h) * 0.5F;
  Mapping m{};
  m.sx = ink_px_w / (v.ink_right - v.ink_left);
  m.sy = -ink_px_h / (v.ink_top - v.ink_bottom);
  m.ox = cx - (v.ink_left + v.ink_right) * 0.5F * m.sx;
  m.oy = cy - (v.ink_bottom + v.ink_top) * 0.5F * m.sy;
  // Feedback and softness, fitted to a capture of the BIOS (in units of the
  // ink box's on-screen width / 200 px, the fit's working scale). Every size
  // below scales with it, so the picture is the same at any resolution.
  const float px = ink_px_w / 198.75F;
  constexpr float kZoom = 1.03F, kDecay = 0.5F, kSmoke = 0.18F, kOutline = 0.3F, kSolid = 0.7F;
  // The outline was fitted as a one-pixel line in a 512-wide picture.
  const float line_width = px * (198.75F / (512.0F * 0.6135F));
  const float shift_x = -1.0F * px, shift_y = -2.0F * px;
  const std::array<float, 3> purple{0.46F, 0.40F, 0.95F}, pale{0.55F, 0.70F, 0.85F}, grey{0.75F, 0.75F, 0.82F};

  const auto* wordmark = final_wordmark(v);
  const std::size_t n = static_cast<std::size_t>(w) * h;
  std::array<Plane, 3> rgb, spare;
  for(auto& p : rgb) p.assign(n, 0.0F);
  const Feedback feedback(w, h, cx, cy, kZoom, shift_x, shift_y, kDecay);
  // Linear-light alpha: lin(v) for v in [0, 1].
  std::array<std::uint8_t, 4096> to_alpha{};
  for(std::size_t i = 0; i < to_alpha.size(); ++i)
    to_alpha[i] = static_cast<std::uint8_t>(std::lround(std::pow(static_cast<float>(i) / 4095.0F, 2.2F) * 255.0F));
  out.first_tick = kPs2IntroFirstTick;
  for(int tick = 0; tick <= kPs2IntroLastTick; ++tick) {
    if(tick > 0) feedback.apply(rows, rgb, spare);
    Plane fill(n, 0.0F), line(n, 0.0F);
    std::vector<std::vector<Ps2LogoPoint>> smoke_polys, outline_polys;
    for(const auto& g : v.groups)
      for(const auto& path : sample_group(g, tick)) (g.outline ? outline_polys : smoke_polys).push_back(flatten(path, m));
    fill_even_odd(rows, fill, w, h, smoke_polys);
    stroke(rows, line, w, h, outline_polys, line_width);
    // The finished wordmark, posed as it arrives.
    const Ps2WordmarkPose pose = ps2_wordmark_pose(tick);
    Plane solid;
    if(pose.alpha > 0.0F && wordmark) {
      solid.assign(n, 0.0F);
      std::vector<std::vector<Ps2LogoPoint>> word;
      for(const auto& path : *wordmark) {
        auto poly = flatten(path, m);
        for(auto& p : poly)
          p = {cx + (p.x - cx) * pose.scale + pose.dx * ink_px_w, cy + (p.y - cy) * pose.scale + pose.dy * ink_px_w};
        word.push_back(std::move(poly));
      }
      for(auto poly : registered_mark(cx - ink_px_w * 0.5F, cy - ink_px_h * 0.5F, ink_px_w, ink_px_h)) {
        for(auto& p : poly)
          p = {cx + (p.x - cx) * pose.scale + pose.dx * ink_px_w, cy + (p.y - cy) * pose.scale + pose.dy * ink_px_w};
        word.push_back(std::move(poly));
      }
      fill_even_odd(rows, solid, w, h, word);
      blur(rows, solid, w, h, 0.5F * px);
    }
    Plane soft = fill, fine = fill, wide = std::move(fill);
    blur(rows, soft, w, h, 2.4F * px);
    blur(rows, fine, w, h, 0.7F * px);
    blur(rows, wide, w, h, 2.0F * px);
    blur(rows, line, w, h, 0.6F * px);
    const float fade = std::clamp(1.0F - (static_cast<float>(tick) - 16.0F) / 5.0F, 0.0F, 1.0F);
    const float solid_gain = fade * kSolid * pose.alpha;
    rows.run(h, [&](std::size_t y0, std::size_t y1) {
      for(std::size_t i = y0 * w; i < y1 * w; ++i) {
        const float s = soft[i], edge = std::abs(fine[i] - wide[i]), word = solid.empty() ? 0.0F : solid[i];
        for(std::size_t c = 0; c < 3; ++c)
          rgb[c][i] += fade * (kSmoke * (s * purple[c] + 0.6F * s * s * pale[c] + 0.8F * edge * pale[c]) + kOutline * std::min(line[i], 1.0F) * grey[c]) +
                       solid_gain * word * grey[c];
      }
    });
    if(tick < out.first_tick) continue;
    // Straight alpha for a renderer that blends in linear light: the sRGB
    // colour is scaled to full strength and alpha is the linear-light
    // brightness, so the frame over black reproduces the buffer's sRGB values
    // (lin(v / peak) * lin(peak) == lin(v) for a power-law transfer).
    std::vector<std::uint8_t> frame(n * 4);
    rows.run(h, [&](std::size_t y0, std::size_t y1) {
      for(std::size_t i = y0 * w; i < y1 * w; ++i) {
        float peak = 0.0F;
        for(std::size_t c = 0; c < 3; ++c) peak = std::max(peak, std::clamp(rgb[c][i], 0.0F, 1.0F));
        for(std::size_t c = 0; c < 3; ++c)
          frame[i * 4 + c] = static_cast<std::uint8_t>(std::lround(peak > 0.0F ? std::clamp(rgb[c][i], 0.0F, 1.0F) / peak * 255.0F : 0.0F));
        frame[i * 4 + 3] = to_alpha[static_cast<std::size_t>(std::lround(peak * 4095.0F))];
      }
    });
    out.frames.push_back(std::move(frame));
  }
  return out;
}

Ps2WordmarkImage render_ps2_wordmark(const Ps2LogoVectors& v, float ink_width, float ink_height) {
  Ps2WordmarkImage out;
  const auto* wordmark = final_wordmark(v);
  if(!wordmark || ink_width < 8.0F || ink_height < 2.0F || ink_width > 8192.0F || ink_height > 4096.0F) return out;
  out.pad = kPs2WordmarkPad;
  out.width = static_cast<std::uint32_t>(std::ceil(ink_width)) + 2 * out.pad;
  out.height = static_cast<std::uint32_t>(std::ceil(ink_height)) + 2 * out.pad;
  out.ink_width = ink_width;
  out.ink_height = ink_height;
  Mapping m{};
  m.sx = ink_width / (v.ink_right - v.ink_left);
  m.sy = -ink_height / (v.ink_top - v.ink_bottom);
  m.ox = static_cast<float>(out.pad) - v.ink_left * m.sx;
  m.oy = static_cast<float>(out.pad) - v.ink_top * m.sy;
  std::vector<std::vector<Ps2LogoPoint>> polys;
  for(const auto& path : *wordmark) polys.push_back(flatten(path, m));
  for(auto& poly : registered_mark(static_cast<float>(out.pad), static_cast<float>(out.pad), ink_width, ink_height)) polys.push_back(std::move(poly));
  Rows rows;
  Plane cover(static_cast<std::size_t>(out.width) * out.height, 0.0F);
  fill_even_odd(rows, cover, out.width, out.height, polys);
  out.rgba.assign(cover.size() * 4, 255);
  for(std::size_t i = 0; i < cover.size(); ++i) out.rgba[i * 4 + 3] = static_cast<std::uint8_t>(std::lround(std::clamp(cover[i], 0.0F, 1.0F) * 255.0F));
  return out;
}

} // namespace openxmb::xmb
