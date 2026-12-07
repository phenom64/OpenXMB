#pragma once
#include <chrono>
#include <cstdint>

namespace openxmb::integrations {
// The embedded browser is a native child surface that always paints above the
// Vulkan frame, so a shell overlay (the on-screen keyboard, the side menu) can
// only appear over the page if the surface is hidden and replaced by a still
// image of the page that the shell draws itself. This tracks that hand-over:
//   begin()   the shell asks the helper for a snapshot (surface stays visible)
//   poll()    the shell has the new snapshot on screen (or gave up waiting), so
//             the surface may be hidden without the page ever disappearing
//   release() the surface is shown again; the still image is kept for a short
//             moment so there is no empty frame while the surface reappears
class BrowserFreeze {
public:
  using Clock = std::chrono::steady_clock;
  enum class Step { idle, wait, proceed };
  static constexpr std::chrono::milliseconds capture_timeout{1500};
  static constexpr std::chrono::milliseconds reveal_delay{150};

  // proceed when the page is already frozen (nothing further to capture).
  [[nodiscard]] Step begin(std::uint64_t published_token, Clock::time_point now) {
    if (phase_ == Phase::frozen || (phase_ == Phase::revealing && now < reveal_until_)) {
      phase_ = Phase::frozen;
      return Step::proceed;
    }
    phase_ = Phase::capturing;
    token_ = published_token;
    deadline_ = now + capture_timeout;
    return Step::wait;
  }
  // `capture_done` is true once a snapshot newer than begin()'s token has been
  // decoded and uploaded (or the helper reported that the capture failed).
  [[nodiscard]] Step poll(std::uint64_t published_token, bool capture_done, Clock::time_point now) {
    if (phase_ != Phase::capturing) return Step::idle;
    if ((published_token != token_ && capture_done) || now >= deadline_) {
      phase_ = Phase::frozen;
      return Step::proceed;
    }
    return Step::wait;
  }
  void release(Clock::time_point now) {
    if (phase_ == Phase::frozen) {
      phase_ = Phase::revealing;
      reveal_until_ = now + reveal_delay;
    } else if (phase_ == Phase::capturing) {
      phase_ = Phase::idle;
    }
  }
  // True while the shell must keep drawing the still image of the page.
  [[nodiscard]] bool showing(Clock::time_point now) const {
    return phase_ == Phase::frozen || (phase_ == Phase::revealing && now < reveal_until_);
  }
  [[nodiscard]] bool capturing() const { return phase_ == Phase::capturing; }
  // The native surface is hidden (or about to be): frozen and not yet released.
  [[nodiscard]] bool frozen() const { return phase_ == Phase::frozen; }
  [[nodiscard]] std::uint64_t token() const { return token_; }

private:
  enum class Phase { idle, capturing, frozen, revealing };
  Phase phase_{Phase::idle};
  std::uint64_t token_{};
  Clock::time_point deadline_{}, reveal_until_{};
};
}
