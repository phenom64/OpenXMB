#pragma once
#include <aurore/input/button_repeat.hpp>

namespace app {
// The shell's 23 controller buttons and two analog triggers. Held directions
// first repeat ~0.30 s after the press, as RPCS3 firmware captures of the PS3
// XMB show (.workflow/beta4/ps3-motion); buttons pressed again within 0.28 s
// are bounces.
using ButtonTiming = aurore::input::ButtonRepeat<23, 2>;
}
