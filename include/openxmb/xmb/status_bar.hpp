#pragma once

#include <chrono>
#include <cstddef>
#include <ctime>
#include <optional>
#include <span>
#include <string_view>

namespace openxmb::xmb {

// Measurements use the same 1920x1080 logical canvas as the root XMB scene.
// The frame deliberately extends beyond the logical right edge: the original
// UI draws an open-right U rather than a closed rounded rectangle.
struct StatusBarMetrics {
  static constexpr float logical_width = 1920.0F;
  static constexpr float logical_height = 1080.0F;

  static constexpr float frame_x = 1329.0F;
  static constexpr float frame_y = 75.0F;
  static constexpr float frame_width = 590.0F;
  static constexpr float frame_height = 57.0F;
  static constexpr float frame_corner_radius = 4.0F;
  static constexpr float companion_gap = 10.0F;

  static constexpr float icon_center_x = 1789.5F;
  static constexpr float icon_center_y = 103.5F;
  static constexpr float icon_radius = 16.0F;
  static constexpr float text_right_x = 1755.5F;
  // Play's visible cap height is slightly smaller than Rodin's at the same
  // nominal size, so the preserved identity font needs this measured native
  // fit to land on the reference glyph bounds.
  static constexpr float text_top_y = 85.0F;
  static constexpr float text_size = 29.0F;
};

struct StatusBarTime {
  int day{};
  int month{};
  int hour{};
  int minute{};
  int second{};

  friend constexpr bool operator==(const StatusBarTime &,
                                   const StatusBarTime &) noexcept = default;
};

struct StatusBarCompanion {
  bool show_controller{};
  float controller_opacity{1.0F};
  int controller_port{1};     // 1..4
  int controller_bars{-1};    // 0..3, or -1 if unknown/wired ("-")
  bool controller_charging{};

  bool show_battery{};
  int battery_percent{-1};    // 0..100
  bool battery_charging{};
};

struct ClockHandAngles {
  float hour_radians{};
  float minute_radians{};
};

[[nodiscard]] constexpr bool
valid_status_bar_time(const StatusBarTime &time) noexcept {
  return time.day >= 1 && time.day <= 31 && time.month >= 1 &&
         time.month <= 12 && time.hour >= 0 && time.hour <= 23 &&
         time.minute >= 0 && time.minute <= 59 && time.second >= 0 &&
         time.second <= 60;
}

// The PS3 status-bar clock never shows the year and never zero-pads the
// day, month or hour. Date and Time Settings > Date Format only chooses the
// day/month order (D/M/Y shows "15/6"; M/D/Y and Y/M/D show "6/15"), and
// Time Format chooses "13:00" or "1:00 PM".
enum class StatusBarDateOrder : unsigned char { day_month, month_day };

struct StatusBarFormat {
  StatusBarDateOrder order{StatusBarDateOrder::day_month};
  bool twelve_hour{};
  // OpenXMB's Show Seconds extension appends ":SS" to the minutes.
  bool seconds{};
  // Day-period suffixes of the 12-hour clock; the renderer passes the
  // localised pair, the defaults are the English source strings.
  std::string_view am{"AM"};
  std::string_view pm{"PM"};
};

// Maps the persisted Date Format preference ("DD/MM/YYYY", "MM/DD/YYYY" or
// "YYYY-MM-DD") to the clock's day/month order. Unknown values keep the
// day-first default.
[[nodiscard]] constexpr StatusBarDateOrder
status_bar_date_order(std::string_view date_format) noexcept {
  return date_format == "MM/DD/YYYY" || date_format == "YYYY-MM-DD"
             ? StatusBarDateOrder::month_day
             : StatusBarDateOrder::day_month;
}

// Writes the compact firmware-style form (for example "15/6 13:00" or
// "6/15 1:00 PM") and a trailing NUL. Returns the character count excluding
// the NUL, or zero when either the value or destination is invalid. The
// function performs no heap allocation and never depends on the process
// locale.
[[nodiscard]] std::size_t
format_status_bar_time(const StatusBarTime &time, std::span<char> destination,
                       const StatusBarFormat &format = {}) noexcept;

[[nodiscard]] StatusBarTime status_bar_time_from_tm(const std::tm &time) noexcept;

// Uses only the standard C++ local-time facility and copies its shared result
// while holding an internal lock. Callers can bypass the ambient timezone by
// passing StatusBarTime directly, which is the deterministic visual-test path.
[[nodiscard]] std::optional<StatusBarTime>
resolve_local_status_bar_time(
    std::chrono::system_clock::time_point time) noexcept;

[[nodiscard]] ClockHandAngles
resolve_clock_hand_angles(const StatusBarTime &time) noexcept;

} // namespace openxmb::xmb
