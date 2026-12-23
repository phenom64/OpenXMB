#pragma once

#include <cstdint>
#include <array>

namespace openxmb::xmb {

struct BootMilestones {
  static constexpr double wave_emerge_seconds = 0.30;
  static constexpr double identity_in_seconds = 1.25;
  static constexpr double identity_full_seconds = 2.98;
  static constexpr double identity_fade_seconds = 4.05;
  static constexpr double identity_out_seconds = 5.45;
  static constexpr double warning_in_seconds = 7.665;
  static constexpr double warning_out_seconds = 12.53;
  static constexpr double warning_dismiss_fade = 0.25;
  static constexpr double ui_in_seconds = 15.9;
  static constexpr double complete_seconds = 16.9;
  // The background and wave hand over from the month's standard look to the
  // user's colour and time-of-day settings while the menu reveals.
  static constexpr double customised_seconds = 18.5;
};

enum class BootEffect : std::uint8_t {
  none,
  play_startup_cue,
};

struct BootSample {
  double elapsed_seconds{};

  // Renderer-facing background/wave tracks.
  // Continuous motion phase, independent of warning dismissal/visual seeking.
  double wave_boot_time_seconds{};
  double shape_seconds{}; // drives the wave's shape; dismissing the warning never moves it
  double wave_gain{};
  double wave_geometry_progress{};
  double background_exposure_top{1.0};
  double background_exposure_bottom{1.0};
  bool background_active{};
  // 0 shows the month's standard colour at full daylight, 1 the user's
  // colour and time-of-day brightness.
  double customise{1.0};

  // Identity layer. The host draws kStartupIdentity using these values.
  double identity_opacity{};
  std::array<double,3> identity_gradient{};
  // Strength of the identity's glow: full while the line writes on, then
  // easing away once it is fully written, before the line itself fades.
  double identity_glow{};
  double identity_blur_px{};
  double identity_scale{1.0};

  // Warning text stays sharp; this blur value belongs to its backdrop.
  double warning_opacity{};
  double warning_backdrop_blur_px{};

  // Staged root-scene reveal.
  double ui_reveal{};
  double label_reveal{};
  double icon_reveal{};

  bool complete{};
  bool skipped{};
  BootEffect effect{BootEffect::none};
};

// Stateless and deterministic: useful for rendering, seekable captures, and
// milestone tests. `elapsed_seconds` is clamped to zero.
// The Prototype 0.90 coldboot writes its identity on and off sooner.
[[nodiscard]] BootSample sample_boot_timeline(double elapsed_seconds, bool prototype_090 = false) noexcept;

// Stateful edge detector around the pure timeline. It emits the semantic NSE
// startup request exactly once and owns no audio backend.
class BootTimeline {
public:
  [[nodiscard]] BootSample sample(double elapsed_seconds) noexcept;
  [[nodiscard]] BootSample skip(double elapsed_seconds = 0.0) noexcept;
  // Dismiss only a visible warning: it fades out, then the normal one-second
  // UI reveal runs.
  [[nodiscard]] bool dismiss_warning(double elapsed_seconds) noexcept;
  void reset() noexcept;
  void set_prototype_090(bool prototype) noexcept { prototype_090_ = prototype; }

  [[nodiscard]] bool skipped() const noexcept { return skipped_; }
  [[nodiscard]] bool startup_cue_emitted() const noexcept {
    return startup_cue_emitted_;
  }

private:
  double warning_skip_seconds_{};
  double dismissed_at_{-1.0};
  double dismissed_blur_px_{};
  bool prototype_090_{};
  bool skipped_{};
  bool startup_cue_emitted_{};
};

} // namespace openxmb::xmb
