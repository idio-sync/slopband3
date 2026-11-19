// Checks Head to Head's gauge model (src/Hooks/head_to_head_gauge.h): Score
// Duel's lean (clamping, EVEN, before any notes), the head line's text, the
// layout in the 1280x720 frame, the frame and picture in the window, and the
// motion (glide, flash, pulse, and motion off).

#include <doctest/doctest.h>
#include <cmath>
#include "src/Hooks/head_to_head_gauge.h"

using namespace band3::head_to_head::gauge;

namespace {

Side Player(const char* name, double accuracy, int notes) {
    Side s;
    s.name = name;
    s.accuracy = accuracy;
    s.notes = notes;
    return s;
}

Snapshot Duel(double left, double right, int notes = 100) {
    Snapshot s;
    s.mode = Mode::kDuel;
    s.sides[kLeft] = Player("User", left, notes);
    s.sides[kRight] = Player("Player 2", right, notes);
    Finish(s);
    return s;
}

Snapshot Tug(double lean, int turn, int turns, int playing, uint32_t over, uint32_t song = 1) {
    Snapshot s;
    s.mode = Mode::kTug;
    s.lean = lean;
    s.turn = turn;
    s.turns = turns;
    s.playing = playing;
    s.turns_over = over;
    s.song = song;
    s.sides[kLeft] = Player("User", 0, 0);
    s.sides[kRight] = Player("Player 2", 0, 0);
    Finish(s);
    return s;
}

}  // namespace

TEST_CASE("Score Duel leans toward the better accuracy, a 10-point lead pinning it") {
    CHECK(Duel(97.6, 95.2).lean == doctest::Approx(-0.24));
    CHECK(Duel(96.1, 98.8).lean == doctest::Approx(0.27));
    CHECK(Duel(100.0, 90.0).lean == doctest::Approx(-1.0));
    CHECK(Duel(100.0, 42.9).lean == doctest::Approx(-1.0));  // clamped
    CHECK(Duel(42.9, 100.0).lean == doctest::Approx(1.0));
    const Snapshot s = Duel(96.1, 98.8);
    CHECK(s.sides[kRight].leads);
    CHECK_FALSE(s.sides[kLeft].leads);
}

TEST_CASE("Score Duel is EVEN level to the tenth, or before both have notes") {
    // 93.44 and 93.36 both read 93.4%
    Snapshot s = Duel(93.44, 93.36);
    CHECK(s.lean == 0.0);
    CHECK(s.sub == "EVEN");
    CHECK_FALSE(s.sides[kLeft].leads);
    CHECK_FALSE(s.sides[kRight].leads);
    // nothing judged yet, or only one side
    s = Duel(0, 0, 0);
    CHECK(s.lean == 0.0);
    CHECK(s.sub == "EVEN");
    s.sides[kLeft] = Player("User", 100.0, 3);
    Finish(s);
    CHECK(s.lean == 0.0);
    CHECK(s.sub == "EVEN");
    s.sides[kRight] = Player("Player 2", 50.0, 2);
    Finish(s);
    CHECK(s.lean == doctest::Approx(-1.0));
}

TEST_CASE("the head line names the mode and who's ahead") {
    Snapshot s = Duel(96.1, 98.8);
    CHECK(s.title == "SCORE DUEL");
    CHECK(s.sub == "PLAYER 2 +2.7%");
    s = Duel(97.6, 95.2);
    CHECK(s.sub == "USER +2.4%");
    // the lead past the pin still says how much
    s = Duel(100.0, 42.9);
    CHECK(s.sub == "USER +57.1%");

    s = Tug(0, 1, 13, kLeft, 0);
    CHECK(s.title == "TUG OF WAR");
    CHECK(s.sub == "TURN 1 / 13");
    s = Tug(0.46, 7, 13, kLeft, 6);
    CHECK(s.sub == "TURN 7 / 13");
    // before the first turn starts, the first; no turns, no count
    CHECK(Tug(0, 0, 13, -1, 0).sub == "TURN 1 / 13");
    CHECK(Tug(0, 0, 0, -1, 0).sub == "");
    CHECK(ModeName(Mode::kTug) == std::string("tug_of_war"));
    CHECK(Upper("Player 2x") == "PLAYER 2X");
    CHECK(Upper("\xC3\xBC") == "\xC3\xBC");  // only ASCII letters change
}

