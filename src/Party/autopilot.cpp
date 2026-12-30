#include "autopilot.h"
#include <utility>

namespace band3::party_queue {

namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

// green again on a screen that hasn't changed: the harness's own scripts
// leave the results this way (tests/game/head_to_head_duel.b3t)
constexpr auto kPressEvery = seconds(2);
constexpr auto kLeaveResults = seconds(90);
// the main menu waits for the band to be ready first
constexpr auto kOpenLibrary = seconds(20);
// the song list's transition in, before it takes a press
constexpr auto kLibrarySettle = milliseconds(1000);
// the highlight's scroll, before the check and the press
constexpr auto kHighlightSettle = milliseconds(600);
constexpr auto kSelectLimit = seconds(20);
constexpr auto kPickLimit = seconds(6);
constexpr int kPickTries = 3;

constexpr std::string_view kLibrary = "song_select_screen";
constexpr std::string_view kPartSelect = "part_difficulty_screen";
constexpr std::string_view kMainMenu = "main_hub_screen";

}  // namespace

bool Autopilot::AfterSong(std::string_view screen) {
    return screen.find("endgame") != std::string_view::npos ||
           screen.starts_with("accomplishments_newaward") || screen.starts_with("hint_goalcomplete");
}

void Autopilot::Start(std::string song, Clock::time_point now) {
    song_ = std::move(song);
    message_ = song_.empty() ? "Opening the song list" : "Starting the song";
    failed_ = false;
    was_after_song_ = false;
    opening_ = false;
    tries_ = 0;
    pressed_.reset();
    library_since_.reset();
    started_ = now;
    Go(Step::kToLibrary, now);
}

void Autopilot::Cancel(std::string why) {
    step_ = Step::kIdle;
    failed_ = false;
    message_ = std::move(why);
}

void Autopilot::Fail(std::string why, bool songs_fault) {
    songs_fault_ = songs_fault;
    step_ = Step::kIdle;
    failed_ = true;
    failed_screen_.clear();
    message_ = std::move(why);
}

void Autopilot::Done() {
    step_ = Step::kIdle;
    failed_ = false;
    message_.clear();
}

void Autopilot::Tick(const View& view, Game& game, Clock::time_point now) {
    if (step_ == Step::kIdle) {
        if (!failed_ || view.screen.empty()) return;
        if (failed_screen_.empty()) failed_screen_ = view.screen;
        else if (failed_screen_ != view.screen) Done();
        return;
    }
    // a song going: its own doing at the end, someone else's before that
    const bool library = view.screen == kLibrary;
    if (view.in_game && !library && !AfterSong(view.screen)) {
        if (step_ == Step::kPicked) return Done();
        return Fail("A song is still playing");
    }
    if (!library) library_since_.reset();
    else if (!library_since_) library_since_ = now;

    switch (step_) {
        case Step::kIdle:
            return;

        case Step::kToLibrary: {
            if (library) {
                if (song_.empty()) return Done();
                if (now - *library_since_ >= kLibrarySettle) Go(Step::kSelect, now);
                return;
            }
            if (view.screen == kPartSelect) {
                return Fail("Players are choosing parts. To go back, press Red and then Green on the remote");
            }
            if (view.screen == kMainMenu && !was_after_song_ && !opening_) {
                opening_ = true;
                game.OpenLibrary();
                return;
            }
            if (opening_) {
                if (now - started_ > kOpenLibrary) {
                    return Fail("The Music Library didn't open. Check the game's screen and use the remote");
                }
                return;
            }
            // only from the results on: green elsewhere could start anything
            if (AfterSong(view.screen)) was_after_song_ = true;
            if (!was_after_song_ || view.screen.find("main_hub") != std::string::npos) {
                return Fail("Use the remote to open the Music Library first");
            }
            if (now - started_ > kLeaveResults) {
                return Fail("Couldn't get back to the Music Library. Use the remote to open it");
            }
            // a screen that isn't one of the results' may be on its way to the
            // library: leave it be, and it either gets there or runs out of time
            if (!AfterSong(view.screen)) return;
            if (!pressed_ || now - *pressed_ >= kPressEvery) {
                if (!game.PressGreen()) return Fail("Connect a controller first");
                pressed_ = now;
            }
            return;
        }

        case Step::kSelect:
            switch (game.SelectSong(song_)) {
                case Game::Select::kHighlighted:
                    return Go(Step::kCheck, now);
                case Game::Select::kUnknownSong:
                    return Fail("The game doesn't have that song any more", true);
                case Game::Select::kHidden:
                    // its lists may be rebuilding (a filter just taken off)
                    if (now - since_ > seconds(5)) {
                        return Fail("The song is hidden in the Music Library. Check the filters and sorting", true);
                    }
                    return;
                case Game::Select::kSetlist:
                    return Fail("Someone is making a setlist in the Music Library. Leave it first");
                case Game::Select::kNotInLibrary:
                case Game::Select::kBusy:
                    if (now - since_ > kSelectLimit) return Fail("The game is busy. Try again");
                    return;
            }
            return;

        case Step::kCheck:
            if (now - since_ < kHighlightSettle) return;
            if (!library) return Fail("The Music Library closed. Try again");
            // still the one highlighted: someone may have moved it
            switch (game.SelectSong(song_)) {
                case Game::Select::kHighlighted: break;
                case Game::Select::kBusy:
                    if (now - since_ > kSelectLimit) return Fail("The game is busy. Try again");
                    return;
                default: return Go(Step::kSelect, now);
            }
            if (!game.PressGreen()) return Fail("Connect a controller first");
            tries_++;
            return Go(Step::kPicked, now);

        case Step::kPicked:
            if (view.screen == kPartSelect) return Done();
            if (now - since_ < kPickLimit) return;
            if (!library || tries_ >= kPickTries) {
                return Fail("The song didn't start. Check the game's screen and use the remote", library);
            }
            return Go(Step::kSelect, now);
    }
}

}  // namespace band3::party_queue
