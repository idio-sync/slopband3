#include "gamepad_guitar.h"
#include <algorithm>
#include <cstdlib>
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
    {"ls_up", PadButton::kLeftStickUp},
    {"ls_down", PadButton::kLeftStickDown},
    {"rs_up", PadButton::kRightStickUp},
    {"rs_down", PadButton::kRightStickDown},
};

// a button's XINPUT_GAMEPAD bit; 0 for a trigger or a stick's direction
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
    default: return 0;
    }
}

// a trigger, or how far a stick is one way, and what counts as held
struct Analog {
    PadButton button;
    int value;
    int down;
    int up;
};
std::array<Analog, 6> Analogs(const Gamepad360& pad) {
    using G = GamepadGuitar;
    return {{{PadButton::kLeftTrigger, pad.left_trigger, G::kTriggerDown, G::kTriggerUp},
             {PadButton::kRightTrigger, pad.right_trigger, G::kTriggerDown, G::kTriggerUp},
             {PadButton::kLeftStickUp, pad.thumb_ly, G::kStickDown, G::kStickUp},
             {PadButton::kLeftStickDown, -pad.thumb_ly, G::kStickDown, G::kStickUp},
             {PadButton::kRightStickUp, pad.thumb_ry, G::kStickDown, G::kStickUp},
             {PadButton::kRightStickDown, -pad.thumb_ry, G::kStickDown, G::kStickUp}}};
}

constexpr uint32_t Mask(PadButton button) { return 1u << static_cast<uint32_t>(button); }

// lets `button` go, so it does nothing but fret or strum
void Release(Gamepad360& pad, PadButton button) {
    pad.buttons &= static_cast<uint16_t>(~Bit(button));
    switch (button) {
    case PadButton::kLeftTrigger: pad.left_trigger = 0; break;
    case PadButton::kRightTrigger: pad.right_trigger = 0; break;
    case PadButton::kLeftStickUp: pad.thumb_ly = std::min<int16_t>(pad.thumb_ly, 0); break;
    case PadButton::kLeftStickDown: pad.thumb_ly = std::max<int16_t>(pad.thumb_ly, 0); break;
    case PadButton::kRightStickUp: pad.thumb_ry = std::min<int16_t>(pad.thumb_ry, 0); break;
    case PadButton::kRightStickDown: pad.thumb_ry = std::max<int16_t>(pad.thumb_ry, 0); break;
    default: break;
    }
}

// How far `value` is from `rest` to `full`, as RB3 reads a guitar's bar:
// -32768 released to 32767 fully pressed
int16_t Bar(int value, int rest, int full) {
    const int64_t pressed = std::clamp(value, rest, full) - rest;
    return static_cast<int16_t>(-32768 + pressed * 65535 / (full - rest));
}

// the bar as `pad`'s stick or trigger has it, which it lets go
int16_t TakeWhammy(Gamepad360& pad, PadWhammy whammy) {
    using G = GamepadGuitar;
    const auto stick = [](int16_t& axis) {
        return Bar(std::abs(static_cast<int>(std::exchange(axis, int16_t{0}))), G::kWhammyStickRest, 32767);
    };
    const auto trigger = [](uint8_t& pulled) {
        return Bar(std::exchange(pulled, uint8_t{0}), G::kWhammyTriggerRest, 255);
    };
    switch (whammy) {
    case PadWhammy::kLeftStickX: return stick(pad.thumb_lx);
    case PadWhammy::kLeftStickY: return stick(pad.thumb_ly);
    case PadWhammy::kRightStickX: return stick(pad.thumb_rx);
    case PadWhammy::kRightStickY: return stick(pad.thumb_ry);
    case PadWhammy::kLeftTrigger: return trigger(pad.left_trigger);
    case PadWhammy::kRightTrigger: return trigger(pad.right_trigger);
    case PadWhammy::kNone: break;
    }
    return -32768;
}

}

std::optional<PadButton> ParsePadButton(std::string_view name) {
    for (const auto& [known, button] : kNames) {
        if (known == name) return button;
    }
    return std::nullopt;
}

