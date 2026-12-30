// Checks the calibration presets (src/Game/calibration_presets.cpp): the
// game's two offsets as the lags its Options show and back, calibrations.toml,
// names, which preset goes with a setup, and when to say so.

#include <doctest/doctest.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>
#include "src/Game/calibration_presets.h"

namespace fs = std::filesystem;
using namespace band3::calibration;

namespace {

struct TempRoot {
    fs::path path;
    explicit TempRoot(const char* name) {
        path = fs::temp_directory_path() / name;
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteText(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }

std::string ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

const Setup kHeadphones{.audio_device = "Headphones (USB Audio)", .display = "Monitor"};
const Setup kTv{.audio_device = "TV (HDMI)", .display = "LG TV"};

Store HeadphonesAndTv() {
    Store s;
    s.presets = {{"Headphones", {12, 35}, kHeadphones}, {"TV", {40, 80}, kTv}};
    return s;
}

// the game in its menus, calibrated to `lag`
Game InMenus(Lag lag) {
    Game g;
    g.ready = true;
    g.raw = ToRaw(lag, kConsole);
    return g;
}

}  // namespace

TEST_CASE("calibration: the game's offsets as the lags it shows, both ways") {
    // uncalibrated: the console's own latencies and nothing else
    const Lag none = ToLag(Raw{.sync_offset = -22, .song_offset = 17}, kConsole);
    CHECK(none.audio == doctest::Approx(0));
    CHECK(none.video == doctest::Approx(0));
    const Raw raw = ToRaw({.audio = 12, .video = 35}, kConsole);
    CHECK(raw.sync_offset == doctest::Approx(-57));
    CHECK(raw.song_offset == doctest::Approx(40));
    for (const Lag lag : {Lag{12, 35}, Lag{0, 0}, Lag{-30, 300}, Lag{250.5, -7.25}}) {
        const Lag back = ToLag(ToRaw(lag, kConsole), kConsole);
        CHECK(back.audio == doctest::Approx(lag.audio));
        CHECK(back.video == doctest::Approx(lag.video));
    }
}

TEST_CASE("calibration: other platform latencies move the numbers shown, not the timing") {
    // Deluxe's corrected ones
    const Platform deluxe{.audio = 5, .video = 49};
    const Lag saved{12, 35};
    const Lag shown = Shown(saved, deluxe);
    CHECK(shown.video == doctest::Approx(8));
    CHECK(shown.audio == doctest::Approx(12));
    // set by those numbers, the game has the timing it was saved with
    const Raw set = ToRaw(shown, deluxe), was = ToRaw(saved, kConsole);
    CHECK(set.sync_offset == doctest::Approx(was.sync_offset));
    CHECK(set.song_offset == doctest::Approx(was.song_offset));
    Game game = InMenus(saved);
    game.platform = deluxe;
    CHECK(Same(game.Current(), saved));
}

TEST_CASE("calibration: in use within a rounding, not a step") {
    CHECK(Same({12, 35}, {12.1, 34.9}));
    CHECK_FALSE(Same({12, 35}, {13, 35}));
    CHECK_FALSE(Same({12, 35}, {12, 34}));
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(Same({nan, 35}, {nan, 35}));
}

TEST_CASE("calibration: what isn't a calibration") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    CHECK(Sane({0, 0}));
    CHECK(Sane({-300, 300}));
    CHECK_FALSE(Sane({nan, 0}));
    CHECK_FALSE(Sane({0, inf}));
    CHECK_FALSE(Sane({0, -inf}));
    CHECK_FALSE(Sane({501, 0}));
    CHECK_FALSE(Sane({0, 1e30}));
}

TEST_CASE("calibration: a lag rounds as the game rounds it") {
    CHECK(LagText(12) == "12 ms");
    CHECK(LagText(12.4) == "12 ms");
    CHECK(LagText(12.5) == "13 ms");
    CHECK(LagText(-3.6) == "-4 ms");
    CHECK(LagText(0) == "0 ms");
    CHECK(LagText(std::numeric_limits<double>::quiet_NaN()) == "?");
}

TEST_CASE("calibration: the file reads back as it was written") {
    Store store = HeadphonesAndTv();
    store.presets.push_back({"CRT", {-3.5, 0.125}, {.crt = true}});
    // names Windows and players come up with
    store.presets.push_back({"Den \"big\" C:\\TV # [1]",
                             {1, 2},
                             {.audio_device = "Lautsprecher (\xC3\x9C" "bertragung \"A\" \\ 5.1)", .display = "\xE3\x83\x86\xE3\x83\xAC\xE3\x83\x93"}});
    const std::string text = FormatStore(store);
    // the lags in plain milliseconds
    CHECK(text.find("audio_lag = 12.0\nvideo_lag = 35.0\n") != std::string::npos);
    Store back;
    REQUIRE(ParseStore(text, back) == "");
    REQUIRE(back.presets.size() == store.presets.size());
    for (size_t i = 0; i < store.presets.size(); i++) {
        CHECK(back.presets[i].name == store.presets[i].name);
        CHECK(back.presets[i].lag.audio == doctest::Approx(store.presets[i].lag.audio));
        CHECK(back.presets[i].lag.video == doctest::Approx(store.presets[i].lag.video));
        CHECK(back.presets[i].setup == store.presets[i].setup);
    }
}

TEST_CASE("calibration: a float's rest isn't written") {
    Store store;
    store.presets = {{"A", {12.000000476837158, -0.0000001}, {}}};
    const std::string text = FormatStore(store);
    CHECK(text.find("audio_lag = 12.0\n") != std::string::npos);
    CHECK(text.find("video_lag = 0.0\n") != std::string::npos);
}

TEST_CASE("calibration: presets with bad values are left out, and named") {
    Store store;
    std::vector<std::string> dropped;
    REQUIRE(ParseStore("[[preset]]\nname = \"Whole\"\naudio_lag = 12\nvideo_lag = 35\n"
                       "[[preset]]\nname = \"NaN\"\naudio_lag = nan\nvideo_lag = 35.0\n"
                       "[[preset]]\nname = \"Inf\"\naudio_lag = 0.0\nvideo_lag = inf\n"
                       "[[preset]]\nname = \"Far\"\naudio_lag = 9000.0\nvideo_lag = 0.0\n"
                       "[[preset]]\nname = \"Text\"\naudio_lag = \"12\"\nvideo_lag = 0.0\n"
                       "[[preset]]\nname = \"None\"\nvideo_lag = 0.0\n"
                       "[[preset]]\naudio_lag = 1.0\nvideo_lag = 0.0\n"
                       "[[preset]]\nname = \"WHOLE\"\naudio_lag = 1.0\nvideo_lag = 0.0\n",
                       store, &dropped) == "");
    REQUIRE(store.presets.size() == 1);
    CHECK(store.presets[0].name == "Whole");
    CHECK(Same(store.presets[0].lag, {12, 35}));
    CHECK(dropped == std::vector<std::string>{"NaN", "Inf", "Far", "Text", "None", "", "WHOLE"});
    // anything else in the file isn't a preset
    CHECK(ParseStore("preset = 3\nother = \"x\"\n", store) == "");
    CHECK(store.presets.empty());
    CHECK(ParseStore("", store) == "");
}

TEST_CASE("calibration: the file on disk, whole or kept aside") {
    TempRoot root("band3_calibration_test");
    const fs::path file = root.path / "calibrations.toml";
    // none yet
    LoadResult result = LoadStore(root.path, "stamp");
    CHECK(result.problem == "");
    CHECK(result.store.presets.empty());
    CHECK_FALSE(fs::exists(file));

    REQUIRE(SaveStore(root.path, HeadphonesAndTv()) == "");
    CHECK_FALSE(fs::exists(root.path / "calibrations.toml.tmp"));
    result = LoadStore(root.path, "stamp");
    CHECK(result.problem == "");
    REQUIRE(result.store.presets.size() == 2);
    CHECK(result.store.presets[1].setup == kTv);
    // over the one there
    Store one = HeadphonesAndTv();
    one.presets.pop_back();
    REQUIRE(SaveStore(root.path, one) == "");
    CHECK(LoadStore(root.path, "stamp").store.presets.size() == 1);

    WriteText(file, "[[preset]\nname = ");
    result = LoadStore(root.path, "stamp");
    CHECK(result.problem != "");
    CHECK(result.store.presets.empty());
    CHECK(result.broken == root.path / "calibrations.toml.broken-stamp");
    CHECK(ReadText(result.broken) == "[[preset]\nname = ");
    CHECK_FALSE(fs::exists(file));

    WriteText(file, "");
    CHECK(LoadStore(root.path, "stamp").problem == "");
}

TEST_CASE("calibration: names") {
    CHECK(CleanName("  Living room  ") == "Living room");
    CHECK(CleanName("A\nB\tC\x7F") == "ABC");
    CHECK(CleanName(" \n ") == "");
    // 32 characters, not bytes, and none cut in two
    const std::string e = "\xC3\xA9";
    std::string long_name;
    for (int i = 0; i < 40; i++) long_name += e;
    CHECK(CleanName(long_name).size() == 64);
    // not UTF-8: read as Latin-1
    CHECK(CleanName("Caf\xE9") == "Caf" + e);

    const Store store = HeadphonesAndTv();
    CHECK(CheckName("Speakers", store) == "");
    CHECK(CheckName("", store) != "");
    CHECK(CheckName("tv", store).find("TV") != std::string::npos);
    // its own, in another case
    CHECK(CheckName("Tv", store, 1) == "");
    CHECK(CheckName("Tv", store, 0) != "");
}

TEST_CASE("calibration: a name to start from") {
    const Store none;
    CHECK(SuggestName(kHeadphones, none) == "Headphones (USB Audio)");
    CHECK(SuggestName({.display = "LG TV"}, none) == "LG TV");
    CHECK(SuggestName({}, none) == "Calibration");
    CHECK(SuggestName({.audio_device = "TV (HDMI)", .crt = true}, none) == "CRT");
    // too long: the part before Windows' brackets
    CHECK(SuggestName({.audio_device = "Speakers (Realtek High Definition Audio)"}, none) == "Speakers");
    CHECK(SuggestName({.audio_device = "A device with a very long name and no brackets"}, none).size() <= 32);
    // taken
    CHECK(SuggestName({.display = "TV"}, HeadphonesAndTv()) == "TV 2");
    Store full;
    full.presets = {{std::string(32, 'x'), {}, {}}};
    const std::string next = SuggestName({.display = std::string(32, 'x')}, full);
    CHECK(next == std::string(30, 'x') + " 2");
}

TEST_CASE("calibration: which preset goes with a setup") {
    const Store store = HeadphonesAndTv();
    CHECK(Matching(store, kHeadphones) == 0);
    CHECK(Matching(store, kTv) == 1);
    CHECK_FALSE(Matching(store, {.audio_device = "Speakers", .display = "Monitor"}).has_value());
    // the CRT output is another picture whatever else is the same
    Setup crt = kTv;
    crt.crt = true;
    CHECK_FALSE(Matching(store, crt).has_value());
}

TEST_CASE("calibration: a missing name is left out, never matched on") {
    // the audio can't be told now: the display still can
    CHECK(Matches(kTv, {.display = "LG TV"}));
    CHECK_FALSE(Matches(kTv, {.display = "Monitor"}));
    // nor when it was saved
    CHECK(Matches({.audio_device = "TV (HDMI)"}, kTv));
    // nothing known on both sides
    CHECK_FALSE(Matches(kTv, {}));
    CHECK_FALSE(Matches({}, kTv));
    CHECK_FALSE(Matches({}, {}));
    CHECK_FALSE(Matches({.audio_device = "TV (HDMI)"}, {.display = "LG TV"}));
    // but for the CRT output, which is always known
    CHECK(Matches({.crt = true}, {.crt = true}));
    CHECK_FALSE(Matches({.display = "Monitor", .crt = true}, {.display = "LG TV", .crt = true}));
}

TEST_CASE("calibration: two presets for one setup are no match") {
    Store store = HeadphonesAndTv();
    store.presets.push_back({"TV, game mode", {20, 20}, kTv});
    CHECK_FALSE(Matching(store, kTv).has_value());
    CHECK(Matching(store, kHeadphones) == 0);
    // with the audio unknown, one more goes with the same display
    store = HeadphonesAndTv();
    store.presets.push_back({"Headphones on the TV", {12, 80}, {.audio_device = "Headphones (USB Audio)", .display = "LG TV"}});
    CHECK(Matching(store, kTv) == 1);
    CHECK_FALSE(Matching(store, {.display = "LG TV"}).has_value());
}

TEST_CASE("calibration: a preset picked waits for the song and the game's calibration") {
    Game game;
    CHECK(HoldFor(game) == Hold::kStarting);
    game.ready = true;
    CHECK(HoldFor(game) == Hold::kNone);
    game.calibrating = true;
    CHECK(HoldFor(game) == Hold::kCalibrating);
    game.in_song = true;
    CHECK(HoldFor(game) == Hold::kSong);

    CHECK(IsCalibrationScreen("cal_welcome_screen"));
    CHECK(IsCalibrationScreen("cal_manual_audio_screen"));
    CHECK(IsCalibrationScreen("meta_loading_calibration_screen"));
    CHECK_FALSE(IsCalibrationScreen("main_hub_screen"));
    CHECK_FALSE(IsCalibrationScreen("song_select_screen"));
    CHECK_FALSE(IsCalibrationScreen(""));
}

TEST_CASE("calibration: a changed setup is offered its preset once it settles") {
    const Store store = HeadphonesAndTv();
    const Game game = InMenus({12, 35});  // Headphones
    SetupWatch watch;
    // band3 starts on them
    CHECK_FALSE(watch.Step(0, kHeadphones, game, store).has_value());
    CHECK_FALSE(watch.Step(10, kHeadphones, game, store).has_value());
    // the TV
    CHECK_FALSE(watch.Step(20, kTv, game, store).has_value());
    CHECK_FALSE(watch.Step(24, kTv, game, store).has_value());
    CHECK(watch.Step(25, kTv, game, store) == 1);
    // once
    CHECK_FALSE(watch.Step(26, kTv, game, store).has_value());
    CHECK_FALSE(watch.Step(60, kTv, game, store).has_value());
    // back to the headphones, whose preset is in use; then the TV again: another change
    CHECK_FALSE(watch.Step(61, kHeadphones, game, store).has_value());
    CHECK_FALSE(watch.Step(70, kHeadphones, game, store).has_value());
    CHECK_FALSE(watch.Step(71, kTv, game, store).has_value());
    CHECK(watch.Step(76, kTv, game, store) == 1);
}

TEST_CASE("calibration: a device that comes and goes isn't a change") {
    const Store store = HeadphonesAndTv();
    const Game game = InMenus({12, 35});
    SetupWatch watch;
    CHECK_FALSE(watch.Step(0, kTv, game, store).has_value());
    CHECK(watch.Step(5, kTv, game, store) == 1);
    // the display sleeps for three seconds, and its audio with it
    CHECK_FALSE(watch.Step(100, {.audio_device = "Speakers", .display = "LG TV"}, game, store).has_value());
    CHECK_FALSE(watch.Step(103, kTv, game, store).has_value());
    CHECK_FALSE(watch.Step(120, kTv, game, store).has_value());
    // flickering, it never settles
    for (int i = 0; i < 20; i++) {
        CHECK_FALSE(watch.Step(200 + i, i % 2 ? kTv : kHeadphones, game, store).has_value());
    }
}

TEST_CASE("calibration: the offer waits for the menus") {
    const Store store = HeadphonesAndTv();
    Game game = InMenus({12, 35});
    game.ready = false;
    SetupWatch watch;
    CHECK_FALSE(watch.Step(0, kTv, game, store).has_value());
    CHECK_FALSE(watch.Step(30, kTv, game, store).has_value());
    // the main menu
    game.ready = true;
    CHECK(watch.Step(31, kTv, game, store) == 1);

    // a change during a song
    watch = {};
    game.in_song = true;
    CHECK_FALSE(watch.Step(100, kTv, game, store).has_value());
    CHECK_FALSE(watch.Step(200, kTv, game, store).has_value());
    game.in_song = false;
    CHECK(watch.Step(201, kTv, game, store) == 1);

    // with a preset picked and waiting, what it applies decides
    watch = {};
    game.pending = "TV";
    CHECK_FALSE(watch.Step(300, kTv, game, store).has_value());
    CHECK_FALSE(watch.Step(310, kTv, game, store).has_value());
    game = InMenus({40, 80});
    CHECK_FALSE(watch.Step(311, kTv, game, store).has_value());
}

TEST_CASE("calibration: nothing to offer") {
    Game game = InMenus({40, 80});
    SetupWatch watch;
    // the matching preset is in use
    CHECK_FALSE(watch.Step(0, kTv, game, HeadphonesAndTv()).has_value());
    CHECK_FALSE(watch.Step(10, kTv, game, HeadphonesAndTv()).has_value());
    // two match
    Store two = HeadphonesAndTv();
    two.presets.push_back({"TV 2", {1, 1}, kTv});
    game = InMenus({12, 35});
    watch = {};
    CHECK_FALSE(watch.Step(0, kTv, game, two).has_value());
    CHECK_FALSE(watch.Step(10, kTv, game, two).has_value());
    // none are saved
    watch = {};
    CHECK_FALSE(watch.Step(0, kTv, game, {}).has_value());
    CHECK_FALSE(watch.Step(10, kTv, game, {}).has_value());
}