TEST_CASE("Tug of War's lean comes as given, the playing side marked") {
    Snapshot s = Tug(-0.25, 3, 13, kRight, 2);
    CHECK(s.lean == -0.25);
    CHECK(s.sides[kLeft].leads);
    CHECK(s.sides[kRight].playing);
    CHECK_FALSE(s.sides[kLeft].playing);
    s = Tug(1.7, 3, 13, kLeft, 2);  // past an end, drawn at it
    CHECK(s.lean == 1.0);
    CHECK(Leader(0.0) == -1);
    CHECK(Leader(1e-12) == -1);
}

TEST_CASE("the screens a song is played on") {
    CHECK(SongScreen("game_screen"));
    CHECK(SongScreen("practice_game_screen"));
    CHECK_FALSE(SongScreen("coop_endgame_screen"));
    CHECK_FALSE(SongScreen("game_restart_screen"));
    CHECK_FALSE(SongScreen("mydta_start_in_game_screen"));
    CHECK_FALSE(SongScreen("song_select_screen"));
    CHECK_FALSE(SongScreen(""));
}

TEST_CASE("the layout: 21% of the frame wide, the tube on the rope's centre") {
    const Layout l = GaugeLayout();
    CHECK(kUnit == 12.8f);
    CHECK(l.gauge.W() == doctest::Approx(21 * 12.8));
    CHECK(l.gauge.Cx() == doctest::Approx(0));
    // the tube 1.45% tall, centred on (0, 0), inside the gauge's padding
    CHECK(l.tube.H() == doctest::Approx(1.45 * 12.8));
    CHECK(l.tube.Cx() == doctest::Approx(0));
    CHECK(l.tube.Cy() == doctest::Approx(0));
    CHECK(l.tube.W() == doctest::Approx(19.2 * 12.8));
    CHECK(l.tube_radius <= l.tube.H() / 2);
    CHECK(l.glass.x0 == doctest::Approx(l.tube.x0 + 0.2 * 12.8));
    CHECK(l.glass_radius <= l.glass.H() / 2);
    // the head line above, the ends below, nothing overlapping
    CHECK(l.head.y1 <= l.tube.y0);
    CHECK(l.ends.y0 >= l.tube.y1);
    CHECK(l.head.y0 == doctest::Approx(l.gauge.y0));
    CHECK(l.ends.y1 == doctest::Approx(l.gauge.y1));
    CHECK(l.title_px == doctest::Approx(0.95 * 12.8));
    CHECK(l.sub_px == doctest::Approx(0.78 * 12.8));
    // the centre tick sticks out of the tube
    CHECK(l.notch.y0 < l.tube.y0);
    CHECK(l.notch.y1 > l.tube.y1);
    CHECK(l.notch.Cx() == doctest::Approx(0));
    // steps evenly across the glass
    CHECK(l.steps.front() > l.glass.x0);
    CHECK(l.steps.back() < l.glass.x1);
    CHECK(l.steps[1] - l.steps[0] == doctest::Approx(l.steps[11] - l.steps[10]));
    // the needle 2.1% across, within ±45% of the tube's width
    CHECK(l.needle_d == doctest::Approx(2.1 * 12.8));
    CHECK(NeedleX(l, 0) == doctest::Approx(0));
    CHECK(NeedleX(l, 1) == doctest::Approx(0.45 * l.tube.W()));
    CHECK(NeedleX(l, -1) == doctest::Approx(-0.45 * l.tube.W()));
    CHECK(NeedleX(l, 3) == NeedleX(l, 1));
    // its centre stays in the glass
    CHECK(NeedleX(l, 1) < l.glass.x1);
    CHECK(NeedleX(l, -1) > l.glass.x0);
}

TEST_CASE("the fill runs from the centre to the needle") {
    const Layout l = GaugeLayout();
    Rect f = FillRect(l, 0);
    CHECK(f.W() == doctest::Approx(0));
    f = FillRect(l, 0.5);
    CHECK(f.x0 == doctest::Approx(0));
    CHECK(f.x1 == doctest::Approx(NeedleX(l, 0.5)));
    CHECK(f.y0 == l.glass.y0);
    f = FillRect(l, -1);
    CHECK(f.x1 == doctest::Approx(0));
    CHECK(f.x0 == doctest::Approx(NeedleX(l, -1)));
}

TEST_CASE("the ends: each gem at its outer end, long names shrunk") {
    const Layout l = GaugeLayout();
    const Rect left = EndGem(l, kLeft), right = EndGem(l, kRight);
    CHECK(left.x0 == doctest::Approx(l.ends.x0));
    CHECK(right.x1 == doctest::Approx(l.ends.x1));
    CHECK(left.W() == doctest::Approx(1.5 * 12.8));
    CHECK(left.H() == doctest::Approx(0.72 * 12.8));
    CHECK(left.Cy() == doctest::Approx(l.ends.Cy()));
    CHECK(NameScale(l, 60, 80) == 1.0f);
    // the lettering's room: the row less the gems and their gaps
    const float room = l.ends.W() - kEndsGap - 2 * (1.5f + 0.45f) * 12.8f;
    CHECK(NameRoom(l) == doctest::Approx(room));
    CHECK(NameScale(l, room * 0.6f, room * 0.6f) == doctest::Approx(1 / 1.2));
    CHECK(NameScale(l, room * 2, room * 2) == kMinNameScale);
}

