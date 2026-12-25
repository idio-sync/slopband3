#include "gamepad_guitar.h"
#include <utility>

namespace band3::input {

namespace {

constexpr std::pair<std::string_view, PadButton> kNames[] = {
    {"a", PadButton::kA},
    {"b", PadButton::kB},
    {"x", PadButton::kX},
    {"y", PadButton::kY},
    {"lb", PadButton::kLeftBumper},
    {"rb", PadButton::kRightBumper},
    {"lt", PadButton::kLeftTrigger},
    {"rt", PadButton::kRightTrigger},
    {"ls", PadButton::kLeftStick},
    {"rs", PadButton::kRightStick},
    {"dpad_up", PadButton::kDpadUp},
    {"dpad_down", PadButton::kDpadDown},
    {"dpad_left", PadButton::kDpadLeft},
    {"dpad_right", PadButton::kDpadRight},
};

// a button's XINPUT_GAMEPAD bit; 0 for a trigger
constexpr uint16_t Bit(PadButton button) {
    switch (button) {
    case PadButton::kA: return xbox::kButtonA;
    case PadButton::kB: return xbox::kButtonB;
    case PadButton::kX: return xbox::kButtonX;
    case PadButton::kY: return xbox::kButtonY;
    case PadButton::kLeftBumper: return xbox::kLeftShoulder;
    case PadButton::kRightBumper: return xbox::kRightShoulder;
    case PadButton::kLeftStick: return xbox::kLeftThumb;
    case PadButton::kRightStick: return xbox::kRightThumb;
    case PadButton::kDpadUp: return xbox::kDpadUp;
    case PadButton::kDpadDown: return xbox::kDpadDown;
    case PadButton::kDpadLeft: return xbox::kDpadLeft;
    case PadButton::kDpadRight: return xbox::kDpadRight;
    case PadButton::kLeftTrigger:
    case PadButton::kRightTrigger: return 0;
    }
    return 0;
}

bool TriggerDown(uint8_t value, bool was) {
    return value >= (was ? GamepadGuitar::kTriggerUp : GamepadGuitar::kTriggerDown);
}

}

std::optional<PadButton> ParsePadButton(std::string_view name) {
    for (const auto& [known, button] : kNames) {
        if (known == name) return button;
    }
    return std::nullopt;
}

uint8_t GamepadGuitar::Frets(const Gamepad360& pad, const FretButtons& buttons) {
    left_trigger_ = TriggerDown(pad.left_trigger, left_trigger_);
    right_trigger_ = TriggerDown(pad.right_trigger, right_trigger_);
    uint8_t frets = 0;
    for (int f = 0; f < kFretCount; f++) {
        const PadButton button = buttons[f];
        const bool down = button == PadButton::kLeftTrigger    ? left_trigger_
                          : button == PadButton::kRightTrigger ? right_trigger_
                                                               : (pad.buttons & Bit(button)) != 0;
        if (down) frets |= static_cast<uint8_t>(1u << f);
    }
    return frets;
}

Gamepad360 GamepadGuitar::Read(const Gamepad360& pad, const Settings& settings, bool playing,
                               Clock::time_point now) {
    if (!playing) {
        *this = {};
        return pad;
    }
    const uint8_t frets = Frets(pad, settings.frets);
    const uint8_t pressed = playing_ ? static_cast<uint8_t>(frets & ~held_) : uint8_t{0};
    playing_ = true;
    held_ = frets;

    if (!settings.auto_strum) {
        strumming_ = 0;
        pressed_at_.reset();
        strummed_at_.reset();
    } else {
        // a chord's frets join the strum on its way; one after it starts another
        if (pressed && !pressed_at_) {
            pressed_at_ = now;
            strumming_ = 0;
        }
        strumming_ |= pressed;
        if (pressed_at_ && now - *pressed_at_ >= settings.strum_delay) {
            pressed_at_.reset();
            strummed_at_ = now;
            strum_up_ = !strum_up_;
        }
        if (!pressed_at_ && strummed_at_ && now - *strummed_at_ >= kFretLinger) strumming_ = 0;
        if (strummed_at_ && now - *strummed_at_ >= kStrumHold) strummed_at_.reset();
    }

    Gamepad360 out = pad;
    for (const PadButton button : kGuitarFretButtons) out.buttons &= static_cast<uint16_t>(~Bit(button));
    for (const PadButton button : settings.frets) {
        out.buttons &= static_cast<uint16_t>(~Bit(button));
        if (button == PadButton::kLeftTrigger) out.left_trigger = 0;
        if (button == PadButton::kRightTrigger) out.right_trigger = 0;
    }
    for (int f = 0; f < kFretCount; f++) {
        if ((frets | strumming_) & (1u << f)) out.buttons |= Bit(kGuitarFretButtons[f]);
    }
    if (strummed_at_) out.buttons |= strum_up_ ? xbox::kDpadUp : xbox::kDpadDown;
    return out;
}

}
