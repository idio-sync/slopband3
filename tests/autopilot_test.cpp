// Checks how the party queue starts a song by itself (src/Party/autopilot.cpp):
// out of the results, the song checked before green, and what it does when the
// game isn't where it should be.

#include <doctest/doctest.h>
#include <string>
#include "src/Party/autopilot.h"

using namespace band3::party_queue;
using Select = Autopilot::Game::Select;

namespace {

struct Pretend : Autopilot::Game {
    Select answer = Select::kHighlighted;
    bool controller = true;
    int greens = 0;
    int opened = 0;
    std::string asked;
    Select SelectSong(const std::string& s) override { return asked = s, answer; }
    void OpenLibrary() override { opened++; }
    bool PressGreen() override { return controller && ++greens; }
};

struct Rig {
    Autopilot pilot;
    Pretend game;
    Autopilot::Clock::time_point now{std::chrono::hours(1)};
    void Run(const std::string& screen, int ms, bool in_game = false) {
        for (int t = 0; t < ms; t += 100) {
            pilot.Tick({screen, in_game}, game, now);
            now += std::chrono::milliseconds(100);
        }
    }
};

}  // namespace

TEST_CASE("From the results to choosing parts") {
    Rig r;
    r.pilot.Start("song", r.now);
    r.Run("coop_endgame_screen", 1000, true);
    CHECK(r.game.greens == 1);
    r.Run("coop_endgame_screen", 4000, true);
    CHECK(r.game.greens == 2);
    r.Run("", 1000);  // between screens
    CHECK(r.game.greens == 2);
    r.Run("song_select_screen", 900);
    CHECK(r.game.asked.empty());
    r.Run("song_select_screen", 1500);
    CHECK(r.game.asked == "song");
    CHECK(r.game.greens == 3);
    CHECK(r.pilot.Busy());
    r.Run("part_difficulty_screen", 200);
    CHECK_FALSE(r.pilot.Busy());
    CHECK_FALSE(r.pilot.Failed());
    CHECK(r.game.greens == 3);
}

TEST_CASE("Never green on a song that isn't highlighted") {
    for (const Select answer : {Select::kHidden, Select::kUnknownSong, Select::kSetlist, Select::kNotInLibrary,
                                Select::kBusy}) {
        Rig r;
        r.game.answer = answer;
        r.pilot.Start("song", r.now);
        r.Run("song_select_screen", 40000);
        CHECK(r.game.greens == 0);
        CHECK(r.pilot.Failed());
        CHECK_FALSE(r.pilot.Message().empty());
    }
}

TEST_CASE("Moved off the song before green: it's selected again") {
    Rig r;
    r.pilot.Start("song", r.now);
    r.Run("song_select_screen", 1300);
    r.game.answer = Select::kHidden;
    r.Run("song_select_screen", 1000);
    CHECK(r.game.greens == 0);
    r.game.answer = Select::kHighlighted;
    r.Run("song_select_screen", 1000);
    CHECK(r.game.greens == 1);
}

TEST_CASE("Presses nothing on a screen it doesn't know") {
    for (const char* screen : {"part_difficulty_screen", "splash_screen", "store_screen"}) {
        Rig r;
        r.pilot.Start("song", r.now);
        r.Run(screen, 5000);
        CHECK(r.game.greens == 0);
        CHECK(r.game.opened == 0);
        CHECK(r.pilot.Failed());
    }
    Rig r;
    r.pilot.Start("song", r.now);
    r.Run("game_screen", 200, true);
    CHECK(r.pilot.Failed());
    CHECK(r.game.greens == 0);
}

TEST_CASE("Gives up after a few tries, or with no controller") {
    Rig r;
    r.pilot.Start("song", r.now);
    r.Run("song_select_screen", 60000);
    CHECK(r.game.greens == 3);
    CHECK(r.pilot.Failed());

    Rig none;
    none.game.controller = false;
    none.pilot.Start("song", none.now);
    none.Run("song_select_screen", 5000);
    CHECK(none.pilot.Failed());
}

TEST_CASE("Only back to the library") {
    Rig r;
    r.pilot.Start({}, r.now);
    r.Run("coop_endgame_screen", 500);
    r.Run("song_select_screen", 500);
    CHECK_FALSE(r.pilot.Busy());
    CHECK_FALSE(r.pilot.Failed());
    CHECK(r.game.greens == 1);
}

TEST_CASE("From the main menu to the library") {
    Rig r;
    r.pilot.Start({}, r.now);
    r.Run("main_hub_screen", 3000);
    CHECK(r.game.opened == 1);
    CHECK(r.pilot.Busy());
    r.Run("", 500);
    r.Run("song_select_enter_screen", 500);
    CHECK(r.pilot.Busy());
    r.Run("song_select_screen", 200);
    CHECK_FALSE(r.pilot.Busy());
    CHECK_FALSE(r.pilot.Failed());
    CHECK(r.game.opened == 1);
    CHECK(r.game.greens == 0);
}

TEST_CASE("From the main menu to choosing parts") {
    Rig r;
    r.pilot.Start("song", r.now);
    r.Run("main_hub_screen", 1000);
    r.Run("song_select_enter_screen", 500);
    r.Run("song_select_screen", 2500);
    CHECK(r.game.asked == "song");
    CHECK(r.game.greens == 1);
    r.Run("part_difficulty_screen", 200);
    CHECK_FALSE(r.pilot.Busy());
    CHECK_FALSE(r.pilot.Failed());
}

TEST_CASE("Gives up when the main menu doesn't open the library") {
    Rig r;
    r.pilot.Start({}, r.now);
    r.Run("main_hub_screen", 60000);
    CHECK(r.game.opened == 1);
    CHECK(r.pilot.Failed());
    CHECK_FALSE(r.pilot.Message().empty());
}

TEST_CASE("Someone who left the results for the main menu isn't taken from it") {
    Rig r;
    r.pilot.Start("song", r.now);
    r.Run("coop_endgame_screen", 500);
    r.Run("main_hub_screen", 500);
    CHECK(r.game.opened == 0);
    CHECK(r.pilot.Failed());
}

TEST_CASE("Why it failed stays until the screen changes") {
    Rig r;
    r.pilot.Start({}, r.now);
    r.Run("store_screen", 5000);
    r.Run("", 1000);
    CHECK(r.pilot.Failed());
    CHECK_FALSE(r.pilot.Message().empty());
    r.Run("song_select_screen", 200);
    CHECK_FALSE(r.pilot.Failed());
    CHECK(r.pilot.Message().empty());
}
