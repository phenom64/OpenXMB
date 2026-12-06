#pragma once
#include <array>
#include <cstdint>

namespace app {
// SDL is the fallback until native delivery is proven. Native then owns Guide
// for this registration against SDL, avoiding duplicate completed taps.
// Background (XInputGetStateEx + RawHID) tracks independently so it still fires
// when a game/app owns foreground (where v0 GameInput ExclusiveForeground does
// not deliver) while deduplicating simultaneous presses across sources.
class GuideTiming {
public:
    enum class Source {sdl,native,background};
    static constexpr std::uint64_t cross_source_dedup_us = 250000;
    bool edge(Source source,bool pressed,std::uint64_t timestamp) {
        const auto index=static_cast<unsigned>(source);
        if(seen_[index]&&timestamp<last_[index])return false;
        seen_[index]=true;last_[index]=timestamp;
        if(source==Source::sdl) {
            if(native_authority_)return false;
            if(held_[index]==pressed)return false;
            held_[index]=pressed;
            if(pressed){
                if(bg_pressed_ && timestamp<=bg_press_+cross_source_dedup_us)return false;
                sdl_press_=timestamp;sdl_pressed_=true;
            }
            return pressed;
        }
        if(source==Source::background) {
            const bool was_held=held_[index];held_[index]=pressed;
            if(!pressed||was_held)return false;
            if(held_[1])return false;
            if(native_pressed_ && timestamp<=native_press_+cross_source_dedup_us)return false;
            if(sdl_pressed_ && timestamp<=sdl_press_+cross_source_dedup_us)return false;
            bg_press_=timestamp;bg_pressed_=true;
            return true;
        }
        if(!native_authority_) {
            native_authority_=true;
            // An in-flight SDL hold represents the same handover gesture.
            suppress_native_hold_=held_[0];
        }
        const bool was_held=held_[index];held_[index]=pressed;
        if(!pressed){suppress_native_hold_=false;return false;}
        if(was_held||suppress_native_hold_)return false;
        if(sdl_pressed_&&timestamp<=sdl_press_)return false;
        if(bg_pressed_&&timestamp<=bg_press_+cross_source_dedup_us)return false;
        native_press_=timestamp;native_pressed_=true;
        return true;
    }
    void reset() {*this=GuideTiming{};}
private:
    std::array<bool,3> held_{},seen_{};
    std::array<std::uint64_t,3> last_{};
    bool native_authority_{},suppress_native_hold_{},sdl_pressed_{},native_pressed_{},bg_pressed_{};
    std::uint64_t sdl_press_{},native_press_{},bg_press_{};
};
}
