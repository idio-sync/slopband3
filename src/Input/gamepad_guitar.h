#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include "instruments.h"

// A gamepad (or the keyboard) played as a guitar, in a song: which of its
// buttons are the frets (gamepad_green to gamepad_orange), and a strum pressed
// for the player at each fret (gamepad_auto_strum). Outside a song, or with it
// paused, the pad is left as it is, so A still selects and B still goes back
// whatever they fret. Kept apart from the SDK so it can be unit tested;
// src/Hooks/input_lock.cpp feeds it the game's reads.

namespace band3::input {

// what a fret can be on: anything but Start (pause) and Back (overdrive)
enum class PadButton : uint8_t {
    kA, kB, kX, kY,
    kLeftBumper, kRightBumper, kLeftTrigger, kRightTrigger,
    kLeftStick, kRightStick,
    kDpadUp, kDpadDown, kDpadLeft, kDpadRight,
};

// the settings' names for them: "a", "lb", "rt", "dpad_up"...; nullopt for
// anything else
std::optional<PadButton> ParsePadButton(std::string_view name);

// the button each fret is on, green first
using FretButtons = std::array<PadButton, kFretCount>;
// where RB3 reads an Xbox 360 guitar's
inline constexpr FretButtons kGuitarFretButtons{PadButton::kA, PadButton::kB, PadButton::kY,
                                                PadButton::kX, PadButton::kLeftBumper};

class GamepadGuitar {
public:
    using Clock = std::chrono::steady_clock;

    // How long each strum is held, long enough for the game to see at 30 fps.
    // The next one is the other way, so it's a press of its own even if this
    // one is still down.
    static constexpr Clock::duration kStrumHold = std::chrono::milliseconds(40);
    // how long a fret let go before its strum stays down once strummed, so a
    // tap shorter than the strum's delay still frets the note
    static constexpr Clock::duration kFretLinger = std::chrono::milliseconds(34);
    // A trigger frets once pulled past the first, until it's back under the
    // second, so one resting at the edge doesn't strum over and over
    static constexpr uint8_t kTriggerDown = 64;
    static constexpr uint8_t kTriggerUp = 40;

    struct Settings {
        FretButtons frets = kGuitarFretButtons;
        bool auto_strum = false;
        // from a fret to its strum, for the rest of a chord's to come down in
        Clock::duration strum_delay = std::chrono::milliseconds(20);
    };

    // The guitar `pad` plays at `now`, for each read the game makes. A button
    // that frets does nothing else, and the frets' own buttons nothing unless
    // they fret; the rest are as they are. `playing`: a song is being played
    // (SongBeingPlayed); otherwise the pad comes back as it is. The frets held
    // as a song starts or resumes aren't strummed.
    Gamepad360 Read(const Gamepad360& pad, const Settings& settings, bool playing,
                    Clock::time_point now);

private:
    // the frets held, as bits (1 << Fret)
    uint8_t Frets(const Gamepad360& pad, const FretButtons& buttons);

    bool playing_ = false;
    bool left_trigger_ = false;
    bool right_trigger_ = false;
    uint8_t held_ = 0;
    // the frets a strum is for, pressed since `pressed_at_`
    uint8_t strumming_ = 0;
    std::optional<Clock::time_point> pressed_at_;
    std::optional<Clock::time_point> strummed_at_;
    bool strum_up_ = false;
};

}
