#pragma once

#include <cmath>
#include <cstdlib>
#include <optional>

namespace openxmb::harness {

// Visual-capture determinism. When OPENXMB_HARNESS_FRAME_SECONDS is set to a
// positive number, scripted harness input (OPENXMB_HARNESS_ACTIONS) is paced by
// the frame count at that fixed step, and input-driven motion such as the
// on-screen keyboard's right-stick drift advances by the same step, instead of
// following wall-clock time. Without the variable nothing changes.
[[nodiscard]] inline std::optional<double> frame_seconds()
{
    static const std::optional<double> value = []() -> std::optional<double> {
        const char* raw = std::getenv("OPENXMB_HARNESS_FRAME_SECONDS");
        if(raw == nullptr || *raw == '\0') {
            return std::nullopt;
        }
        char* end = nullptr;
        const double seconds = std::strtod(raw, &end);
        if(end == raw || *end != '\0' || !std::isfinite(seconds) || seconds <= 0.0 || seconds > 1.0) {
            return std::nullopt;
        }
        return seconds;
    }();
    return value;
}

} // namespace openxmb::harness