std::optional<PadWhammy> ParsePadWhammy(std::string_view name) {
    constexpr std::pair<std::string_view, PadWhammy> kNames[] = {
        {"none", PadWhammy::kNone},
        {"ls_x", PadWhammy::kLeftStickX},
        {"ls_y", PadWhammy::kLeftStickY},
        {"rs_x", PadWhammy::kRightStickX},
        {"rs_y", PadWhammy::kRightStickY},
        {"lt", PadWhammy::kLeftTrigger},
        {"rt", PadWhammy::kRightTrigger},
    };
    for (const auto& [known, whammy] : kNames) {
        if (known == name) return whammy;
    }
    return std::nullopt;
}

Gamepad360 GamepadGuitar::ReadTwoLanes(const Gamepad360& pad, const Settings& settings,
                                       Clock::time_point now) {
    if (!playing_ && pad.thumb_rx <= kBarAtRest) bar_ = true;
    const PadWhammy whammy = settings.whammy;
    // whether each lane's stick is its own, not the whammy bar's
    const std::array<bool, 2> stick{
        whammy != PadWhammy::kLeftStickX && whammy != PadWhammy::kLeftStickY,
        !bar_ && whammy != PadWhammy::kRightStickX && whammy != PadWhammy::kRightStickY};
    const auto push = [](int x, int y) { return std::max(std::abs(x), std::abs(y)); };
    const std::array<int, 2> pushed{push(pad.thumb_lx, pad.thumb_ly), push(pad.thumb_rx, pad.thumb_ry)};
    constexpr std::array<uint32_t, 2> kButtons{
        xbox::kDpadUp | xbox::kDpadDown | xbox::kDpadLeft | xbox::kDpadRight,
        xbox::kButtonA | xbox::kButtonB | xbox::kButtonX | xbox::kButtonY};
    constexpr uint32_t kStick = 1u << 16;  // past the buttons' bits
    constexpr std::array<uint8_t, 2> kFrets{1u << kLeftLaneFret, 1u << kRightLaneFret};

    // the lanes with a button newly pressed; another of a lane's that's held
    // counts, so two fingers can take turns on one lane
    std::array<bool, 2> pressed{};
    for (size_t i = 0; i < lanes_.size(); i++) {
        Lane& lane = lanes_[i];
        uint32_t held = pad.buttons & kButtons[i];
        if (stick[i] && pushed[i] >= (lane.held & kStick ? kStickUp : kStickDown)) held |= kStick;
        pressed[i] = playing_ && (held & ~lane.held) != 0;
        lane.held = held;
        if (!held) lane.dropped = false;
    }
    const auto shoulders =
        static_cast<uint16_t>(pad.buttons & (xbox::kLeftShoulder | xbox::kRightShoulder));
    if (playing_ && settings.change_parts) {
        const int newly = shoulders & ~shoulders_;
        part_steps_ += (newly & xbox::kRightShoulder ? 1 : 0) - (newly & xbox::kLeftShoulder ? 1 : 0);
    }
    shoulders_ = shoulders;
    playing_ = true;
    for (size_t i = 0; i < lanes_.size(); i++) {
        if (!pressed[i]) continue;
        lanes_[i].pressed_at = now;
        lanes_[i].dropped = false;
        Lane& other = lanes_[1 - i];
        if (other.held && !pressed[1 - i] &&
            (!other.pressed_at || now - *other.pressed_at > kChordWindow)) {
            other.dropped = true;
        }
    }

    if (pressed[0] || pressed[1]) {
        // a chord's other lane, tapped just before, joins the strum
        strumming_ = 0;
        for (size_t i = 0; i < lanes_.size(); i++) {
            if (lanes_[i].pressed_at && now - *lanes_[i].pressed_at <= kChordWindow) {
                strumming_ |= kFrets[i];
            }
        }
        strummed_at_ = now;
        strum_up_ = !strum_up_;
    }
    if (!strummed_at_ || now - *strummed_at_ >= kFretLinger) strumming_ = 0;
    if (strummed_at_ && now - *strummed_at_ >= kStrumHold) strummed_at_.reset();

    uint8_t frets = strumming_;
    for (size_t i = 0; i < lanes_.size(); i++) {
        if (lanes_[i].held && !lanes_[i].dropped) frets |= kFrets[i];
    }

    Gamepad360 out = pad;
    out.buttons &= static_cast<uint16_t>(~(kButtons[0] | kButtons[1]));
    for (const PadButton button : kGuitarFretButtons) Release(out, button);
    if (settings.change_parts) Release(out, PadButton::kRightBumper);
    if (stick[0]) {
        out.thumb_lx = out.thumb_ly = 0;
        Release(out, PadButton::kLeftStick);
    }
    if (stick[1]) {
        out.thumb_ry = 0;
        Release(out, PadButton::kRightStick);
    }
    if (!bar_ || whammy != PadWhammy::kRightStickX) out.thumb_rx = TakeWhammy(out, whammy);
    for (int f = 0; f < kFretCount; f++) {
        if (frets & (1u << f)) out.buttons |= Bit(kGuitarFretButtons[f]);
    }
    if (strummed_at_) out.buttons |= strum_up_ ? xbox::kDpadUp : xbox::kDpadDown;
    return out;
}

