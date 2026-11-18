#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The launcher hub's model, apart from drawing it: its menu, and the facts
// its status card reads cheaply before the game starts (Deluxe's version
// from the game data, the last song played from the score history, each
// controller's icon). Pure.

namespace band3::launcher::ui {

enum class HubItem {
    kFindGame,
    kPlay,
    kSettings,
    kMusicVideos,
    kTestControllers,
    // a newer nightly that can't install itself: opens its page
    kGetUpdate,
    // a newer nightly that can: downloads and installs it, then restarts
    kUpdateNow,
    // beside Update now: its page, for what's new in it
    kOpenReleasePage,
    kReportBug,
    kQuit
};

struct HubEntry {
    HubItem item;
    // greyed: Play while the game can't be found
    bool enabled = true;
};

// what the hub offers while a newer nightly is out (src/Net/update_check.h)
enum class UpdateOffer {
    kNone,
    // Get update, which opens its page: it can't install itself (WhyNoInstall)
    kPage,
    // Update now, then Open release page
    kInstall,
};

// the menu: Play first, or Find Rock Band 3 first (and Play greyed) when the
// game data folder doesn't hold the game; the update's items while a newer
// nightly is out, then Report a Bug and Quit. Play is greyed too while
// `play_ok` is false: an update was cut off and couldn't be undone.
std::vector<HubEntry> HubMenu(bool game_found, UpdateOffer update = UpdateOffer::kNone, bool play_ok = true);
std::string_view HubItemName(HubItem item);

// what decides whether a newer nightly can install itself over this build
struct InstallFacts {
    // GitHub said it's ahead of this build (Release::confirmed)
    bool confirmed = false;
    // its zip has a SHA-256 to check the download against (Release::asset)
    bool asset = false;
    // MayInstall: a build for processors without AVX2 never installs the AVX2 one
    bool may_install = false;
    // the running executable has its own name (update::ExecutableName): a
    // renamed one isn't in the build's list of files, so the swap would leave
    // it and put another beside it
    bool named_right = false;
    // no other band3 runs from this folder: renaming its files from under it
    // succeeds on Windows, so the swap would go through while it runs
    bool only_instance = false;
    // band3's folder can be written to (update::Writable)
    bool writable = false;
};
// "" when it can (Update now); otherwise the line the hub shows under Get
// update saying why it only opens the page
std::string WhyNoInstall(const InstallFacts& facts);

// the update box's line while it downloads: "Downloading the 2026-11-17
// nightly: 12.3 of 34.5 MB", in tenths of a megabyte (1,000,000 bytes),
// rounded down; just its size until anything's received
std::string DownloadingLine(std::string_view date, int64_t received, int64_t total);

// a reason as the update's functions give it ("the download was cancelled")
// as a box's line: a capital first letter and a full stop
std::string AsSentence(std::string_view reason);

// the version Deluxe's dx/locale/gen/dx_version.dtb (decrypted) gives as
// rb3dx_version: "r1736" of "r1736+84a0b08"; nullopt without one
std::optional<std::string> DeluxeVersion(std::span<const uint8_t> dtb);

struct Played {
    std::string title;
    std::string artist;
};
// the song the score history's last whole line is of; `tail` is the end of
// score_history.jsonl, its first line possibly cut
std::optional<Played> LastPlayed(std::string_view tail);

// a path as wide as `max` allows by `width` (the card's, and the Settings
// rows'): its drive (or root) and as many of its last folders as fit, an
// ellipsis between; the end of the last folder alone when even that's too wide
std::string ShortPath(std::string_view path, float max, const std::function<float(std::string_view)>& width);

// a count with thousands separators: 1,612
std::string Thousands(size_t n);

// a cell of rb3_icons' 4x4 sheet: bass, guitar, drums, keys; the pro ones;
// the microphones
struct IconCell {
    int column = 0;
    int row = 0;
    bool operator==(const IconCell&) const = default;
};
inline constexpr IconCell kVocalsIcon{0, 2};
// an instrument's icon by the XInput subtype it reports; nullopt for a gamepad
std::optional<IconCell> IconFor(uint8_t sub_type);

}
