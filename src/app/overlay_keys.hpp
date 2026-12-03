#pragma once
#include <SDL2/SDL.h>

namespace app {
inline unsigned x11_overlay_button(unsigned button) {
    switch(button) {
    case 1:return SDL_BUTTON_LEFT;
    case 2:return SDL_BUTTON_MIDDLE;
    case 3:return SDL_BUTTON_RIGHT;
    default:return 0;
    }
}
inline SDL_Keycode x11_overlay_key(unsigned symbol) {
    if(symbol>='A'&&symbol<='Z')return static_cast<SDL_Keycode>(symbol-'A'+'a');
    if(symbol>=0x20&&symbol<=0x7e)return static_cast<SDL_Keycode>(symbol);
    if(symbol>=0xffbe&&symbol<=0xffc9)return SDLK_F1+static_cast<int>(symbol-0xffbe);
    switch(symbol) {
    case 0xff51:return SDLK_LEFT;case 0xff53:return SDLK_RIGHT;
    case 0xff52:return SDLK_UP;case 0xff54:return SDLK_DOWN;
    case 0xff0d:return SDLK_RETURN;case 0xff8d:return SDLK_KP_ENTER;
    case 0xff1b:return SDLK_ESCAPE;case 0xff09:return SDLK_TAB;
    case 0xff08:return SDLK_BACKSPACE;case 0xffff:return SDLK_DELETE;
    case 0xff63:return SDLK_INSERT;case 0xff50:return SDLK_HOME;
    case 0xff57:return SDLK_END;case 0xff55:return SDLK_PAGEUP;
    case 0xff56:return SDLK_PAGEDOWN;case 0xffe5:return SDLK_CAPSLOCK;
    case 0xffe1:return SDLK_LSHIFT;case 0xffe2:return SDLK_RSHIFT;
    case 0xffe3:return SDLK_LCTRL;case 0xffe4:return SDLK_RCTRL;
    case 0xffe9:return SDLK_LALT;case 0xffea:return SDLK_RALT;
    default:return SDLK_UNKNOWN;
    }
}
// macOS overlay input carries hardware virtual key codes (kVK_*, ANSI
// positions). Letters follow the ANSI layout, as SDL does for scancodes.
inline SDL_Keycode macos_overlay_key(unsigned code) {
    static constexpr char letters[]{
        'a','s','d','f','h','g','z','x','c','v',0,'b','q','w','e','r','y','t','1','2',
        '3','4','6','5','=','9','7','-','8','0',']','o','u','[','i','p',0,'l','j','\'',
        'k',';','\\',',','/','n','m','.'};
    if(code<sizeof(letters)&&letters[code])return static_cast<SDL_Keycode>(letters[code]);
    switch(code) {
    case 0x24:return SDLK_RETURN;case 0x4c:return SDLK_KP_ENTER;
    case 0x30:return SDLK_TAB;case 0x31:return SDLK_SPACE;
    case 0x33:return SDLK_BACKSPACE;case 0x35:return SDLK_ESCAPE;
    case 0x75:return SDLK_DELETE;case 0x72:return SDLK_INSERT;
    case 0x73:return SDLK_HOME;case 0x77:return SDLK_END;
    case 0x74:return SDLK_PAGEUP;case 0x79:return SDLK_PAGEDOWN;
    case 0x7b:return SDLK_LEFT;case 0x7c:return SDLK_RIGHT;
    case 0x7d:return SDLK_DOWN;case 0x7e:return SDLK_UP;
    case 0x39:return SDLK_CAPSLOCK;
    case 0x38:return SDLK_LSHIFT;case 0x3c:return SDLK_RSHIFT;
    case 0x3b:return SDLK_LCTRL;case 0x3e:return SDLK_RCTRL;
    case 0x3a:return SDLK_LALT;case 0x3d:return SDLK_RALT;
    case 0x7a:return SDLK_F1;case 0x78:return SDLK_F2;case 0x63:return SDLK_F3;case 0x76:return SDLK_F4;
    case 0x60:return SDLK_F5;case 0x61:return SDLK_F6;case 0x62:return SDLK_F7;case 0x64:return SDLK_F8;
    case 0x65:return SDLK_F9;case 0x6d:return SDLK_F10;case 0x67:return SDLK_F11;case 0x6f:return SDLK_F12;
    default:return SDLK_UNKNOWN;
    }
}
// Bits from macos_overlay.mm: 1 Shift, 2 Control, 4 Option, 8 Command.
inline SDL_Keymod macos_overlay_modifiers(unsigned modifiers) {
    unsigned result=KMOD_NONE;
    if(modifiers&1)result|=KMOD_SHIFT;
    if(modifiers&2)result|=KMOD_CTRL;
    if(modifiers&4)result|=KMOD_ALT;
    if(modifiers&8)result|=KMOD_GUI;
    return static_cast<SDL_Keymod>(result);
}
inline SDL_Keymod x11_overlay_modifiers(unsigned modifiers) {
    unsigned result=KMOD_NONE;
    if(modifiers&1)result|=KMOD_SHIFT;
    if(modifiers&2)result|=KMOD_CAPS;
    if(modifiers&4)result|=KMOD_CTRL;
    if(modifiers&8)result|=KMOD_ALT;
    return static_cast<SDL_Keymod>(result);
}
}