bool GamepadGuitar::Held(const Gamepad360& pad, PadButton button) const {
    return (pad.buttons & Bit(button)) != 0 || (down_ & Mask(button)) != 0;
}

Gamepad360 GamepadGuitar::Read(const Gamepad360& pad, const Settings& settings, bool playing,
                               Clock::time_point now) {
    if (!playing) {
        // all but what the right stick is, which pausing doesn't change
        const bool bar = bar_;
        // Start and Back were what they are in a song too
        const auto notes = static_cast<uint16_t>(~(xbox::kStart | xbox::kBack));
        const auto left_over = static_cast<uint16_t>((playing_ ? notes : left_over_) & pad.buttons);
        *this = {};
        bar_ = bar;
        left_over_ = left_over;
        Gamepad360 out = pad;
        out.buttons &= static_cast<uint16_t>(~left_over_);
        return out;
    }
    left_over_ = 0;
    if (settings.two_lanes) return ReadTwoLanes(pad, settings, now);
    uint32_t down = 0;
    for (const Analog& a : Analogs(pad)) {
        if (a.value >= (down_ & Mask(a.button) ? a.up : a.down)) down |= Mask(a.button);
    }
    down_ = down;
    uint8_t frets = 0;
    for (int f = 0; f < kFretCount; f++) {
        if (Held(pad, settings.frets[f])) frets |= static_cast<uint8_t>(1u << f);
    }
    const auto strums = [&](PadButton button) {
        return Held(pad, button) && std::ranges::find(settings.frets, button) == settings.frets.end();
    };
    const uint8_t pressed = playing_ ? static_cast<uint8_t>(frets & ~held_) : uint8_t{0};
    if (!playing_ && pad.thumb_rx <= kBarAtRest) bar_ = true;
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
    for (const PadButton button : kGuitarFretButtons) Release(out, button);
    for (const PadButton button : settings.frets) Release(out, button);
    for (const PadButton button :
         {PadButton::kDpadUp, PadButton::kDpadDown, settings.strum_up, settings.strum_down}) {
        Release(out, button);
    }
    if (!bar_ || settings.whammy != PadWhammy::kRightStickX) {
        out.thumb_rx = TakeWhammy(out, settings.whammy);
    }
    for (int f = 0; f < kFretCount; f++) {
        if ((frets | strumming_) & (1u << f)) out.buttons |= Bit(kGuitarFretButtons[f]);
    }
    if (strums(settings.strum_up)) out.buttons |= xbox::kDpadUp;
    if (strums(settings.strum_down)) out.buttons |= xbox::kDpadDown;
    if (strummed_at_) out.buttons |= strum_up_ ? xbox::kDpadUp : xbox::kDpadDown;
    return out;
}

}
