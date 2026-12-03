#include "openxmb/xmb/background.hpp"
#include <chrono>
#include <cstdlib>
#include <thread>
#include <iostream>
#include <stdexcept>
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main() try {
    // Capture mode pins every continuous UI animation (focus pulses, breathing
    // glow, page arrows) so two captures of one build are identical.
#ifdef _WIN32
    _putenv_s("OPENXMB_FIXED_WAVE_SECONDS","4.0");
#else
    setenv("OPENXMB_FIXED_WAVE_SECONDS","4.0",1);
#endif
    const auto first=openxmb::xmb::animation_clock_seconds();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto second=openxmb::xmb::animation_clock_seconds();
    check(first==4.0&&second==4.0,"fixed wave seconds pins the animation clock");
    std::cout<<"animation clock ok\n";
    return 0;
} catch(const std::exception& error) {std::cerr<<error.what()<<"\n";return 1;}
