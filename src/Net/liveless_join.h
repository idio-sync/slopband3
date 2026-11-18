#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Joining another player's Liveless game from outside the game's own menus:
// Liveless Rooms (a code the server found a game for) and Discord (a friend's
// game whose host said yes) both end here. The game only takes an invite once
// it's online, so a join made before then waits for the game's online socket,
// which online::GoOnline has the game open. Implemented in
// src/Hooks/liveless_join.cpp.
namespace band3::liveless_join {

// The game thread's NetDll_bind hook: the guest socket handle the game bound
// its online port with. The router's port mapping (port_mapping.h) hears of
// it: the port is mapped while the game is online.
void NoteGameSocket(uint32_t guest_handle);
// The NetDll_closesocket hook, any thread: a socket the game closed. The
// online one closing is the game leaving online (Play Locally, its players
// dropping out), or joining a game, which opens it again at once; the port
// mapping hears of that too.
void NoteSocketClosed(uint32_t guest_handle);

// The host socket of the game's online socket while it's open, none before the
// game goes online and again once it leaves Play Online and closes it. Any
// thread asks. (rexglue v0.11 port: none until band3 can reach the SDK's
// sockets again, see band3::sdk::NativeSocket.)
std::optional<uint64_t> GameSocket();
bool GameOnline();

// Joins the game at `address` (IPv4, network order) on `port`, as player 1
// accepting an invite to it (online::FakeInvite): at once when the game is
// online, else once it is, waiting up to 30 s for its online socket and a
// moment more for the overshell's register-online flow to finish. The caller
// has asked the game to go online (online::GoOnline). `who` starts the log
// lines ("rooms", "discord"). Returns an error, or empty; a join that waits
// and then can't go says why in GetStatus. Any thread.
std::string Join(uint32_t address, uint16_t port, std::string_view who);

struct Status {
    bool waiting = false;  // a join waiting for the game to go online
    std::string error;     // why the last join that waited didn't happen
};
Status GetStatus();

// A new join asked for (a code sent to the Rooms server): the last one's error
// no longer applies.
void ClearError();

// Ends a wait's thread, giving up its join. From online::Stop, while the
// kernel is still there.
void Stop();

}  // namespace band3::liveless_join
