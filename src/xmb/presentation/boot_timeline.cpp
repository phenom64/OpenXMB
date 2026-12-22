#include "openxmb/xmb/boot_timeline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace openxmb::xmb {
namespace {
// Smooth, clearly visible left-to-right reveal and left-to-right dissolve
// matching Sony's coldboot.raf identity sweep (AF5V8y78yGk / nx2mSJm-ZOs).
// Left starts at 1.25s, middle at 1.62s (+370ms), right at 1.98s (+730ms);
// exit starts left at 4.05s, middle at 4.38s (+330ms), right at 4.70s (+650ms).
[[nodiscard]] double identity_sweep_curve(double time, double in_start, double in_end,
                                          double out_start, double out_end) noexcept {
  auto smoothstep = [](double u) noexcept {
    const double c = std::clamp(u, 0.0, 1.0);
    return c * c * (3.0 - 2.0 * c);
  };
  if (time <= in_start || time >= out_end) return 0.0;
  if (time < in_end) return smoothstep((time - in_start) / (in_end - in_start));
  if (time <= out_start) return 1.0;
  return 1.0 - smoothstep((time - out_start) / (out_end - out_start));
}

[[nodiscard]] constexpr double saturate(double value) noexcept {
  return std::clamp(value, 0.0, 1.0);
}

[[nodiscard]] constexpr double ramp(double time, double start,
                                    double end) noexcept {
  return end <= start ? (time >= end ? 1.0 : 0.0)
                      : saturate((time - start) / (end - start));
}

[[nodiscard]] constexpr double smooth(double value) noexcept {
  const auto t = saturate(value);
  return t * t * (3.0 - 2.0 * t);
}

// Integrate the velocity envelope, rather than multiplying time by a changing
// speed: that would jump the ribbon's phase when the intro settles.
// Measured on the firmware's boot (RPCS3): the wave already flows about twice
// as fast as normal when it emerges, peaks as the identity arrives, and is
// back to the regular speed by the warning.
[[nodiscard]] double startup_wave_time(double elapsed) noexcept {
  const double time = std::max(0.0, elapsed - BootMilestones::wave_emerge_seconds);
  constexpr double peak = 1.9, easing = 4.0;
  constexpr double settled = BootMilestones::warning_in_seconds -
                             BootMilestones::wave_emerge_seconds;
  // Distance covered while easing between two speeds over `length` seconds.
  const auto segment = [](double duration, double length, double from, double to) {
    const double t = std::clamp(duration / length, 0.0, 1.0);
    return length * (from * t + (to - from) * (t * t * t - 0.5 * t * t * t * t));
  };
  return segment(time, peak, 2.0, 3.2) +
         segment(time - peak, easing - peak, 3.2, 1.8) +
         segment(time - easing, settled - easing, 1.8, 1.0) +
         std::max(0.0, time - settled);
}

[[nodiscard]] double gradient_reveal(double milliseconds,
                                     std::size_t column) noexcept {
  // Display-space exposure measured on the firmware's boot (RPCS3), timed
  // to the identity: black until it arrives, then the top leads, overshoots
  // slightly and settles; the bottom follows.
  constexpr std::array table{
      std::array{2200.0, 0.00, 0.00}, std::array{2400.0, 0.04, 0.00},
      std::array{2800.0, 0.17, 0.10}, std::array{3200.0, 0.30, 0.21},
      std::array{3600.0, 0.44, 0.32}, std::array{4000.0, 0.58, 0.43},
      std::array{4400.0, 0.70, 0.52}, std::array{4800.0, 0.83, 0.62},
      std::array{5200.0, 0.94, 0.72}, std::array{5600.0, 1.02, 0.78},
      std::array{6000.0, 1.10, 0.86}, std::array{6400.0, 1.06, 0.91},
      std::array{6800.0, 1.00, 0.98}, std::array{7200.0, 1.00, 1.00},
  };
  if (milliseconds <= table.front()[0]) {
    return 0.0;
  }
  if (milliseconds >= table.back()[0]) {
    return 1.0;
  }
  for (std::size_t index = 0; index + 1 < table.size(); ++index) {
    const auto &from = table[index];
    const auto &to = table[index + 1];
    if (milliseconds >= from[0] && milliseconds <= to[0]) {
      const auto local = (milliseconds - from[0]) / (to[0] - from[0]);
      return from[column] + (to[column] - from[column]) * local;
    }
  }
  return 1.0;
}

} // namespace

