// Checks Home Assistant's commands (src/Net/ha_commands.cpp): reading their
// payloads, which can run when, what Home Assistant is told back, and the rules
// that keep stale or repeated commands from doing anything: retained messages
// ignored, repeats idempotent, a failure logged once.

#include <doctest/doctest.h>
#include <string>
#include <vector>
#include "src/Net/ha_commands.h"

using namespace band3::ha;
using namespace std::chrono_literals;

namespace {

using Clock = CommandHandler::Clock;
const Clock::time_point kT0 = Clock::time_point{} + 1h;

// the game as a few flags, and what was asked of it
struct FakeGame : GameControl {
    bool gameplay = true;
    bool paused = false;
    bool busy = false;
    bool menu_open = false;
    bool can_quit = true;
    std::vector<Song> songs{{"everlong", "Everlong"}, {"freebird", "Free Bird"},
                            {"freebird_live", "Free Bird"}};
    Jump jump = Jump::kJumped;
    std::string venue = "false";
    int volume = 100;
    bool muted = false;

    int pauses = 0, resumes = 0, quits = 0;
    std::vector<std::string> jumped;

    bool Gameplay() override { return gameplay; }
    bool Paused() override { return paused; }
    bool PauseBusy() override { return busy; }
    bool PauseMenuOpen() override { return menu_open; }
    void Pause() override {
        pauses++;
        busy = true;
    }
    void ResumeAny() override {
        resumes++;
        busy = true;
    }
    std::vector<Song> Songs() override { return songs; }
    Jump JumpTo(const std::string& shortname) override {
        jumped.push_back(shortname);
        return jump;
    }
    std::string ForcedVenue() override { return venue; }
    void SetSessionVenue(const std::string& value) override { venue = value; }
    int Volume() override { return volume; }
    bool Muted() override { return muted; }
    void SetVolume(int percent) override { volume = percent; }
    void SetMuted(bool on) override { muted = on; }
    bool Quit() override {
        if (!can_quit) return false;
        quits++;
        return true;
    }
};

// a handler on a FakeGame, with what it reported and logged
struct Rig {
    FakeGame game;
    std::vector<Outcome> reports;
    std::vector<std::string> warnings, infos;
    CommandHandler handler;

    explicit Rig(bool quit = false)
        : handler(
              CommandHandler::Config{
                  "pc", quit, [this](const Outcome& o) { reports.push_back(o); },
                  [this](const std::string& line, bool warning) {
                      (warning ? warnings : infos).push_back(line);
                  }},
              game) {}

    void Send(const std::string& key, const std::string& payload, bool retain = false,
              Clock::time_point now = kT0) {
        handler.Receive("band3/pc/" + key + "/set", payload, retain, now);
    }
    // the Last command sensor's state now
    std::string Last() const { return reports.empty() ? "" : OutcomeState(reports.back()); }
};

}  // namespace

TEST_CASE("ha commands: topics") {
    CHECK(CommandTopic("pc", "pause") == "band3/pc/pause/set");
    CHECK(CommandFilter("living_room") == "band3/living_room/+/set");
}

TEST_CASE("ha commands: reading payloads") {
    using Kind = Command::Kind;
    CHECK(ParseCommand("pause", "PRESS").command->kind == Kind::kPause);
    CHECK(ParseCommand("resume", " press\n").command->kind == Kind::kResume);
    CHECK(ParseCommand("quit", "PRESS").command->kind == Kind::kQuit);
    CHECK(ParseCommand("pause", "ON").error == "expected PRESS");

    CHECK(ParseCommand("mute", "ON").command->on);
    CHECK_FALSE(ParseCommand("mute", "off").command->on);
    CHECK(ParseCommand("mute", "1").error == "expected ON or OFF");

    CHECK(ParseCommand("volume", "42").command->number == 42);
    CHECK(ParseCommand("volume", "42.6").command->number == 43);
    CHECK(ParseCommand("volume", " 7 ").command->number == 7);
    CHECK(ParseCommand("volume", "250").command->number == 100);
    CHECK(ParseCommand("volume", "-3").command->number == 0);
    CHECK(ParseCommand("volume", "loud").error == "expected a number, 0-100");
    CHECK(ParseCommand("volume", "").error == "expected a number, 0-100");
    CHECK(ParseCommand("volume", "4x").error == "expected a number, 0-100");
    CHECK(ParseCommand("volume", "nan").error == "expected a number, 0-100");

    CHECK(ParseCommand("venue_select", "Arena").command->text == "Arena");
    CHECK(ParseCommand("venue_select", "Custom").error == "set a custom venue in Settings");
    CHECK(ParseCommand("venue_select", "Moon").error == "no venue called \"Moon\"");

    CHECK(ParseCommand("song_select", "  Everlong ").command->text == "Everlong");
    CHECK(ParseCommand("song_select", "   ").error == "no song given");
    CHECK(ParseCommand("song_select", std::string(256, 'x')).error == "too long");
    CHECK(ParseCommand("song_select", std::string(255, 'x')).command.has_value());

    CHECK(ParseCommand("sing", "PRESS").error == "not a command");
}

