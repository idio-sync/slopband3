#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>
#include "instrument_kind.h"

// A touch screen played as an instrument (touch_controls): a finger on a lane
// of the highway plays that lane's note, as the note crosses the strikeline.
// There's nothing to strum: a guitar's strum comes with the finger. In the
// menus the screen's edges have the buttons a tap on a row doesn't cover.
//
// Where things are, and what the fingers down come to, kept apart from the SDK
// so it can be unit tested; src/Input/touch_driver.cpp hands it SDL's fingers
// and plugs what it plays into player 1's virtual instrument, and
// src/Input/touch_overlay.cpp draws it.

namespace band3::input::touch {

using Clock = std::chrono::steady_clock;

struct Point {
    float x = 0, y = 0;
    bool operator==(const Point&) const = default;
};
struct Box {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool Holds(Point p) const { return p.x >= x0 && p.x < x1 && p.y >= y0 && p.y < y1; }
    Point Centre() const { return {(x0 + x1) / 2, (y0 + y1) / 2}; }
};

// The highway ----------------------------------------------------------------
//
// One player's highway in the game's 1280x720 frame, whose middle and scale
// stay the window's whatever its shape (the picture gains venue at the sides).
// Its edges run straight to a point above the frame; measured from pictures of
// the game (docs/images/music-video.jpg, ultrawide.jpg), where the five
// targets at kStrikeY are 82.5 frame pixels apart.

inline constexpr float kFrameWidth = 1280.0f, kFrameHeight = 720.0f;
inline constexpr float kStrikeY = 597.0f;
inline constexpr float kVanishY = 102.0f;
inline constexpr float kStrikeHalfWidth = 206.0f;
// a finger on the highway plays from here down: above it the notes are too far
// away to be what's aimed at
inline constexpr float kTouchTop = 380.0f;
// the bar under the drums' targets, and below it, is the kick
inline constexpr float kKickTop = 640.0f;

// where the frame is in the window: its middle, and window pixels per frame pixel
struct Frame {
    Point centre;
    float scale = 1;
    Point ToFrame(Point window) const;
    Point ToWindow(Point frame) const;
};
Frame FrameIn(float window_w, float window_h);

// half the highway's width at height `y` of the frame
float HalfWidth(float y);

// kHighway: the lanes are the highway's own. kWide: the bottom of the window,
// split evenly across, for a small screen or two thumbs
enum class Layout { kHighway, kWide };

// a guitar's and keys' five, drums' four pads (red, yellow, blue, green)
int LaneCount(InstrumentKind kind);
// a drum kit's pedal, as a lane
inline constexpr int kKickLane = 4;

// the lane a finger at `window` plays, or -1 for none. The outer lanes reach
// past the highway's edges, as fingers miss outward.
int LaneAt(InstrumentKind kind, Layout layout, Point window, float window_w, float window_h);
// a lane's target in the window, corners clockwise from the top left
std::array<Point, 4> LaneTarget(InstrumentKind kind, Layout layout, int lane, float window_w,
                                float window_h);

// The buttons ----------------------------------------------------------------

enum class Button {
    kPause, kOverdrive,                               // in a song
    kBack, kUp, kDown, kStart, kX, kY, kInstrument,   // in the menus
    kSettings,                                        // in the menus: band3's pause menu
};
const char* ButtonLabel(Button button);

struct PlacedButton {
    Button button;
    Box box;
};
// The buttons shown, against the window's left and right edges: on a screen
// wider than 16:9 that's beside the game's own menus rather than over them.
std::vector<PlacedButton> Buttons(InstrumentKind kind, bool playing, float window_w,
                                  float window_h);
std::optional<Button> ButtonAt(InstrumentKind kind, bool playing, Point window, float window_w,
                               float window_h);

// The instrument kInstrument turns `kind` into: guitar, drums, keys, guitar
InstrumentKind NextKind(InstrumentKind kind);

// The fingers ----------------------------------------------------------------

class TouchPlay {
public:
    // A chord's fingers don't land together. The first strums, and those that
    // land this soon after join it without another strum: the game gives a
    // strummed chord's frets 60 ms to come down.
    static constexpr Clock::duration kChordWindow = std::chrono::milliseconds(30);
    // how long a strum is held; the next goes the other way, so it's a press
    // of its own however soon it comes (gamepad_guitar.h's kStrumHold)
    static constexpr Clock::duration kStrumHold = std::chrono::milliseconds(40);
    // a tap's fret stays down this long after its strum, past the game's 60 ms
    static constexpr Clock::duration kFretLinger = std::chrono::milliseconds(70);
    // a drum hit's length, and the gap before the same pad's next
    static constexpr Clock::duration kHitHold = std::chrono::milliseconds(30);
    static constexpr Clock::duration kHitGap = std::chrono::milliseconds(12);
    // a key's least press, for a tap shorter than the game's read
    static constexpr Clock::duration kKeyHold = std::chrono::milliseconds(40);
    // a menu button's press, which the menus look for once a frame
    static constexpr Clock::duration kButtonHold = std::chrono::milliseconds(80);
    // a finger dragged this far up or down (frame pixels) has the whammy bar
    // all the way in; the first kWhammyRest of it does nothing
    static constexpr float kWhammyTravel = 110.0f;
    static constexpr float kWhammyRest = 18.0f;

