#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include "instruments.h"

// A gamepad (or the keyboard) played as a guitar, in a song: which of its
// buttons are the frets (gamepad_green to gamepad_orange) and the strum bar
// (gamepad_strum_up, gamepad_strum_down), which stick or trigger is the whammy
// bar (gamepad_whammy), and a strum pressed for the player at each fret
// (gamepad_auto_strum), or a two-lane chart's lanes (gamepad_two_lanes).
// Outside a song, or with it paused, the pad is left as it is, so A still
// selects and B still goes back whatever they fret. Kept apart from the SDK so
// it can be unit tested; src/Hooks/input_lock.cpp feeds it the game's reads.

namespace band3::input {

// what a fret or a strum can be on: anything but Start (pause) and Back
// (overdrive). The sticks' directions are for strums.
enum class PadButton : uint8_t {
    kA, kB, kX, kY,
    kLeftBumper, kRightBumper, kLeftTrigger, kRightTrigger,
    kLeftStick, kRightStick,
    kDpadUp, kDpadDown, kDpadLeft, kDpadRight,
    kLeftStickUp, kLeftStickDown, kRightStickUp, kRightStickDown,
};

// the settings' names for them: "a", "lb", "rt", "dpad_up", "rs_down"...;
// nullopt for anything else
std::optional<PadButton> ParsePadButton(std::string_view name);

// what the whammy bar can be on: a stick pushed either way along one of its
// axes, or a trigger
enum class PadWhammy : uint8_t {
    kNone,
    kLeftStickX, kLeftStickY, kRightStickX, kRightStickY,
    kLeftTrigger, kRightTrigger,
};

// "none", "ls_x", "ls_y", "rs_x", "rs_y", "lt", "rt"; nullopt for anything else
std::optional<PadWhammy> ParsePadWhammy(std::string_view name);

// the button each fret is on, green first
using FretButtons = std::array<PadButton, kFretCount>;
// where RB3 reads an Xbox 360 guitar's
inline constexpr FretButtons kGuitarFretButtons{PadButton::kA, PadButton::kB, PadButton::kY,
                                                PadButton::kX, PadButton::kLeftBumper};

// the frets the two lanes of a two-lane chart are on (src/Hooks/two_lane_model.h),
// green 0: red and blue
inline constexpr int kLeftLaneFret = 1;
inline constexpr int kRightLaneFret = 3;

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
    // and a stick's direction the same, out of 32767
    static constexpr int kStickDown = 16000;
    static constexpr int kStickUp = 10000;
    // how far a stick or a trigger moves before the whammy bar does, so one at
    // rest leaves it released
    static constexpr int kWhammyStickRest = 6000;
    static constexpr int kWhammyTriggerRest = 16;
    // A guitar's bar rests at the right stick's far left, where a gamepad's
    // stick rests in the middle. A right stick this far left as a song starts
    // or resumes is one: a guitar that doesn't say it's one.
    static constexpr int kBarAtRest = -32000;
    // On two lanes, how far apart the two thumbs of a chord may land. A lane
    // held longer than this is let go as the other is pressed, as RB3 takes the
    // highest fret held for a single note's.
    static constexpr Clock::duration kChordWindow = std::chrono::milliseconds(40);

    struct Settings {
        FretButtons frets = kGuitarFretButtons;
        // a button that frets as well only frets
        PadButton strum_up = PadButton::kDpadUp;
        PadButton strum_down = PadButton::kDpadDown;
        // a direction or a trigger that frets or strums as well doesn't whammy
        PadWhammy whammy = PadWhammy::kRightStickX;
        bool auto_strum = false;
        // from a fret to its strum. RB3 waits 60 ms after a strum for its frets
        // itself, and judges a note late half way to the next, so a delay only
        // costs fast notes their time.
        Clock::duration strum_delay{};
        // The player's chart is on two lanes: the d-pad and the left stick, any
        // way, are the left one, and A, B, X, Y and the right stick the right
        // one, each press strummed at once. The whammy bar's stick, if it's on
        // one, isn't a lane's. The frets, strums and auto strum above don't
        // count.
        bool two_lanes = false;
        // And the player is playing Blitz: LB and RB change parts (TakePartSteps)
        bool change_parts = false;
    };

    // The guitar `pad` plays at `now`, for each read the game makes. A button
    // that frets, strums or whammies does nothing else, and the guitar's own
    // for them nothing unless they're chosen; the rest are as they are.
    // `playing`: a song is being played (SongBeingPlayed); otherwise the pad
    // comes back as it is, but for the buttons held as the song paused or ended:
    // they were notes, and are let go until pressed again, so a menu doesn't take
    // them. The frets held as a song starts or resumes aren't strummed.
    Gamepad360 Read(const Gamepad360& pad, const Settings& settings, bool playing,
                    Clock::time_point now);

    // the parts to go along by since last asked, LB one left and RB one right
    // for each press, with change_parts
    int TakePartSteps() { return std::exchange(part_steps_, 0); }

private:
    Gamepad360 ReadTwoLanes(const Gamepad360& pad, const Settings& settings, Clock::time_point now);
    // whether `button` is held, by `down_` for a trigger or a stick
    bool Held(const Gamepad360& pad, PadButton button) const;

    bool playing_ = false;
    // the buttons held since the song paused or ended
    uint16_t left_over_ = 0;
    // the right stick is a guitar's bar (kBarAtRest), until the player's pad goes
    bool bar_ = false;
    // the triggers and stick directions held, as bits (1 << PadButton)
    uint32_t down_ = 0;
    uint8_t held_ = 0;
    // the frets a strum is for, pressed since `pressed_at_`
    uint8_t strumming_ = 0;
    std::optional<Clock::time_point> pressed_at_;
    std::optional<Clock::time_point> strummed_at_;
    bool strum_up_ = false;
    // on two lanes, left and right: the buttons held, when the last was
    // pressed, and whether it's let go for the other lane though still held
    struct Lane {
        uint32_t held = 0;
        std::optional<Clock::time_point> pressed_at;
        bool dropped = false;
    };
    std::array<Lane, 2> lanes_;
    uint16_t shoulders_ = 0;  // LB and RB as last read, for change_parts
    int part_steps_ = 0;
};

}