TEST_CASE("the readout gems sit outside each readout") {
    const Rect readout{100, 600, 180, 640};
    const Rect left = ReadoutGem(readout, kLeft, 1.5f);
    const Rect right = ReadoutGem(readout, kRight, 1.5f);
    CHECK(left.x1 == doctest::Approx(100 - 0.45 * 12.8 * 1.5));
    CHECK(right.x0 == doctest::Approx(180 + 0.45 * 12.8 * 1.5));
    CHECK(left.W() == doctest::Approx(0.9 * 1.5 * 12.8 * 1.5));
    CHECK(left.Cy() == doctest::Approx(620));
}

TEST_CASE("the picture and the frame in the window") {
    // 16:9 and letterboxed 21:9
    Picture p = PictureInWindow(1920, 1080, false, true);
    CHECK(p.w == 1920);
    CHECK(FrameScale(p, {}) == doctest::Approx(1.5));
    p = PictureInWindow(2560, 1080, false, true);
    CHECK(p.x == doctest::Approx(320));
    CHECK(p.w == doctest::Approx(1920));
    // stretched
    p = PictureInWindow(2560, 1080, false, false);
    CHECK(p.w == 2560);
    // filled 21:9: the whole window, the HUD at the height's size
    p = PictureInWindow(2560, 1080, true, true);
    CHECK(p.x == 0);
    CHECK(p.w == 2560);
    CHECK(FrameScale(p, {}) == doctest::Approx(1.5));
    // filled 16:10: the HUD at the width's
    p = PictureInWindow(1920, 1200, true, true);
    CHECK(p.h == 1200);
    CHECK(FrameScale(p, {}) == doctest::Approx(1.5));
    // a 4:3 window: the middle of a 16:9 picture as tall as the window
    p = PictureInWindow(1440, 1080, true, true);
    CHECK(p.w == doctest::Approx(1920));
    CHECK(p.x == doctest::Approx(-240));
    CHECK(FrameScale(p, {}) == doctest::Approx(1.5));
    // ...whose tracks the relayout moves and scales
    const Move move{0.8f, 0.1f, 0.05f};
    CHECK(FrameScale(p, move) == doctest::Approx(1.2));
    const Point at = ToWindow(p, move, {0.5f, 0.5f});
    CHECK(at.x == doctest::Approx(-240 + (0.8 * 0.5 + 0.1) * 1920));
    CHECK(at.y == doctest::Approx((0.8 * 0.5 + 0.05) * 1080));
    // no window
    CHECK(PictureInWindow(0, 0, true, true).w == 0);
}

TEST_CASE("the overshoot curve") {
    CHECK(Overshoot(0) == 0.0);
    CHECK(Overshoot(1) == 1.0);
    double peak = 0;
    for (int i = 0; i <= 100; i++) peak = std::max(peak, Overshoot(i / 100.0));
    CHECK(peak > 1.02);
    CHECK(peak < 1.15);
    CHECK(Overshoot(0.5) > 0.9);
}

TEST_CASE("the needle glides over 0.75 s, overshooting, and settles") {
    const Layout l = GaugeLayout();
    Motion m;
    // placed where it belongs at first, no glide
    CHECK(m.Update(Duel(90, 90), 10.0, true, l).lean == 0.0);
    const Snapshot lean = Duel(90, 95);  // 0.5 toward the right
    CHECK(m.Update(lean, 11.0, true, l).lean == doctest::Approx(0.0));
    const double mid = m.Update(lean, 11.0 + kGlide / 2, true, l).lean;
    CHECK(mid > 0.25);
    CHECK(mid < 0.6);
    double peak = 0;
    for (int i = 0; i <= 75; i++) peak = std::max(peak, m.Update(lean, 11.0 + i / 100.0, true, l).lean);
    CHECK(peak > 0.5);
    CHECK(m.Update(lean, 11.0 + kGlide, true, l).lean == doctest::Approx(0.5));
    CHECK(m.Update(lean, 20.0, true, l).lean == doctest::Approx(0.5));
    // a new place mid-glide glides on from where it is
    const Snapshot back = Duel(95, 90);
    m.Update(back, 30.0, true, l);
    const double from = m.Update(back, 30.0, true, l).lean;
    CHECK(from == doctest::Approx(0.5));
    CHECK(m.Update(back, 30.2, true, l).lean < 0.5);
    // the overshoot never takes it past an end
    Motion end;
    end.Update(Duel(90, 90), 0.0, true, l);
    for (int i = 0; i <= 75; i++) CHECK(end.Update(Duel(80, 100), 1.0 + i / 100.0, true, l).lean <= 1.0);
}

