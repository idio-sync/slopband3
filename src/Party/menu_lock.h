#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include "src/Input/instruments.h"

// Host mode's hold on the menus: while it's on, what the instruments and pads
// send reaches the game only where guests are meant to use them (the song
// itself, and picking a part and difficulty), and the host's page presses the
// menus' buttons instead. Apart from the SDK so it can be unit tested;
// party_input.cpp puts it between the controllers and the game's XInputGetState,
// the one place the game reads any pad's buttons.

namespace band3::party_queue {

// where the game is, as far as the instruments go
enum class Where {
    kMenus,       // anything not below
    kPartSelect,  // choosing parts and difficulties (part_difficulty_screen)
    kPlaying,     // a song under way
    kPaused,      // the song's pause menu, over it
};
Where WhereIs(std::string_view screen, bool gameplay, bool paused);

// whose instrument it is, as the game had it on its last frame
struct BandPlace {
    bool known = false;     // the game has said; until then, as if they're in the band
    bool joined = false;    // in the band
    bool choosing = false;  // their own panel is asking: a part, a difficulty, a profile
    bool can_back = false;  // red there goes back a step, not out of the song
    bool menu = false;      // their own panel is open, whatever it shows
};

struct LockRules {
    bool lock = false;           // off, everything passes
    bool players_join = true;    // Start joins the band at any time; held, it leaves
    bool players_pick = true;    // up, down and green reach the part select
    bool players_pause = false;  // Start pauses a song
    // The queue screen is over the menus. Start opens a player's own panel, at
    // its foot, and the panel takes everything while it's open.
    bool queue_screen = false;
};

// what the game is to read of a controller's state
input::Gamepad360 Filter(const input::Gamepad360& in, Where where, const LockRules& rules,
                         const BandPlace& place = {});

// Leaving the band: Start held this long. A press that began in the band never
// joins it again once it has left. Not thread safe.
class LeaveHold {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr Clock::duration kHold = std::chrono::seconds(2);
    // each read of one player's controller: true once, as the hold completes
    bool Update(bool start, bool may_leave, bool joined, Clock::time_point now);
    // Start isn't to reach the game
    bool Hide() const { return began_joined_; }

private:
    std::optional<Clock::time_point> since_;
    bool began_joined_ = false;
    bool done_ = false;
};

// a button of the host's remote ("up", "down", "left", "right", "green",
// "red", "yellow", "blue", "start", "back"); nullopt for any other
std::optional<uint16_t> RemoteButton(std::string_view name);

// The host's button presses, given to the game as one of its players': one at
// a time, each held long enough for a slow frame to see it. Not thread safe.
class Remote {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr uint32_t kPlayers = 4;
    static constexpr Clock::duration kHold = std::chrono::milliseconds(100);
    static constexpr Clock::duration kGap = std::chrono::milliseconds(80);
    static constexpr size_t kMaxWaiting = 8;
    // a player not read for this long isn't connected
    static constexpr Clock::duration kFresh = std::chrono::milliseconds(2000);

    // `player` 1-4, or 0 for the first connected. False with no such
    // controller connected, or too many presses waiting.
    // `joined`: who's in the band, chosen first for player 0.
    bool Press(int player, uint16_t buttons, Clock::time_point now,
               const std::array<bool, kPlayers>& joined = {});
    // For each read of a player's controller: the buttons to add to it
    uint16_t Update(uint32_t user, bool connected, Clock::time_point now);
    // the players with a controller, as last read
    std::array<bool, kPlayers> Connected(Clock::time_point now) const;

private:
    struct Waiting {
        uint32_t user = 0;
        uint16_t buttons = 0;
    };
    std::array<std::optional<Clock::time_point>, kPlayers> seen_{};
    std::array<Waiting, kMaxWaiting> queue_{};
    size_t waiting_ = 0;
    std::optional<Clock::time_point> since_;  // the first one's press began
    std::optional<Clock::time_point> queued_at_;
};

}  // namespace band3::party_queue