    // The window's size and which instrument and layout the fingers play from
    // here on. A change lets every finger go.
    void Set(InstrumentKind kind, Layout layout, float window_w, float window_h);
    // Whether a song is being played, where the lanes play; a change lets every
    // finger go, so one that chose a song doesn't play its first note.
    void SetPlaying(bool playing);

    // What a finger landed on: a lane, a button, or neither, which in the menus
    // is the game's to take
    struct Landed {
        int lane = -1;
        std::optional<Button> button;
    };
    Landed Down(uint64_t finger, Point window, Clock::time_point now);
    void Move(uint64_t finger, Point window);
    void Up(uint64_t finger, Clock::time_point now);
    // every finger let go, as when the window loses the touch
    void Clear();

    // a button pressed for a moment, as by Android's own Back
    void Press(Button button, Clock::time_point now);

    // adds what the fingers play at `now` to `in`
    void Apply(InstrumentInputs& in, Clock::time_point now);

    // lanes lit for the overlay, bit n for lane n: a finger is on them, or was
    // until just now
    uint32_t LitLanes(Clock::time_point now) const;

    InstrumentKind kind() const { return kind_; }
    Layout layout() const { return layout_; }
    bool playing() const { return playing_; }

private:
    struct Finger {
        int lane = -1;
        std::optional<Button> button;
        // the strum it came with (guitar)
        uint32_t strum = 0;
        float down_y = 0;
        float y = 0;
    };
    struct Hit {
        // hits waiting for the one before to end
        int queued = 0;
        Clock::time_point on_until{};
        Clock::time_point off_until{};
        bool on = false;
    };

    void ApplyGuitar(GuitarInputs& in, Clock::time_point now);
    void ApplyDrums(DrumInputs& in, Clock::time_point now);
    void ApplyKeys(KeysInputs& in, Clock::time_point now);
    void ApplyNav(NavInputs& nav, Clock::time_point now) const;
    bool Pressed(Button button, Clock::time_point now) const;

    InstrumentKind kind_ = InstrumentKind::kGuitar;
    Layout layout_ = Layout::kHighway;
    float window_w_ = kFrameWidth, window_h_ = kFrameHeight;
    bool playing_ = false;

    std::map<uint64_t, Finger> fingers_;

    // the latest strum: its number, when, its lanes (bits), which way
    uint32_t strum_ = 0;
    std::optional<Clock::time_point> strummed_at_;
    uint32_t strum_lanes_ = 0;
    bool strum_up_ = false;

    std::array<Hit, 5> hits_{};
    // keys: each is held at least until `until`, and up until `gap` when a
    // finger lands on one that's down already, so it's a press of its own
    struct Key {
        Clock::time_point until{};
        Clock::time_point gap{};
    };
    std::array<Key, 5> keys_{};
    // the overlay's light on each lane
    std::array<Clock::time_point, 5> lit_until_{};
    // each button's press lasts until here
    std::map<Button, Clock::time_point> pressed_until_;
};

}
