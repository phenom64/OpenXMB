#include "openxmb/desktop/passcode.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace pc = openxmb::desktop::passcode;

static void require(bool condition, const char* message) {
    if(!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

int main() {
    require(pc::well_formed("0000") && pc::well_formed("1234"), "four digits are a passcode");
    require(!pc::well_formed("123") && !pc::well_formed("12345") && !pc::well_formed("12a4") && !pc::well_formed(""),
            "anything else is not");

    const auto sealed = pc::seal("4821");
    require(pc::is_sealed(sealed), "a sealed passcode is recognisable");
    require(sealed.find("4821") == std::string::npos, "the digits never appear in the stored form");
    require(pc::matches(sealed, "4821"), "the right digits match");
    require(!pc::matches(sealed, "4820") && !pc::matches(sealed, "") && !pc::matches(sealed, "48210"), "wrong digits do not");
    require(pc::seal("4821") != sealed, "each seal has its own salt");

    const auto fixed = pc::seal("1111", "00ff", 3);
    require(fixed.starts_with("sha512i$3$00ff$") && pc::matches(fixed, "1111"), "the round count and salt are stored");
    require(pc::seal("1111", "00ff", 3) == fixed, "sealing is deterministic for a given salt");
    require(!pc::matches("1111", "1111"), "a plain stored passcode is not a sealed one");
    for(const auto* broken : {"sha512i$", "sha512i$x$00$aa", "sha512i$3$zz$aa", "sha512i$0$00ff$aa", "sha512i$3$00ff$", "sha512i$3$00ff"})
        require(!pc::matches(broken, "1111"), "malformed stored values never match");

    require(pc::letters(2) == "ABC" && pc::letters(7) == "PQRS" && pc::letters(9) == "WXYZ", "keypad lettering");
    require(pc::letters(1).empty() && pc::letters(0).empty() && pc::letters(10).empty(), "1 and 0 carry no letters");

    for(int digit = 0; digit <= 9; ++digit)
        require(pc::digit_for(pc::input_for(digit)) == digit, "every digit has exactly one quick input");
    require(pc::digit_for(pc::QuickInput::l1) == 1 && pc::digit_for(pc::QuickInput::r2) == 6 && pc::digit_for(pc::QuickInput::stick_down) == 0,
            "quick inputs follow the keypad layout");

    pc::StickFlick flick;
    require(!flick.update(0.2F, 0.0F), "a resting stick enters nothing");
    require(flick.update(0.0F, -0.9F) == pc::QuickInput::stick_up, "pushing up enters once");
    require(!flick.update(0.1F, -0.95F) && !flick.update(0.0F, -0.5F), "holding it does not repeat");
    require(!flick.update(0.0F, 0.1F), "it re-arms near the centre");
    require(flick.update(-0.9F, 0.2F) == pc::QuickInput::stick_left, "then the next direction enters");
    require(!flick.update(0.0F, 0.0F) && flick.update(0.8F, 0.1F) == pc::QuickInput::stick_right, "right");
    require(!flick.update(0.0F, 0.0F) && flick.update(0.1F, 0.9F) == pc::QuickInput::stick_down, "down");

    std::cout << "Passcode sealing, keypad and quick entry passed\n";
}
