#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include "src/Net/discord_join.h"
#include "src/Net/events.h"

// Discord Rich Presence over Discord's local IPC (the discord-ipc named pipe on
// Windows, a unix socket elsewhere). All Discord I/O runs on a background thread,
// so the game thread only ever hands over the latest state.
//
// With discord_join on as well, the same connection carries Ask to Join
// (discord_join.h): while this game can be joined, its activity offers friends
// a join secret; a friend's request waits in a queue the overlay
// (the in-game dialog's request box, src/Launcher/ingame_settings_dialog.h)
// answers, and a join Discord hands this game goes
// through Liveless (liveless_join.h).

namespace band3::discord {

// true once Start() has launched the worker ([discord] enabled at startup)
bool Enabled();

// starts the worker when [discord] enabled is set, showing the menus presence
void Start();

// clears the presence and stops the worker
void Stop();

void SetMenus();
void SetPlaying(std::string title, std::string artist, const events::BandInfo& band);

// Ask to Join. The game thread's frame hook reports how many players are in
// the band while JoinActive() (cheap to ask); the overlay and the harness read
// the status and answer the oldest request (accept or decline) by its user ID,
// which the worker then acts on. Answer returns an error, or empty. Any thread.
bool JoinActive();
void NoteBandSize(int players);
discord_join::Status JoinStatus();
std::string Answer(const std::string& user_id, bool accept);

// formatting, exposed for testing (discord_format.cpp, which needs nothing of the game)
namespace detail {

struct Presence {
    bool playing = false;
    std::string title;
    std::string artist;
    std::string band;    // e.g. "Guitar (Expert) · Drums (Hard)"
    int64_t start = 0;   // unix seconds when the song started
};

// valid UTF-8 is kept; anything else is treated as Latin-1 and converted
std::string ToUtf8(std::string_view text);

// cuts to at most max_chars code points without splitting a UTF-8 sequence
std::string Truncate(std::string_view utf8, size_t max_chars);

std::string BandText(const events::BandInfo& band);

// SET_ACTIVITY command; clear = true sends no activity, which removes the
// presence. With a party (the host can be joined) the activity offers it and
// its join secret, which shows friends Ask to Join; without one it has neither,
// which takes the button away.
std::string ActivityJson(const Presence& presence, uint32_t pid, uint64_t nonce, bool clear = false,
                         const discord_join::Party* party = nullptr);

// SUBSCRIBE to an event (ACTIVITY_JOIN, ACTIVITY_JOIN_REQUEST)
std::string SubscribeJson(std::string_view event, uint64_t nonce);
// the host's answers to a join request: SEND_ACTIVITY_JOIN_INVITE (yes) and
// CLOSE_ACTIVITY_REQUEST (no)
std::string InviteJson(std::string_view user_id, uint64_t nonce);
std::string CloseRequestJson(std::string_view user_id, uint64_t nonce);

// IPC frame: little-endian opcode and length, then the JSON payload
std::string Frame(uint32_t opcode, std::string_view json);

}

}