TEST_CASE("a turn's end that moved the meter flashes for 0.8 s") {
    const Layout l = GaugeLayout();
    Motion m;
    m.Update(Tug(0, 1, 13, kLeft, 0), 0.0, true, l);
    // the first turn over: nothing to compare it with, the meter stays
    Drawn d = m.Update(Tug(0, 2, 13, kRight, 1), 5.0, true, l);
    CHECK_FALSE(d.flash);
    // the second over, the meter moved
    d = m.Update(Tug(-0.25, 3, 13, kLeft, 2), 10.0, true, l);
    CHECK(d.flash);
    CHECK(d.flash_lean == doctest::Approx(-0.25));
    CHECK(d.flash_alpha == doctest::Approx(1.0));
    CHECK(d.flash_rx == doctest::Approx(l.flash_r0[0]));
    d = m.Update(Tug(-0.25, 3, 13, kLeft, 2), 10.4, true, l);
    CHECK(d.flash);
    CHECK(d.flash_alpha < 0.5);
    CHECK(d.flash_rx > l.flash_r0[0]);
    CHECK(d.flash_rx < l.flash_r1[0]);
    CHECK_FALSE(m.Update(Tug(-0.25, 3, 13, kLeft, 2), 10.0 + kFlash, true, l).flash);
    // a turn over that left the meter where it was: none
    CHECK_FALSE(m.Update(Tug(-0.25, 4, 13, kRight, 3), 15.0, true, l).flash);
    // the song started over: placed afresh, no flash
    d = m.Update(Tug(0, 1, 13, kLeft, 0, 2), 20.0, true, l);
    CHECK_FALSE(d.flash);
    CHECK(d.lean == 0.0);
}

TEST_CASE("the playing side's gem pulses every 1.1 s and PLAYING blinks") {
    const Layout l = GaugeLayout();
    Motion m;
    const Snapshot s = Tug(0, 1, 13, kLeft, 0);
    Drawn d = m.Update(s, 0.0, true, l);
    CHECK(d.glow == doctest::Approx(0.0));
    CHECK(d.playing_alpha == doctest::Approx(1.0));
    d = m.Update(s, kPulse / 2, true, l);
    CHECK(d.glow == doctest::Approx(1.0));
    CHECK(d.playing_alpha == doctest::Approx(0.4));
    d = m.Update(s, kPulse, true, l);
    CHECK(d.glow == doctest::Approx(0.0).epsilon(1e-6));
    // nobody playing (a duel): no glow
    CHECK(m.Update(Duel(90, 90), 3.0, true, l).glow == 0.0f);
}

TEST_CASE("with motion off the needle jumps, nothing flashes, the gem is lit steadily") {
    const Layout l = GaugeLayout();
    Motion m;
    m.Update(Tug(0, 1, 13, kLeft, 0), 0.0, false, l);
    m.Update(Tug(0, 2, 13, kRight, 1), 5.0, false, l);
    Drawn d = m.Update(Tug(-0.25, 3, 13, kLeft, 2), 10.0, false, l);
    CHECK(d.lean == doctest::Approx(-0.25));
    CHECK_FALSE(d.flash);
    CHECK(d.glow == 1.0f);
    CHECK(d.playing_alpha == 1.0f);
    d = m.Update(Tug(-0.25, 3, 13, kLeft, 2), 10.55, false, l);
    CHECK(d.glow == 1.0f);
    // turned off mid-glide: where it's going, at once
    Motion g;
    g.Update(Duel(90, 90), 0.0, true, l);
    g.Update(Duel(90, 95), 1.0, true, l);
    CHECK(g.Update(Duel(90, 95), 1.1, false, l).lean == doctest::Approx(0.5));
}

TEST_CASE("the feed hands over a copy") {
    Feed feed;
    Snapshot s = Duel(97.6, 95.2);
    s.show = true;
    feed.Set(s);
    const Snapshot got = feed.Get();
    CHECK(got.show);
    CHECK(got.sub == "USER +2.4%");
    CHECK(got.sides[kRight].name == "Player 2");
}