TEST_CASE("ha commands: venues and their labels") {
    CHECK(VenueLabel("false") == "Game's pick");
    CHECK(VenueLabel("") == "Game's pick");
    CHECK(VenueLabel("big_club") == "Big club");
    CHECK(VenueLabel("arena_04") == "Custom");
    CHECK(VenueLabel("arena,festival") == "Custom");
    CHECK(VenueValue("Small club") == "small_club");
    CHECK(VenueValue("small club") == "small_club");
    CHECK(VenueValue("video") == "video");
    CHECK(VenueValue("None (black)") == "none");
    CHECK_FALSE(VenueValue("Custom").has_value());
    CHECK_FALSE(VenueValue("arena_04").has_value());
}

TEST_CASE("ha commands: Last command's state and attributes") {
    Outcome outcome{"song_select", "Say \"Hi\"", false, "no song called \"Say \\\"Hi\\\"\""};
    outcome.result = "no song";
    CHECK(OutcomeState(outcome) == "song_select: no song");
    CHECK(OutcomeAttributes(outcome) ==
          R"({"command":"song_select","payload":"Say \"Hi\"","ok":false,"result":"no song"})");
}

TEST_CASE("ha commands: Pause presses, reports pausing, then done once the song is paused") {
    Rig rig;
    rig.Send("pause", "PRESS");
    CHECK(rig.game.pauses == 1);
    CHECK(rig.Last() == "pause: pausing");
    CHECK(rig.reports.back().ok);
    rig.handler.Poll(kT0 + 100ms);
    CHECK(rig.reports.size() == 1);
    rig.game.paused = true;
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 200ms);
    CHECK(rig.Last() == "pause: done");
    CHECK(rig.infos.back() == "pause: done");
    CHECK(rig.warnings.empty());
}

TEST_CASE("ha commands: Pause sent again and again is one press") {
    Rig rig;
    for (int i = 0; i < 10; i++) rig.Send("pause", "PRESS", false, kT0 + i * 100ms);
    CHECK(rig.game.pauses == 1);
    CHECK(rig.Last() == "pause: pausing");
    rig.game.paused = true;
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 1s);
    CHECK(rig.Last() == "pause: done");
    // once paused: no press, and not a failure
    rig.Send("pause", "PRESS", false, kT0 + 2s);
    CHECK(rig.game.pauses == 1);
    CHECK(rig.Last() == "pause: already paused");
    CHECK(rig.reports.back().ok);
    CHECK(rig.warnings.empty());
}

TEST_CASE("ha commands: Pause that nothing pauses is reported, and so is one past its time") {
    Rig rig;
    rig.Send("pause", "PRESS");
    // SongPause gave up: no player's Start paused it
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 1s);
    CHECK(rig.Last() == "pause: nothing paused it");
    CHECK_FALSE(rig.reports.back().ok);

    Rig slow;
    slow.Send("pause", "PRESS");
    slow.handler.Poll(kT0 + CommandHandler::kSettleLimit - 1ms);
    CHECK(slow.Last() == "pause: pausing");
    slow.handler.Poll(kT0 + CommandHandler::kSettleLimit);
    CHECK(slow.Last() == "pause: nothing paused it");
}

TEST_CASE("ha commands: Pause and Resume outside a song do nothing") {
    Rig rig;
    rig.game.gameplay = false;
    rig.Send("pause", "PRESS");
    rig.Send("resume", "PRESS");
    CHECK(rig.game.pauses == 0);
    CHECK(rig.game.resumes == 0);
    CHECK(rig.reports[0].result == "no song playing");
    CHECK(rig.reports[1].result == "no song playing");
    CHECK_FALSE(rig.reports[0].ok);
}

