#pragma once
#include <cstdint>
#include "key_capture.h"

// Alt+Enter, which switches between the window and fullscreen: the SDK's key
// binds (rex::ui::RegisterBind) don't look at modifiers, so Band3App's
// FullscreenKeyListener gives this the window's keys instead. UI thread only.

namespace band3::launcher {

class FullscreenKey {
public:
    struct Press {
        // switch now
        bool toggle = false;
        // the key is this one's alone: not ImGui's (Enter there would select a
        // row), the game's or a bind's
        bool consume = false;
    };

    // a key went down (`repeat`: it already was). While a key bind's row waits
    // for a key (`capturing`) Alt+Enter is the row's.
    Press Down(uint16_t virtual_key, bool repeat, bool shift, bool ctrl, bool alt, bool super, bool capturing) {
        constexpr uint16_t kVkReturn = 0x0D;
        const bool toggle = !capturing && !repeat && virtual_key == kVkReturn && alt && !shift && !ctrl && !super;
        // the Enter it took stays taken as it repeats, with Alt let go first too
        return {toggle, guard_.Down(virtual_key, repeat, toggle)};
    }
    void Up(uint16_t virtual_key) { guard_.Up(virtual_key); }
    void Clear() { guard_.Clear(); }

private:
    BindGuard guard_;
};

}
