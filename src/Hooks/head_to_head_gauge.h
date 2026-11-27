#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

// Head to Head's gauge (docs/superpowers/specs/2026-11-19-head-to-head-gauge-design.md),
// apart from ImGui and the game so the unit tests reach it: what the game
// thread hands the UI thread (Snapshot, through TheFeed), Score Duel's lean
// and the head line's text, where the pieces go in the game's 1280x720 frame
// around the rope's centre (GaugeLayout), where that frame and the game's
// picture lie in the window (PictureInWindow, ToWindow, FrameScale), and the
// motion (Motion). src/Hooks/head_to_head.cpp fills the snapshot; the drawing
// is the UI thread's.
//
// Left and right are as the highways appear on screen: the left player is the
// first in band slot order (blue), the right the second (orange).

namespace band3::head_to_head::gauge {

enum class Mode { kNone, kDuel, kTug };

inline constexpr int kLeft = 0, kRight = 1;

// a point and a box on the game's picture, 0..1 across and down (as the
// game's camera put it there: mouse_hover.h's Project)
struct Uv {
    float u = 0, v = 0;
};
struct UvBox {
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    Uv Centre() const { return {(u0 + u1) / 2, (v0 + v1) / 2}; }
};

// one end of the gauge
struct Side {
    std::string name;      // as the results name them: the profile's, else Player 1 / 2
    int slot = 0;          // the band's slot, 1-4
    double accuracy = 0;   // notes hit so far, 0-100
    int notes = 0;         // notes judged so far (hit and missed)
    bool leads = false;    // the lean is toward this side
    bool playing = false;  // Tug of War: it's their turn
    // the player's readout (accuracy over score) as last drawn, for the gem
    // beside it; readout false until it's been seen drawn
    bool readout = false;
    UvBox readout_box;
};

// What the game thread hands the UI thread, about every frame. `show` false
// hides the gauge whatever else it says: not a head-to-head song, the song
// over (its results up), the song paused (RB3's pause menu or band3's), a
// screen other than the song's own over it, or the rope's place not drawn
// (no highways up). band3's own screens (launcher, settings, pause) hide it
// on the UI side.
struct Snapshot {
    bool show = false;
    // why it's hidden, for the harness: no_song (none, or not head to head),
    // starting (no figures yet), song_over, paused, screen, no_anchor,
    // no_players; "" while shown
    std::string hidden;
    Mode mode = Mode::kNone;
    // counts up as each song starts or starts over: a new count starts the
    // motion afresh (the needle placed, no glide or flash)
    uint32_t song = 0;
    // the needle: -1 all the way to the left player's end, 1 the right's
    double lean = 0;
    // Tug of War: the turn being played (from 1), of `turns`; 0 0 in a duel
    int turn = 0, turns = 0;
    // whose turn: kLeft, kRight, or -1 (a duel, or before the turns)
    int playing = -1;
    // turns over so far (Tug of War); one more, with the lean moved by it,
    // flashes at the needle
    uint32_t turns_over = 0;
    std::array<Side, 2> sides;
    // the rope's centre on the picture, as the game last drew its place
    // (head_to_head.cpp's anchor label); anchored false until it's been seen
    bool anchored = false;
    Uv anchor;
    // the head line: the title (white, left) and the gold text (right)
    std::string title, sub;
};

// the snapshot's mode as the harness names it: score_duel, tug_of_war, none
const char* ModeName(Mode mode);

// accuracy as a readout shows it, to a tenth of a percent
double Tenths(double accuracy);

// Score Duel's lean, toward the better accuracy: (left - right) / 10 points
// (a 10-point lead pins it to that end), negative toward the left, from the
// accuracies as the readouts show them. Level to the tenth, or either player
// with no notes judged yet: 0 (EVEN).
inline constexpr double kDuelFullLead = 10.0;
double DuelLean(const Side& left, const Side& right);

// the side the lean is toward (kLeft, kRight), or -1 for the centre
inline constexpr double kCentre = 1e-9;
int Leader(double lean);

// ASCII letters in capitals, the HUD's lettering ("Player 2" to "PLAYER 2")
std::string Upper(std::string_view text);

// The head line: TUG OF WAR, TURN n / N; SCORE DUEL, <LEADER> +x.x% or EVEN
std::string TitleText(Mode mode);
std::string SubText(const Snapshot& s);

// Fills what follows from the rest: in a duel the lean (DuelLean), and in
// either mode each side's `leads`, the title and the gold text
void Finish(Snapshot& s);

// The hand-off: the game thread sets, the UI thread gets a copy. Any thread.
class Feed {
public:
    void Set(const Snapshot& s);
    Snapshot Get() const;

private:
    mutable std::mutex mutex_;
    Snapshot snapshot_;
};
Feed& TheFeed();

// The lettering's font is read on a thread of its own, which has the game
// thread read the file (head_to_head_gauge_dialog.cpp): asked for when a Head
// to Head mode is picked, in the menus, rather than the first time the gauge
// shows, as the song's highways come up. Any thread.
void WantLettering();
bool LetteringWanted();

// The layout ---------------------------------------------------------------------
//
// In the game's 1280x720 frame (song_pick_qr_model.h's): sizes from the
// design's mockup, in percent of the frame's width (kUnit frame pixels each),
// placed around the rope's centre, (0, 0), x right and y down. The tube is
// centred on the rope's centre, the head line above it where the rope's
// title was, the ends below.

inline constexpr float kFrameWidth = 1280.0f, kFrameHeight = 720.0f;
inline constexpr float kUnit = kFrameWidth / 100.0f;  // 1% of the frame's width

struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float W() const { return x1 - x0; }
    float H() const { return y1 - y0; }
    float Cx() const { return (x0 + x1) / 2; }
    float Cy() const { return (y0 + y1) / 2; }
};

