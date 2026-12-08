#include "openxmb/xmb/earth_geometry.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

int failures = 0;

void require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

void require_near(double actual, double expected, double tolerance, std::string_view message) {
  if (std::abs(actual - expected) > tolerance) {
    std::cerr << "FAIL: " << message << " (got " << actual << ", expected " << expected << ")\n";
    ++failures;
  }
}

using std::chrono::sys_days;
using namespace std::chrono;

void test_subsolar_point() {
  using openxmb::xmb::subsolar_point;
  // June solstice 2026 (21 June ~08:24 UT): the Sun is over the Tropic of
  // Cancer. At 12:00 UT it is near the Greenwich meridian (equation of time
  // about -1.5 minutes, so ~0.4 degrees west).
  const auto june = subsolar_point(sys_days{2026y / June / 21} + 12h);
  require_near(june.latitude, 23.44, 0.1, "June solstice declination");
  require_near(june.longitude, 0.0, 1.0, "noon UT is over Greenwich");
  // December solstice: the Tropic of Capricorn.
  const auto december = subsolar_point(sys_days{2026y / December / 21} + 12h);
  require_near(december.latitude, -23.44, 0.1, "December solstice declination");
  // Equinox: the equator.
  const auto march = subsolar_point(sys_days{2026y / March / 20} + 14h + 46min);
  require_near(march.latitude, 0.0, 0.1, "March equinox declination");
  // Early November the equation of time peaks at +16.4 minutes: the Sun
  // crosses Greenwich about 16 minutes before noon UT, so at noon it is
  // about 4.1 degrees west.
  const auto november = subsolar_point(sys_days{2026y / November / 3} + 12h);
  require_near(november.longitude, -4.1, 0.3, "equation of time in November");
  // Six hours later the Sun has moved 90 degrees west.
  const auto evening = subsolar_point(sys_days{2026y / June / 21} + 18h);
  require_near(evening.longitude, june.longitude - 90.0, 0.1, "the Sun moves 15 degrees an hour");
}

void test_earth_direction() {
  using openxmb::xmb::earth_direction;
  const auto north = earth_direction({90.0, 0.0});
  require_near(north[1], 1.0, 1e-6, "the North Pole is +Y");
  // The ground cubemap's +Z face is centred on 45 E, its +X face on 135 E.
  const auto plus_z = earth_direction({0.0, 45.0});
  require_near(plus_z[2], 1.0, 1e-6, "0 N 45 E is +Z");
  const auto plus_x = earth_direction({0.0, 135.0});
  require_near(plus_x[0], 1.0, 1e-6, "0 N 135 E is +X");
  const auto minus_x = earth_direction({0.0, -45.0});
  require_near(minus_x[0], -1.0, 1e-6, "0 N 45 W is -X");
  const auto london = earth_direction({51.5, 0.0});
  require_near(std::hypot(london[0], london[1], london[2]), 1.0, 1e-6, "directions are unit length");
}

void test_zone_locations() {
  using openxmb::xmb::zone_location;
  const auto london = zone_location("Europe/London");
  require(london && london->latitude > 50 && london->latitude < 58 && london->longitude > -8 && london->longitude < 2,
          "London's zone is centred on the British Isles");
  const auto india = zone_location("Asia/Kolkata");
  require(india && india->latitude > 8 && india->latitude < 35 && india->longitude > 68 && india->longitude < 90,
          "India's zone is centred on India");
  const auto auckland = zone_location("Pacific/Auckland");
  require(auckland && auckland->latitude < -30, "Auckland is in the southern hemisphere");
  require(!zone_location("Nowhere/Atlantis"), "unknown zones have no place");
}

void test_approach() {
  using openxmb::xmb::approach;
  // From Auckland (175 E) to Honolulu (157.5 W) goes east across the date
  // line, not back across the whole globe.
  const auto half = approach({-39.5, 175.0}, {20.8, -157.5}, 0.5);
  require(half.longitude > 175.0 || half.longitude < -170.0, "longitude crosses the date line the short way");
  require_near(approach({0, 10}, {10, 20}, 1.0).longitude, 20.0, 1e-9, "approach reaches its target");
  require_near(approach({0, 10}, {10, 20}, 0.0).latitude, 0.0, 1e-9, "approach starts at its origin");
}

} // namespace

int main() {
  test_subsolar_point();
  test_earth_direction();
  test_zone_locations();
  test_approach();
  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return EXIT_FAILURE;
  }
  std::cout << "earth geometry tests passed\n";
  return EXIT_SUCCESS;
}
