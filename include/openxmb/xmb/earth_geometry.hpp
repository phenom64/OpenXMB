#pragma once

#include <array>
#include <chrono>
#include <optional>
#include <string_view>

// Where things are on the Earth, for the Gaia globe shown behind the Time
// Zone list: a place for each time zone, where the Sun is overhead at a given
// instant, and both as directions in the globe's frame.
namespace openxmb::xmb {

struct GeoPoint {
  double latitude{};  // degrees, north positive
  double longitude{}; // degrees, east positive, -180..180
};

// The point on the Earth with the Sun directly overhead at `instant`
// (NOAA low-precision solar coordinates, good to about 0.1 degrees). The
// globe lights the hemisphere around it, so day and night follow the clock.
[[nodiscard]] GeoPoint subsolar_point(std::chrono::system_clock::time_point instant) noexcept;

// A unit direction from the Earth's centre through `point`, in the frame of
// the Gaia ground cubemap: +Y is the North Pole and the cubemap's +Z face is
// centred on 0 N 45 E, its +X face on 0 N 135 E.
[[nodiscard]] std::array<float, 3> earth_direction(GeoPoint point) noexcept;

// The region a time zone is named for (its cities, or the country they
// span), keyed by IANA zone id; nullopt for zones with no single place.
[[nodiscard]] std::optional<GeoPoint> zone_location(std::string_view zone_id) noexcept;

// Moves `from` towards `to` along the shorter way round in longitude, by
// `amount` (0 keeps `from`, 1 reaches `to`).
[[nodiscard]] GeoPoint approach(GeoPoint from, GeoPoint to, double amount) noexcept;

} // namespace openxmb::xmb
