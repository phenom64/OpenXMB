#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// The OpenXMB passcode: four digits, like the PS3 system password that gates
// Internet Browser Start Control, plus OpenXMB's sign-in lock.
namespace openxmb::desktop::passcode {

inline constexpr std::size_t length = 4;
// Preference holding the sealed passcode, and the pre-sealing plain one.
inline constexpr std::string_view preference = "security.passcode";
inline constexpr std::string_view legacy_preference = "security.pin";

[[nodiscard]] bool well_formed(std::string_view digits);

// The stored form, never the digits themselves:
//   "sha512i$<rounds>$<salt hex>$<digest hex>"
// where the digest is SHA-512 iterated `rounds` times over salt and digits.
// Four digits are only 10,000 guesses, so this keeps the passcode out of
// config.json in plain text; it is a shell lock, not account security.
[[nodiscard]] std::string seal(std::string_view digits);
[[nodiscard]] std::string seal(std::string_view digits, std::string_view salt_hex, unsigned rounds);
[[nodiscard]] bool matches(std::string_view sealed, std::string_view digits);
[[nodiscard]] bool is_sealed(std::string_view stored);

// The letters a phone keypad prints under each digit ("ABC" under 2).
[[nodiscard]] std::string_view letters(int digit);

// Quick entry: each digit is one controller input, laid out like the keypad.
//   1 L1   2 Triangle/Y   3 R1
//   4 L2   5 Square/X     6 R2
//   7 RS left  8 RS up  9 RS right
//              0 RS down
// Cross/A presses the focused key and Circle/B deletes or backs out, so
// neither carries a digit (as on the Xbox passkey screen).
enum class QuickInput { l1, triangle, r1, l2, square, r2, stick_left, stick_up, stick_right, stick_down };
[[nodiscard]] int digit_for(QuickInput input);
[[nodiscard]] QuickInput input_for(int digit);

// The right stick as quick entry: a direction counts once when the stick is
// pushed past `press` and again only after returning inside `release`.
class StickFlick {
public:
    std::optional<QuickInput> update(float x, float y);

private:
    bool armed_ = true;
};

}
