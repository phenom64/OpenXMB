#include "openxmb/desktop/passcode.hpp"

#include "openxmb/desktop/signature.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <random>

namespace openxmb::desktop::passcode {
namespace {
constexpr std::string_view kScheme = "sha512i";
constexpr unsigned kRounds = 20000;

bool is_hex(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// Constant-time: the comparison does not stop at the first difference.
bool same(std::string_view a, std::string_view b) {
    if(a.size() != b.size()) return false;
    unsigned char diff = 0;
    for(std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

std::string digest(std::string_view digits, std::string_view salt_hex, unsigned rounds) {
    auto state = signature::sha512(std::string(salt_hex) + ':' + std::string(digits));
    for(unsigned i = 1; i < rounds; ++i) {
        signature::Sha512 next;
        next.update(state.data(), state.size());
        next.update(salt_hex);
        state = next.finish();
    }
    return signature::to_hex(state.data(), state.size());
}
}

bool well_formed(std::string_view digits) {
    return digits.size() == length && std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; });
}

std::string seal(std::string_view digits, std::string_view salt_hex, unsigned rounds) {
    return std::string(kScheme) + '$' + std::to_string(rounds) + '$' + std::string(salt_hex) + '$' + digest(digits, salt_hex, rounds);
}

std::string seal(std::string_view digits) {
    std::random_device random;
    std::array<std::uint8_t, 16> salt{};
    for(auto& byte : salt) byte = static_cast<std::uint8_t>(random() & 0xFFU);
    return seal(digits, signature::to_hex(salt.data(), salt.size()), kRounds);
}

bool is_sealed(std::string_view stored) {
    return stored.starts_with(std::string(kScheme) + '$');
}

bool matches(std::string_view sealed, std::string_view digits) {
    if(!well_formed(digits) || !is_sealed(sealed)) return false;
    const auto rest = sealed.substr(kScheme.size() + 1);
    const auto first = rest.find('$');
    if(first == std::string_view::npos) return false;
    const auto second = rest.find('$', first + 1);
    if(second == std::string_view::npos) return false;
    const auto rounds_text = rest.substr(0, first), salt = rest.substr(first + 1, second - first - 1), hash = rest.substr(second + 1);
    unsigned rounds = 0;
    const auto parsed = std::from_chars(rounds_text.data(), rounds_text.data() + rounds_text.size(), rounds);
    if(parsed.ec != std::errc{} || parsed.ptr != rounds_text.data() + rounds_text.size() || rounds == 0 || rounds > 1'000'000) return false;
    if(!is_hex(salt) || !is_hex(hash)) return false;
    return same(digest(digits, salt, rounds), hash);
}

std::string_view letters(int digit) {
    static constexpr std::array<std::string_view, 10> table{"", "", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ"};
    return digit >= 0 && digit <= 9 ? table[static_cast<std::size_t>(digit)] : std::string_view{};
}

int digit_for(QuickInput input) {
    static constexpr std::array<int, 10> table{1, 2, 3, 4, 5, 6, 7, 8, 9, 0};
    return table[static_cast<std::size_t>(input)];
}

QuickInput input_for(int digit) {
    static constexpr std::array<QuickInput, 10> table{QuickInput::stick_down, QuickInput::l1, QuickInput::triangle, QuickInput::r1, QuickInput::l2,
        QuickInput::square, QuickInput::r2, QuickInput::stick_left, QuickInput::stick_up, QuickInput::stick_right};
    return table[static_cast<std::size_t>(std::clamp(digit, 0, 9))];
}

std::optional<QuickInput> StickFlick::update(float x, float y) {
    constexpr float press = 0.75F, release = 0.35F;
    const float magnitude = std::hypot(x, y);
    if(magnitude < release) {
        armed_ = true;
        return std::nullopt;
    }
    if(!armed_ || magnitude < press) return std::nullopt;
    armed_ = false;
    // Screen convention: negative y is up.
    if(std::abs(x) > std::abs(y)) return x < 0 ? QuickInput::stick_left : QuickInput::stick_right;
    return y < 0 ? QuickInput::stick_up : QuickInput::stick_down;
}

}