TEST_CASE("ha commands: Resume resumes any pause and reports done once it has") {
    Rig rig;
    rig.game.paused = true;
    rig.Send("resume", "PRESS");
    CHECK(rig.game.resumes == 1);
    CHECK(rig.Last() == "resume: resuming");
    // again while it's pressing: no second press
    rig.Send("resume", "PRESS", false, kT0 + 100ms);
    CHECK(rig.game.resumes == 1);
    rig.game.paused = false;
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 600ms);
    CHECK(rig.Last() == "resume: done");
    // not paused now
    rig.Send("resume", "PRESS", false, kT0 + 1s);
    CHECK(rig.game.resumes == 1);
    CHECK(rig.Last() == "resume: not paused");
    CHECK(rig.reports.back().ok);
}

TEST_CASE("ha commands: Resume that nothing resumes says to press Start") {
    Rig rig;
    rig.game.paused = true;
    rig.Send("resume", "PRESS");
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 2s);
    CHECK(rig.Last() == "resume: nothing resumed it: press Start");
    CHECK_FALSE(rig.reports.back().ok);
}

TEST_CASE("ha commands: Resume leaves band3's pause menu to its owner") {
    Rig rig;
    rig.game.paused = true;
    rig.game.menu_open = true;
    rig.Send("resume", "PRESS");
    CHECK(rig.game.resumes == 0);
    CHECK(rig.Last() == "resume: close band3's pause menu first");
}

TEST_CASE("ha commands: Resume while a Pause is still pressing waits for another try") {
    Rig rig;
    rig.Send("pause", "PRESS");
    rig.Send("resume", "PRESS", false, kT0 + 50ms);
    CHECK(rig.game.resumes == 0);
    CHECK(rig.Last() == "resume: still pausing, try again");
    // the pause still ends as it would
    rig.game.paused = true;
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 500ms);
    CHECK(rig.Last() == "pause: done");
}

TEST_CASE("ha commands: Pause while a Resume is pressing pauses again") {
    Rig rig;
    rig.game.paused = true;
    rig.Send("resume", "PRESS");
    rig.Send("pause", "PRESS", false, kT0 + 50ms);
    CHECK(rig.game.pauses == 1);
    CHECK(rig.Last() == "pause: pausing");
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 100ms);
    CHECK(rig.Last() == "pause: done");
}

TEST_CASE("ha commands: a song leaving mid-pause is reported") {
    Rig rig;
    rig.Send("pause", "PRESS");
    rig.game.gameplay = false;
    rig.handler.Poll(kT0 + 100ms);
    CHECK(rig.Last() == "pause: no song playing");
}

TEST_CASE("ha commands: Pick song by shortname, by title, or not at all") {
    Rig rig;
    rig.Send("song_select", "EVERLONG");
    CHECK(rig.game.jumped == std::vector<std::string>{"everlong"});
    CHECK(rig.Last() == "song_select: picked everlong");
    CHECK(rig.handler.SongAsked() == "EVERLONG");

    rig.Send("song_select", "everlong");
    rig.Send("song_select", "free bird");
    CHECK(rig.game.jumped.size() == 2);
    CHECK(rig.Last() == "song_select: 2 songs called \"free bird\", use the shortname");
    CHECK_FALSE(rig.reports.back().ok);

    rig.Send("song_select", "freebird_live");
    CHECK(rig.game.jumped.back() == "freebird_live");

    // a name no song has never reaches the game
    rig.Send("song_select", "Nope Song");
    CHECK(rig.game.jumped.size() == 3);
    CHECK(rig.Last() == "song_select: no song called \"Nope Song\"");
}

TEST_CASE("ha commands: Pick song outside the library, and with the game busy") {
    Rig rig;
    rig.game.jump = GameControl::Jump::kNotInLibrary;
    rig.Send("song_select", "everlong");
    CHECK(rig.Last() == "song_select: open the Music Library first");
    rig.game.jump = GameControl::Jump::kBusy;
    rig.Send("song_select", "everlong");
    CHECK(rig.Last() == "song_select: the game is busy, try again");
}

TEST_CASE("ha commands: Pick song before the library was ever listed") {
    Rig rig;
    rig.game.songs.clear();
    rig.Send("song_select", "everlong");
    CHECK(rig.game.jumped == std::vector<std::string>{"everlong"});
    rig.game.jump = GameControl::Jump::kUnknownSong;
    rig.Send("song_select", "nothing_here");
    CHECK(rig.Last() == "song_select: no song called \"nothing_here\"");
    // a title can't be a shortname, so it isn't tried as one
    rig.Send("song_select", "Free Bird");
    CHECK(rig.game.jumped.size() == 2);
}

