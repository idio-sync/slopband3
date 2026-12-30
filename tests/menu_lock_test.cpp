// Checks host mode's hold on the menus (src/Party/menu_lock.cpp): what reaches
// the game from the instruments on each screen, and the host's remote.

#include <doctest/doctest.h>
#include "src/Party/menu_lock.h"

using namespace band3;
using namespace band3::party_queue;
using std::chrono::milliseconds;

namespace {
input::Gamepad360 Everything() {
    input::Gamepad360 in;
    in.buttons = 0xFFFF;
    in.left_trigger = 200;
    in.right_trigger = 100;
    in.thumb_lx = 1000;
    in.thumb_ly = -1000;
    in.thumb_rx = 5000;
    in.thumb_ry = -5000;
    return in;
}
}  // namespace

TEST_CASE("Where the game is") {
    CHECK(WhereIs("song_select_screen", false, false) == Where::kMenus);
    CHECK(WhereIs("", false, false) == Where::kMenus);
    CHECK(WhereIs("part_difficulty_screen", false, false) == Where::kPartSelect);
    CHECK(WhereIs("game_screen", true, false) == Where::kPlaying);
    CHECK(WhereIs("game_screen", true, true) == Where::kPaused);
}

TEST_CASE("The lock keeps the instruments to what they're for") {
    const auto in = Everything();
    LockRules rules;
    CHECK(Filter(in, Where::kMenus, rules).buttons == in.buttons);
    rules.lock = true;
    for (const Where where : {Where::kMenus, Where::kPaused}) {
        const auto out = Filter(in, where, rules);
        CHECK(out.buttons == 0);
        CHECK(out.left_trigger == 0);
        CHECK(out.right_trigger == 0);
        CHECK(out.thumb_lx == 0);
        CHECK(out.thumb_ry == 0);
    }
    // a song: everything but the way into its menu. Back is star power
    const auto playing = Filter(in, Where::kPlaying, rules);
    CHECK((playing.buttons & input::xbox::kStart) == 0);
    CHECK((playing.buttons & input::xbox::kBack) != 0);
    CHECK((playing.buttons & input::xbox::kButtonA) != 0);
    CHECK(playing.thumb_rx == in.thumb_rx);
    CHECK(playing.right_trigger == in.right_trigger);
    rules.players_pause = true;
    CHECK((Filter(in, Where::kPlaying, rules).buttons & input::xbox::kStart) != 0);

    const auto pick = Filter(in, Where::kPartSelect, rules);
    CHECK((pick.buttons & input::xbox::kButtonA) != 0);
    CHECK((pick.buttons & input::xbox::kDpadDown) != 0);
    CHECK((pick.buttons & input::xbox::kButtonB) == 0);
    CHECK((pick.buttons & input::xbox::kStart) == 0);
    rules.players_pick = false;
    CHECK(Filter(in, Where::kPartSelect, rules).buttons == 0);
}

TEST_CASE("The host's remote presses for one player, one button at a time") {
    Remote remote;
    auto now = Remote::Clock::now();
    CHECK_FALSE(remote.Press(0, 1, now));  // nobody's there
    remote.Update(0, false, now);
    remote.Update(1, true, now);
    remote.Update(2, true, now);
    CHECK_FALSE(remote.Press(1, 1, now));
    CHECK(remote.Press(0, 0x10, now));
    CHECK(remote.Press(3, 0x20, now));
    CHECK(remote.Update(2, true, now) == 0);
    CHECK(remote.Update(1, true, now) == 0x10);
    now += milliseconds(60);
    CHECK(remote.Update(1, true, now) == 0x10);
    now += milliseconds(60);
    CHECK(remote.Update(1, true, now) == 0);
    CHECK(remote.Update(2, true, now) == 0);  // the gap between them
    now += milliseconds(80);
    CHECK(remote.Update(1, true, now) == 0);
    CHECK(remote.Update(2, true, now) == 0x20);
}

TEST_CASE("A controller that went doesn't hold up the rest") {
    Remote remote;
    auto now = Remote::Clock::now();
    remote.Update(0, true, now);
    remote.Update(1, true, now);
    CHECK(remote.Press(1, 0x10, now));
    CHECK(remote.Press(2, 0x20, now));
    CHECK(remote.Update(0, false, now) == 0);
    CHECK(remote.Update(1, true, now) == 0x20);
    for (size_t i = 0; i < Remote::kMaxWaiting + 2; i++) remote.Press(2, 1, now);
    CHECK_FALSE(remote.Press(2, 1, now));
}

TEST_CASE("Button names") {
    CHECK(RemoteButton("green") == input::xbox::kButtonA);
    CHECK_FALSE(RemoteButton("guide"));
    CHECK_FALSE(RemoteButton(""));
}

