#pragma once

// The menus' motion, two small pieces, each showing a change that has already
// happened and never holding up the next press: the selection bar glides to
// the item just picked, and a value's arrow nudges out the way it was
// pressed. Both stay still when Windows' "Show animations in Windows" is off.
// Times are in seconds, from any clock that only goes forwards.

namespace band3::launcher::ui {

// a rectangle on screen: its top-left and bottom-right
struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool Empty() const { return x0 >= x1 || y0 >= y1; }
    bool operator==(const Rect&) const = default;
};

// whether the menus move: Windows' animations setting, looked at once a second
bool MotionOn(double now);
// for the tests, which mustn't depend on the machine's setting (and the
// harness's `motion`); FollowSystemMotion goes back to the machine's
void SetMotionForTests(bool on);
void FollowSystemMotion();

// A selection bar's rectangle, gliding from where it was to where the
// selection is now. A move soon after the last one jumps instead, so a held
// direction's repeats (RepeatGate's, every 0.07 s) aren't chased.
class Glide {
public:
    static constexpr double kTime = 0.09;
    static constexpr double kRepeat = 0.15;

    // where to draw the bar now, given where it belongs. `target` is in the
    // list's own space and `shift_y` how far the list is scrolled on screen,
    // so scrolling moves the bar with the rows rather than gliding it.
    Rect Follow(Rect target, double now, float shift_y = 0);
    // nothing selected: the bar's next appearance is where it lands
    void Reset() { placed_ = false; }

private:
    Rect At(double now) const;

    bool placed_ = false;
    Rect from_, to_;
    double start_ = 0, last_move_ = -1;
};

// how far a backdrop shown at `since` has faded in, 0 to 1 over kFadeTime;
// 1 at once when the menus don't move
inline constexpr double kFadeTime = 0.12;
float FadeIn(double since, double now);

// a value stepped with left (-1) or right (+1): that arrow nudges out
void NudgeArrow(int direction, double now);
// how far the left (-1) or right (+1) arrow is nudged out now, in page pixels
float ArrowNudge(int side, double now);

}