TEST_CASE("ha commands: Force venue, Volume and Mute") {
    Rig rig;
    rig.Send("venue_select", "Big club");
    CHECK(rig.game.venue == "big_club");
    CHECK(rig.Last() == "venue_select: Big club from the next song");
    rig.Send("venue_select", "Custom");
    CHECK(rig.game.venue == "big_club");
    CHECK(rig.Last() == "venue_select: set a custom venue in Settings");

    rig.Send("volume", "35");
    CHECK(rig.game.volume == 35);
    CHECK(rig.Last() == "volume: 35 %");
    rig.Send("volume", "loud");
    CHECK(rig.game.volume == 35);

    rig.Send("mute", "ON");
    CHECK(rig.game.muted);
    CHECK(rig.Last() == "mute: muted");
    rig.Send("mute", "OFF");
    CHECK_FALSE(rig.game.muted);
}

TEST_CASE("ha commands: Quit only with ha_commands_quit") {
    Rig off;
    off.Send("quit", "PRESS");
    CHECK(off.game.quits == 0);
    CHECK(off.reports.empty());
    REQUIRE(off.warnings.size() == 1);
    CHECK(off.warnings[0].find("ha_commands_quit is off") != std::string::npos);

    Rig on(true);
    on.game.can_quit = false;
    on.Send("quit", "PRESS");
    CHECK(on.Last() == "quit: not ready yet");
    on.game.can_quit = true;
    on.Send("quit", "PRESS");
    CHECK(on.game.quits == 1);
    CHECK(on.Last() == "quit: quitting");
}

TEST_CASE("ha commands: a retained command is ignored, and said once per topic") {
    Rig rig;
    rig.Send("pause", "PRESS", true);
    rig.Send("pause", "PRESS", true);
    rig.Send("mute", "ON", true);
    CHECK(rig.game.pauses == 0);
    CHECK_FALSE(rig.game.muted);
    CHECK(rig.reports.empty());
    REQUIRE(rig.warnings.size() == 2);
    CHECK(rig.warnings[0] ==
          "ignored a retained command on band3/pc/pause/set (commands are never retained: clear "
          "it on the broker)");
    // the same command sent live works
    rig.Send("mute", "ON");
    CHECK(rig.game.muted);
}

TEST_CASE("ha commands: a failure is logged once until something else happens") {
    Rig rig;
    rig.game.gameplay = false;
    for (int i = 0; i < 20; i++) rig.Send("pause", "PRESS");
    CHECK(rig.reports.size() == 20);
    CHECK(rig.warnings == std::vector<std::string>{"pause: no song playing"});
    // another failure is news, and so is the first after a success
    rig.Send("volume", "x");
    CHECK(rig.warnings.size() == 2);
    rig.game.gameplay = true;
    rig.game.paused = true;
    rig.Send("pause", "PRESS");
    CHECK(rig.Last() == "pause: already paused");
    rig.game.gameplay = false;
    rig.Send("pause", "PRESS");
    CHECK(rig.warnings.size() == 3);
}

TEST_CASE("ha commands: a no-op said again and again is logged once too") {
    Rig rig;
    rig.game.paused = true;
    for (int i = 0; i < 10; i++) rig.Send("pause", "PRESS");
    CHECK(rig.reports.size() == 10);
    CHECK(rig.infos == std::vector<std::string>{"pause: already paused"});
    // what it says next is news
    rig.Send("resume", "PRESS");
    rig.game.paused = false;
    rig.game.busy = false;
    rig.handler.Poll(kT0 + 1s);
    CHECK(rig.infos.back() == "resume: done");
}

TEST_CASE("ha commands: topics that aren't commands, and payloads too big") {
    Rig rig;
    rig.handler.Receive("band3/other_pc/pause/set", "PRESS", false, kT0);
    rig.handler.Receive("band3/pc/pause", "PRESS", false, kT0);
    rig.handler.Receive("band3/pc//set", "PRESS", false, kT0);
    CHECK(rig.reports.empty());
    CHECK(rig.game.pauses == 0);

    rig.Send("dance", "PRESS");
    rig.Send("sing", "PRESS");
    CHECK(rig.reports.empty());
    CHECK(rig.warnings.size() == 1);

    rig.Send("song_select", std::string(2000, 'x'));
    CHECK(rig.Last() == "song_select: too long");
    CHECK(rig.reports.back().payload.size() == Outcome::kShownPayload);
    CHECK(rig.game.jumped.empty());
}

TEST_CASE("ha commands: a refused subscription is reported once") {
    Rig rig;
    rig.handler.SubscriptionRefused();
    rig.handler.SubscriptionRefused();
    CHECK(rig.reports.size() == 1);
    CHECK(rig.Last() == "commands: refused by the broker");
    rig.handler.SubscriptionGranted();
    rig.handler.SubscriptionRefused();
    CHECK(rig.reports.size() == 2);
}
