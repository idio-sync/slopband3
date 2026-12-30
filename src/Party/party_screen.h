#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The party queue on the game's own screen, for a party with no other: how to
// join, who's playing and who's next. What it says and when, apart from ImGui
// so it can be unit tested; src/Launcher/ui/party_board.h draws it.

namespace band3::party_queue {

enum class ScreenKind {
    kNone,
    kBoard,   // the queue screen: over the song list and old results
    kCorner,  // a code and the next song, beside the game
};
// where kCorner goes: under the score is clear of three highways and the vocals
enum class ScreenSpot { kOff, kScore, kTopLeft, kTopRight, kBottomLeft, kBottomRight };
inline constexpr int kScreenSpots = 6;

struct ScreenRules {
    bool board = true;
    ScreenSpot spot = ScreenSpot::kScore;
    int size = 1;  // the corner's code: 0 small, 1 medium, 2 large
};

struct ScreenNow {
    std::string_view screen;  // the last one with a name
    bool in_song = false;     // Party's: not at the results
    bool results = false;
    bool locked = false;       // the host has the menus
    bool queued = false;       // a song is waiting
    std::optional<bool> forced;  // the host put the queue screen up, or took it down
    bool failed = false;       // starting a song did: the host needs to
    double results_s = 0;      // how long they've been up
    double since_menus_s = 1e9;  // the host's last press of a menu button
};
// the results are the players' to look at first, for this long
inline constexpr double kResultsFirst = 12;
// the host is working the menus, for this long after a press
inline constexpr double kStepAside = 12;
ScreenKind WhatToShow(const ScreenNow& now, const ScreenRules& rules);

struct ScreenPlayer {
    std::string part, name;
    std::string difficulty;  // "Hard", or empty
};
struct ScreenSong {
    std::string title, artist;
    std::vector<ScreenPlayer> players;
    std::string free;  // "bass, drums": parts nobody's on
    int wait_s = 0;    // about how long until it, past the first song's own wait
    std::string shortname;
};
struct ScreenInfo {
    ScreenKind kind = ScreenKind::kNone;
    ScreenSpot spot = ScreenSpot::kScore;
    int size = 1;
    std::string url;             // empty when no phone can reach it
    std::string wifi, password;  // band3's own network, while phones can join it
    bool soon = false;           // the song playing is nearly over: the next players get ready
    bool can_join = false;       // Start joins the band, and held, leaves it
    bool over_scene = false;     // the song list is hidden: the menus' scene is behind
    // The players' own open panels, from the left: how far down a 720 high screen
    // each starts, 0 for a closed one
    std::array<int, 4> panel_tops{};
    std::string waiting_for;     // the song waits for these to close their panels
    std::optional<int> starts_s;  // the first song starts by itself in this long, 0 now
    bool held = false;            // none starts until the host starts one
    std::vector<ScreenSong> next;
    int more = 0;  // songs after those
};

}  // namespace band3::party_queue