// the faint step lines in the glass
inline constexpr int kSteps = 12;

struct Layout {
    Rect gauge;  // all of it, 21% wide
    // the head line's row: the title's left edge at x0, the gold text's right
    // edge at x1, both centred down the row, at these heights (em)
    Rect head;
    float title_px = 0, sub_px = 0;
    // the tube: a chrome bezel (`bezel` thick) around the glass
    Rect tube;
    float tube_radius = 0, bezel = 0;
    Rect glass;
    float glass_radius = 0;
    std::array<float, kSteps> steps{};  // each step line's x
    Rect notch;                         // the chrome tick at the centre
    // the needle: a chrome ring `ring` thick with a gold rim `rim` outside it,
    // around the glass; its centre reaches `travel` either side of 0
    float needle_d = 0, ring = 0, rim = 0, travel = 0;
    // the ends' row: each gem (gem_w x gem_h, rounded gem_radius, a chrome rim
    // gem_rim thick) at its outer end, `gap` from the name; PLAYING `gap`
    // beyond the name, toward the middle
    Rect ends;
    float name_px = 0, playing_px = 0;
    float gem_w = 0, gem_h = 0, gem_radius = 0, gem_rim = 0, gap = 0;
    // the flash at a turn's end: an ellipse in a box `flash_h` tall around the
    // tube, from radii flash_r0 to flash_r1 (x, y) as it fades
    float flash_h = 0;
    float flash_r0[2] = {}, flash_r1[2] = {};
};
Layout GaugeLayout();

// where the needle's centre is across the tube for a lean (clamped to -1..1)
float NeedleX(const Layout& l, double lean);
// the fill: from the centre to the needle, within the glass
Rect FillRect(const Layout& l, double lean);
// each end's gem in the ends row
Rect EndGem(const Layout& l, int side);
// The names' size: 1, or smaller so the two ends leave `kEndsGap` between
// them; no smaller than kMinNameScale (past that a name is cut instead).
// `left_w` and `right_w` are each end's lettering at full size (the name, and
// any gap and PLAYING beside it); the gems and the gaps by them keep their size.
inline constexpr float kEndsGap = 1.0f * kUnit;
inline constexpr float kMinNameScale = 0.6f;
float NameScale(const Layout& l, float left_w, float right_w);
// the room the two ends' lettering has: the ends' row less both gems, their
// gaps and kEndsGap
float NameRoom(const Layout& l);

