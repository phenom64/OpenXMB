#include "openxmb/xmb/earth_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace openxmb::xmb {
namespace {

constexpr double kDegrees = std::numbers::pi / 180.0;

[[nodiscard]] double wrap180(double degrees) noexcept {
  degrees = std::fmod(degrees + 180.0, 360.0);
  if (degrees < 0.0) degrees += 360.0;
  return degrees - 180.0;
}

// The setup zone list (openxmb::setup::time_zones) names these places. A
// zone spanning a large country is centred on the country so the whole of it
// is in view, rather than on one of its cities.
constexpr std::pair<std::string_view, GeoPoint> kZonePlaces[]{
    {"Pacific/Honolulu", {20.8, -157.5}},
    {"America/Anchorage", {62.0, -150.0}},
    {"America/Los_Angeles", {38.5, -120.5}},
    {"America/Denver", {40.5, -106.0}},
    {"America/Phoenix", {34.2, -111.7}},
    {"America/Chicago", {38.0, -92.0}},
    {"America/New_York", {39.5, -77.0}},
    {"America/Halifax", {45.5, -63.5}},
    {"America/St_Johns", {48.5, -55.5}},
    {"America/Sao_Paulo", {-15.8, -47.9}},
    {"Atlantic/Azores", {38.3, -27.5}},
    {"Etc/UTC", {51.48, 0.0}},
    {"Europe/London", {53.5, -4.0}},
    {"Europe/Amsterdam", {52.37, 4.9}},
    {"Europe/Berlin", {52.52, 13.4}},
    {"Europe/Paris", {48.86, 2.35}},
    {"Europe/Rome", {41.9, 12.5}},
    {"Europe/Zurich", {47.38, 8.54}},
    {"Europe/Athens", {41.0, 25.0}},
    {"Africa/Johannesburg", {-25.75, 28.19}},
    {"Europe/Moscow", {57.0, 35.0}},
    {"Asia/Dubai", {24.8, 55.0}},
    {"Asia/Kabul", {34.56, 69.21}},
    {"Asia/Karachi", {27.5, 68.5}},
    {"Asia/Kolkata", {22.0, 79.0}},
    {"Asia/Kathmandu", {27.72, 85.32}},
    {"Asia/Dhaka", {23.81, 90.41}},
    {"Asia/Yangon", {16.87, 96.2}},
    {"Asia/Bangkok", {10.0, 103.0}},
    {"Asia/Shanghai", {33.0, 110.0}},
    {"Asia/Singapore", {1.35, 103.82}},
    {"Asia/Tokyo", {36.5, 138.5}},
    {"Asia/Seoul", {37.57, 126.98}},
    {"Australia/Adelaide", {-34.93, 138.6}},
    {"Australia/Darwin", {-12.46, 130.84}},
    {"Australia/Sydney", {-35.5, 149.0}},
    {"Australia/Brisbane", {-27.47, 153.03}},
    {"Pacific/Noumea", {-22.28, 166.46}},
    {"Pacific/Auckland", {-39.5, 175.0}},
};

} // namespace

GeoPoint subsolar_point(std::chrono::system_clock::time_point instant) noexcept {
  const double unix_seconds =
      std::chrono::duration<double>(instant.time_since_epoch()).count();
  // Days since J2000.0 (2000-01-01 12:00 UT).
  const double n = unix_seconds / 86400.0 + 2440587.5 - 2451545.0;
  const double mean_longitude = 280.460 + 0.9856474 * n;
  const double mean_anomaly = (357.528 + 0.9856003 * n) * kDegrees;
  const double ecliptic_longitude =
      (mean_longitude + 1.915 * std::sin(mean_anomaly) +
       0.020 * std::sin(2.0 * mean_anomaly)) * kDegrees;
  const double obliquity = (23.439 - 0.0000004 * n) * kDegrees;
  const double declination =
      std::asin(std::sin(obliquity) * std::sin(ecliptic_longitude));
  const double right_ascension =
      std::atan2(std::cos(obliquity) * std::sin(ecliptic_longitude),
                 std::cos(ecliptic_longitude));
  const double sidereal_degrees = 280.46061837 + 360.98564736629 * n;
  return {declination / kDegrees,
          wrap180(right_ascension / kDegrees - sidereal_degrees)};
}

std::array<float, 3> earth_direction(GeoPoint point) noexcept {
  const double latitude = point.latitude * kDegrees;
  const double around = (point.longitude - 45.0) * kDegrees;
  return {static_cast<float>(std::cos(latitude) * std::sin(around)),
          static_cast<float>(std::sin(latitude)),
          static_cast<float>(std::cos(latitude) * std::cos(around))};
}

std::optional<GeoPoint> zone_location(std::string_view zone_id) noexcept {
  for (const auto &[id, place] : kZonePlaces)
    if (id == zone_id) return place;
  return std::nullopt;
}

GeoPoint approach(GeoPoint from, GeoPoint to, double amount) noexcept {
  amount = std::clamp(amount, 0.0, 1.0);
  const double turn = wrap180(to.longitude - from.longitude);
  return {from.latitude + (to.latitude - from.latitude) * amount,
          wrap180(from.longitude + turn * amount)};
}

} // namespace openxmb::xmb
