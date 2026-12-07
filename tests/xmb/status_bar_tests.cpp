#include "openxmb/xmb/status_bar.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <span>
#include <string_view>

namespace {

void require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "status bar contract failed: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

[[nodiscard]] bool near(float actual, float expected,
                        float epsilon = 0.0001F) noexcept {
  return std::abs(actual - expected) <= epsilon;
}

[[nodiscard]] std::string_view format(openxmb::xmb::StatusBarTime time,
                                      std::span<char> buffer) {
  const auto size = openxmb::xmb::format_status_bar_time(time, buffer);
  return {buffer.data(), size};
}

} // namespace

int main() {
  using openxmb::xmb::StatusBarMetrics;
  using openxmb::xmb::StatusBarTime;
  using openxmb::xmb::resolve_clock_hand_angles;
  using openxmb::xmb::status_bar_time_from_tm;
  using openxmb::xmb::valid_status_bar_time;

  std::array<char, 16> text{};
  require(format({15, 6, 13, 0, 0}, text) == "15/6 13:00",
          "fixed scene uses compact day/month and two-digit minutes");
  require(format({1, 2, 3, 4, 5}, text) == "1/2 3:04",
          "day, month, and hour have no leading zero");
  require(format({31, 12, 23, 59, 60}, text) == "31/12 23:59",
          "maximum display fields fit the fixed stack buffer");

  using openxmb::xmb::StatusBarDateOrder;
  using openxmb::xmb::StatusBarFormat;
  using openxmb::xmb::status_bar_date_order;
  std::array<char, 32> wide{};
  const auto with = [&](StatusBarTime time, StatusBarFormat options) {
    const auto size = openxmb::xmb::format_status_bar_time(time, wide, options);
    return std::string_view{wide.data(), size};
  };
  require(status_bar_date_order("DD/MM/YYYY") == StatusBarDateOrder::day_month &&
              status_bar_date_order("MM/DD/YYYY") ==
                  StatusBarDateOrder::month_day &&
              status_bar_date_order("YYYY-MM-DD") ==
                  StatusBarDateOrder::month_day &&
              status_bar_date_order("unknown") == StatusBarDateOrder::day_month,
          "Date Format selects only the day/month order");
  require(with({15, 6, 13, 0, 0}, {.order = StatusBarDateOrder::month_day}) ==
              "6/15 13:00",
          "month-first formats put the month before the day, without a year");
  require(with({15, 6, 13, 5, 0}, {.twelve_hour = true}) == "15/6 1:05 PM",
          "12-hour clock uses an unpadded hour and PM suffix");
  require(with({1, 2, 0, 7, 0}, {.twelve_hour = true}) == "1/2 12:07 AM",
          "midnight is 12 AM on the 12-hour clock");
  require(with({1, 2, 12, 0, 0}, {.twelve_hour = true}) == "1/2 12:00 PM",
          "noon is 12 PM on the 12-hour clock");
  require(with({15, 6, 13, 5, 0}, {.twelve_hour = true, .am = "a. m.", .pm = "p. m."}) ==
              "15/6 1:05 p. m.",
          "12-hour suffixes come from the localised pair");
  require(with({15, 6, 9, 5, 0}, {.twelve_hour = true, .am = "åå", .pm = "pm"}) ==
              "15/6 9:05 åå",
          "multi-byte day-period suffixes are appended whole");
  require(with({1, 2, 3, 4, 5}, {.seconds = true}) == "1/2 3:04:05",
          "Show Seconds appends two-digit seconds");
  require(with({31, 12, 23, 59, 59},
               {.order = StatusBarDateOrder::month_day,
                .twelve_hour = true,
                .seconds = true}) == "12/31 11:59:59 PM",
          "longest form fits the renderer's buffer");

  std::array<char, 11> short_buffer{};
  require(openxmb::xmb::format_status_bar_time({31, 12, 23, 59, 0},
                                               short_buffer) == 0,
          "undersized output is rejected without truncation");
  require(short_buffer.front() == '\0',
          "failed formatting leaves an empty C string");
  require(!valid_status_bar_time({0, 6, 13, 0, 0}),
          "invalid civil fields are rejected");
  require(openxmb::xmb::format_status_bar_time({15, 13, 13, 0, 0}, text) ==
              0,
          "invalid values never reach rendering text");

  std::tm civil{};
  civil.tm_mday = 15;
  civil.tm_mon = 5;
  civil.tm_hour = 13;
  civil.tm_min = 0;
  civil.tm_sec = 7;
  require(status_bar_time_from_tm(civil) == StatusBarTime{15, 6, 13, 0, 7},
          "standard tm conversion normalizes the zero-based month");

  constexpr auto pi = 3.14159265358979323846F;
  const auto noon = resolve_clock_hand_angles({15, 6, 12, 0, 0});
  require(near(noon.hour_radians, -0.5F * pi),
          "hour hand points up at noon");
  require(near(noon.minute_radians, -0.5F * pi),
          "minute hand points up on the hour");
  const auto half_past = resolve_clock_hand_angles({15, 6, 3, 30, 0});
  require(near(half_past.minute_radians, 0.5F * pi),
          "minute hand points down at half past");
  require(near(half_past.hour_radians, pi / 12.0F),
          "hour hand includes fractional-hour movement");

  require(near(StatusBarMetrics::frame_x, 1329.0F) &&
              near(StatusBarMetrics::frame_y, 75.0F) &&
              near(StatusBarMetrics::frame_width, 590.0F) &&
              near(StatusBarMetrics::frame_height, 57.0F),
          "authoritative frame measurements remain pinned");
  require(near(StatusBarMetrics::icon_center_x, 1789.5F) &&
              near(StatusBarMetrics::icon_center_y, 103.5F) &&
              near(StatusBarMetrics::icon_radius, 16.0F),
          "authoritative clock icon measurements remain pinned");
  require(near(StatusBarMetrics::text_right_x, 1755.5F),
          "text ends at the measured icon gap");
}