// The readout gems: a gem of each player's colour beside their readout, 90%
// of an end's gem, `gap` outside its text (left of the left one, right of the
// right one), centred down it. In window pixels: `readout` the readout's text
// on the window, `scale` FrameScale's.
Rect ReadoutGem(const Rect& readout, int side, float scale);

// Where it all goes in the window ---------------------------------------------

// where the game's picture (u, v 0..1) lies in the window, in its pixels
struct Picture {
    float x = 0, y = 0, w = 0, h = 0;
};

// The picture in a `window_w` x `window_h` window. `fill`: the native renderer
// fills the window (native_fill_window), the cameras at its shape (wider:
// more at the sides; taller: more above and below), except a 4:3 window
// (aspect_model.h's RelaidWindow), which shows the middle of a 16:9 picture
// at the window's height. Else `letterbox`: the largest centred 16:9 (the
// SDK's present_letterbox), or the whole window, stretched.
Picture PictureInWindow(uint32_t window_w, uint32_t window_h, bool fill, bool letterbox);

// A 4:3 window's relayout moves the tracks (and the rope's place with them)
// in the picture: u' = k u + du, v' = k v + dv (crt_layout.h's GroupMove for
// the tracks; native_view.h's WindowTracksMove). None elsewhere.
struct Move {
    float k = 1, du = 0, dv = 0;
};

struct Point {
    float x = 0, y = 0;
};
// a point on the picture (the rope's centre, a readout's corner) in the window
Point ToWindow(const Picture& picture, const Move& move, const Uv& at);
// window pixels per frame pixel: the HUD keeps 16:9's size in the middle of a
// wider or taller picture, and a relaid window's tracks are scaled by k
float FrameScale(const Picture& picture, const Move& move);

// The motion ------------------------------------------------------------------
//
// The needle and fill glide to a new place over kGlide with an overshoot, the
// mockup's cubic-bezier(.34, 1.35, .64, 1); a turn's end that moved the meter
// flashes at its new place for kFlash; the playing side's gem glows in pulses
// and its PLAYING blinks, every kPulse. With motion off (Windows' animations,
// ui::MotionOn) the needle jumps, nothing flashes, and the gem is lit
// steadily. Times in seconds, from any clock that only goes forwards.

inline constexpr double kGlide = 0.75, kFlash = 0.8, kPulse = 1.1;

// the overshoot curve at progress x (0..1): 0 at 0, 1 at 1, past 1 between
double Overshoot(double x);

struct Drawn {
    double lean = 0;        // the needle and fill now, -1..1
    bool flash = false;     // a flash is fading
    double flash_lean = 0;  // where it is
    float flash_t = 0;      // how far it's faded, 0..1
    // the radii of its ellipse now (Layout's flash_r0 to flash_r1, ease-out)
    // and its opacity
    float flash_rx = 0, flash_ry = 0, flash_alpha = 0;
    float glow = 0;           // the playing side's gem's glow, 0..1
    float playing_alpha = 1;  // PLAYING's opacity
};

class Motion {
public:
    // what to draw at `now` for the snapshot `s`
    Drawn Update(const Snapshot& s, double now, bool motion, const Layout& layout);

private:
    double At(double now) const;

    bool placed_ = false;
    uint32_t song_ = 0;
    double from_ = 0, to_ = 0, start_ = -1e9;
    uint32_t turns_over_ = 0;
    double lean_at_turn_ = 0;
    double flash_start_ = -1e9, flash_lean_ = 0;
};

}  // namespace band3::head_to_head::gauge