TEST_CASE("Joining the band through the lock") {
    const auto in = Everything();
    LockRules rules;
    rules.lock = true;
    const BandPlace out{true, false, false, false};
    // Start, and nothing else, for someone picking up an instrument
    for (const Where where : {Where::kMenus, Where::kPartSelect, Where::kPlaying}) {
        CHECK(Filter(in, where, rules, out).buttons == input::xbox::kStart);
        CHECK(Filter(in, where, rules, out).right_trigger == 0);
    }
    CHECK(Filter(in, Where::kPaused, rules, out).buttons == 0);
    // choosing a part and a difficulty, with red only where it goes back a step
    const auto part = Filter(in, Where::kPlaying, rules, {true, true, true, false});
    CHECK((part.buttons & input::xbox::kButtonA) != 0);
    CHECK((part.buttons & input::xbox::kDpadUp) != 0);
    CHECK((part.buttons & (input::xbox::kButtonB | input::xbox::kStart)) == 0);
    CHECK((Filter(in, Where::kPlaying, rules, {true, true, true, true}).buttons & input::xbox::kButtonB) != 0);
    // in the band, it plays
    const auto playing = Filter(in, Where::kPlaying, rules, {true, true, false, false});
    CHECK((playing.buttons & input::xbox::kButtonB) != 0);
    CHECK((playing.buttons & input::xbox::kStart) == 0);
    rules.players_join = false;
    CHECK(Filter(in, Where::kPlaying, rules, out).buttons == 0);
}

TEST_CASE("The queue screen leaves players their own panels") {
    const auto in = Everything();
    LockRules rules;
    rules.lock = rules.queue_screen = true;
    // Start opens it
    const auto closed = Filter(in, Where::kMenus, rules, {true, true, false, false, false});
    CHECK(closed.buttons == input::xbox::kStart);
    CHECK(closed.right_trigger == 0);
    // and all of it works while it's open, but the guide button
    const auto open = Filter(in, Where::kMenus, rules, {true, true, false, false, true});
    CHECK(open.buttons == static_cast<uint16_t>(0xFFFF & ~0x0400));
    CHECK(open.thumb_ly == in.thumb_ly);
    // a profile prompt too, which is a choice as well
    CHECK((Filter(in, Where::kMenus, rules, {true, true, true, false, true}).buttons & input::xbox::kButtonB) != 0);
    // someone not in the band can only join
    CHECK(Filter(in, Where::kMenus, rules, {true, false, false, false, false}).buttons == input::xbox::kStart);
    CHECK(Filter(in, Where::kMenus, rules).buttons == 0);
    // a song on its way: the part select's rules
    CHECK((Filter(in, Where::kPartSelect, rules, {true, true, false, false, true}).buttons & input::xbox::kButtonB) == 0);
    rules.queue_screen = false;
    CHECK(Filter(in, Where::kMenus, rules, {true, true, false, false, true}).buttons == 0);
}

TEST_CASE("Holding Start leaves the band") {
    LeaveHold hold;
    auto now = LeaveHold::Clock::now();
    CHECK_FALSE(hold.Update(true, true, true, now));
    CHECK(hold.Hide());
    CHECK_FALSE(hold.Update(true, true, true, now + milliseconds(1900)));
    CHECK(hold.Update(true, true, true, now + milliseconds(2000)));
    // once, and still held it doesn't join again
    CHECK_FALSE(hold.Update(true, true, false, now + milliseconds(2100)));
    CHECK(hold.Hide());
    CHECK_FALSE(hold.Update(false, true, false, now + milliseconds(2200)));
    // the press that joins isn't one that leaves, however long it's held
    now += std::chrono::seconds(10);
    CHECK_FALSE(hold.Update(true, true, false, now));
    CHECK_FALSE(hold.Hide());
    CHECK_FALSE(hold.Update(true, true, true, now + milliseconds(5000)));
    // a tap does nothing
    hold.Update(false, true, true, now + milliseconds(5100));
    CHECK_FALSE(hold.Update(true, true, true, now + milliseconds(5200)));
    CHECK_FALSE(hold.Update(false, true, true, now + milliseconds(5400)));
}

TEST_CASE("The remote's first player is one in the band") {
    Remote remote;
    const auto now = Remote::Clock::now();
    remote.Update(0, true, now);
    remote.Update(1, true, now);
    CHECK(remote.Press(0, 0x10, now, {false, true, false, false}));
    CHECK(remote.Update(0, true, now) == 0);
    CHECK(remote.Update(1, true, now) == 0x10);
}