BootSample sample_boot_timeline(double elapsed_seconds, bool prototype_090) noexcept {
  using M = BootMilestones;
  const auto time =
      std::isfinite(elapsed_seconds) ? std::max(0.0, elapsed_seconds) : 0.0;

  BootSample sample{};
  sample.elapsed_seconds = time;
  sample.wave_boot_time_seconds = startup_wave_time(time);
  sample.shape_seconds = time;
  sample.wave_gain = smooth(ramp(time, M::wave_emerge_seconds, 2.6));
  sample.wave_geometry_progress = ramp(time, 1.3, 4.2);
  sample.background_active = time < M::complete_seconds;
  const auto milliseconds = time * 1000.0;
  sample.background_exposure_top = gradient_reveal(milliseconds, 1);
  sample.background_exposure_bottom = gradient_reveal(milliseconds, 2);
  sample.customise =
      smooth(ramp(time, M::ui_in_seconds, M::customised_seconds));

  sample.identity_gradient = {
      identity_sweep_curve(time, 1.25, 2.25, 4.05, 4.85),
      identity_sweep_curve(time, 1.62, 2.62, 4.38, 5.15),
      identity_sweep_curve(time, 1.98, 2.98, 4.70, 5.45),
  };
  if (prototype_090) {
    // Read off the 0.90 coldboot frame by frame.
    sample.identity_gradient = {
        identity_sweep_curve(time, 0.95, 1.50, 3.25, 3.65),
        identity_sweep_curve(time, 1.20, 1.70, 3.40, 3.80),
        identity_sweep_curve(time, 1.40, 1.90, 3.50, 3.95),
    };
  }
  sample.identity_opacity=*std::max_element(sample.identity_gradient.begin(),sample.identity_gradient.end());
  // Fully written at 2.98 s (the last sweep's peak); the glow is gone by
  // 3.9 s, ahead of the fade-out that starts at 4.05 s.
  sample.identity_glow = sample.identity_opacity > 0.0 ? 1.0 - smooth(prototype_090 ? ramp(time, 1.9, 3.1) : ramp(time, 2.98, 3.9)) : 0.0;
  sample.identity_scale=1.0;
  sample.identity_blur_px=0.0;

  sample.warning_opacity =
      time >= M::warning_in_seconds && time < M::warning_out_seconds ? 1.0
                                                                     : 0.0;

  // Match xmb-web's audited warning-background blur bracket: finish the
  // 300 ms ramp 250 ms before the hard cut, hold 120 ms after dismissal,
  // then release over 220 ms.
  const auto blur_in = smooth(
      ramp(time, M::warning_in_seconds - 0.55, M::warning_in_seconds - 0.25));
  const auto blur_out = 1.0 - smooth(ramp(time, M::warning_out_seconds + 0.12,
                                          M::warning_out_seconds + 0.34));
  sample.warning_backdrop_blur_px = 6.5 * blur_in * blur_out;

  sample.ui_reveal = ramp(time, M::ui_in_seconds, M::complete_seconds);
  sample.label_reveal = smooth(
      ramp(time, M::ui_in_seconds,
           M::ui_in_seconds + 0.45 * (M::complete_seconds - M::ui_in_seconds)));
  sample.icon_reveal = smooth(ramp(
      time, M::ui_in_seconds + 0.10 * (M::complete_seconds - M::ui_in_seconds),
      M::complete_seconds));
  sample.complete = time >= M::complete_seconds;
  return sample;
}

BootSample BootTimeline::sample(double elapsed_seconds) noexcept {
  if (skipped_) {
    auto result = sample_boot_timeline(BootMilestones::customised_seconds, prototype_090_);
    result.elapsed_seconds = std::max(0.0, elapsed_seconds);
    result.skipped = true;
    return result;
  }

  auto result = sample_boot_timeline(elapsed_seconds + warning_skip_seconds_, prototype_090_);
  result.wave_boot_time_seconds = startup_wave_time(elapsed_seconds);
  result.shape_seconds = elapsed_seconds;
  if (dismissed_at_ >= 0.0) {
    const double since = elapsed_seconds - dismissed_at_;
    result.warning_opacity = 1.0 - smooth(ramp(since, 0.0, BootMilestones::warning_dismiss_fade));
    result.warning_backdrop_blur_px = dismissed_blur_px_ * (1.0 - smooth(ramp(since, 0.0, 0.5)));
  }
  if (!startup_cue_emitted_ && !result.complete) {
    result.effect = BootEffect::play_startup_cue;
    startup_cue_emitted_ = true;
  }
  return result;
}

bool BootTimeline::dismiss_warning(double elapsed_seconds) noexcept {
  const auto current = sample_boot_timeline(elapsed_seconds + warning_skip_seconds_, prototype_090_);
  if (skipped_ || current.warning_opacity <= 0.0) {
    return false;
  }
  dismissed_at_ = elapsed_seconds;
  dismissed_blur_px_ = current.warning_backdrop_blur_px;
  warning_skip_seconds_ += BootMilestones::ui_in_seconds - BootMilestones::warning_dismiss_fade - current.elapsed_seconds;
  return true;
}

BootSample BootTimeline::skip(double elapsed_seconds) noexcept {
  skipped_ = true;
  auto result = sample_boot_timeline(BootMilestones::customised_seconds, prototype_090_);
  result.elapsed_seconds = std::max(0.0, elapsed_seconds);
  result.skipped = true;
  return result;
}

void BootTimeline::reset() noexcept {
  warning_skip_seconds_ = 0.0;
  dismissed_at_ = -1.0;
  skipped_ = false;
  startup_cue_emitted_ = false;
}

} // namespace openxmb::xmb
