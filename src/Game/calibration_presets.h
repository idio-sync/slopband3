#pragma once
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Calibration presets: the game's audio and video lag saved under a name, for
// a player who moves between headphones, a TV and a receiver, each with its
// own. Kept in <user data>/calibrations.toml, with the audio device, the
// display and the CRT output they were saved with, so band3 can say when
// what's plugged in goes with another preset than the one in use.
//
// The game has one calibration, in ProfileMgr, as two numbers that aren't the
// ones its Options show. Its sync offset is minus the whole video lag and its
// song offset what's left for the audio, and both have the console's own
// latencies (5 ms of audio, 22 of video) in them:
//
//   video lag = -(sync offset + platform video latency)
//   audio lag = -(song offset + sync offset + platform audio latency)
//
// Rock Band 3 Deluxe can change those latencies (its System Lag Offsets),
// which moves the numbers shown and not the timing. So a preset's numbers are
// kept against the console's, and compared and applied by their timing.
//
// This is the part without the game or the screen: src/Hooks/calibration.h
// reads and sets the game's, src/Launcher/calibration_keeper.h keeps the file
// and looks at the devices, src/Launcher/ui/calibration_screen.h shows them.

namespace band3::calibration {

// ProfileMgr's own two numbers, in milliseconds
struct Raw {
    float sync_offset = 0;
    float song_offset = 0;
};
// the latencies the game takes the console to have, as its constructor sets them
struct Platform {
    float audio = 5;
    float video = 22;
};
inline constexpr Platform kConsole{};

// a calibration as the game's Options show it, in milliseconds
struct Lag {
    double audio = 0;
    double video = 0;
};
Lag ToLag(const Raw& raw, const Platform& platform);
Raw ToRaw(const Lag& lag, const Platform& platform);
// `lag`, kept against the console's latencies, as the game shows it with `platform`
Lag Shown(const Lag& lag, const Platform& platform);

// the game's own screens go to 300 ms either way; past this it isn't a calibration
inline constexpr double kMaxLag = 500;
bool Sane(const Lag& lag);
// the same calibration: Deluxe steps by 1 ms, so this is only the floats' rounding
inline constexpr double kTolerance = 0.25;
bool Same(const Lag& a, const Lag& b);
// "12 ms": rounded as the game's Options round it
std::string LagText(double ms);

// what a calibration is for. A name that can't be told is empty.
struct Setup {
    std::string audio_device;
    std::string display;
    bool crt = false;
    bool operator==(const Setup&) const = default;
};

struct Preset {
    std::string name;
    // against the console's latencies
    Lag lag;
    Setup setup;
};
struct Store {
    std::vector<Preset> presets;
};

inline constexpr size_t kMaxNameLength = 32;
// `name` as it's kept: UTF-8, without control characters or space at its ends,
// kMaxNameLength characters at most
std::string CleanName(std::string_view name);
// "" or why a cleaned `name` can't be a preset's: empty, or another's (ignoring
// case) but `except`'s
std::string CheckName(std::string_view name, const Store& store, std::optional<size_t> except = {});
// a name to start from: what the setup plays through, numbered when taken
std::string SuggestName(const Setup& setup, const Store& store);
std::optional<size_t> Find(const Store& store, std::string_view name);

// "" or why it can't be read. A preset without a usable name, or whose
// numbers aren't a calibration's, is left out and named in `dropped`.
std::string ParseStore(std::string_view toml, Store& out, std::vector<std::string>* dropped = nullptr);
std::string FormatStore(const Store& store);

struct LoadResult {
    Store store;
    // the file couldn't be read: why, and where it was kept (empty if it
    // couldn't be moved)
    std::string problem;
    std::filesystem::path broken;
    std::vector<std::string> dropped;
};
LoadResult LoadStore(const std::filesystem::path& user_data, std::string_view stamp);
// "" or why not; written whole (a .tmp, then renamed over the old)
std::string SaveStore(const std::filesystem::path& user_data, const Store& store);

// Whether a preset saved with `saved` goes with `now`: the CRT output as it
// was, and no part known on both sides that differs. A name that's missing on
// either side says nothing, and with nothing left to go by it doesn't match.
bool Matches(const Setup& saved, const Setup& now);
// the preset that goes with `now`, when exactly one does
std::optional<size_t> Matching(const Store& store, const Setup& now);

// why a preset picked now waits
enum class Hold {
    kNone,
    // the game hasn't read its options yet: it would put its own back
    kStarting,
    kSong,
    // the game's own calibration is up: leaving it puts back what it started with
    kCalibrating,
};

// The game, as src/Hooks/calibration.h last saw it.
struct Game {
    // it has read its saved options and its menus are up
    bool ready = false;
    bool in_song = false;
    bool calibrating = false;
    Raw raw;
    Platform platform;
    // the preset picked and not applied yet
    std::optional<std::string> pending;

    // against the console's latencies, as presets are kept
    Lag Current() const { return ToLag(raw, kConsole); }
};
Hold HoldFor(const Game& game);
// whether the game's screen `name` is one of its calibration's
bool IsCalibrationScreen(std::string_view name);

// Decides when to say that a preset goes with what's plugged in: once for
// each change, after it has settled (HDMI devices come and go as displays
// sleep), and for what band3 starts with. During a song, or while a preset
// waits to be applied, it's kept until after.
class SetupWatch {
public:
    static constexpr double kSettle = 5;
    // the preset to offer now, if one; `now` in seconds
    std::optional<size_t> Step(double now, const Setup& setup, const Game& game, const Store& store);

private:
    std::optional<Setup> seen_;
    double since_ = 0;
    // seen_ has been answered
    bool decided_ = false;
    // the last setup answered
    std::optional<Setup> answered_;
};

}  // namespace band3::calibration
