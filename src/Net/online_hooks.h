#pragma once
#include <cstdint>
#include <string>

namespace band3::online {

// Reads the gocentral and liveless settings and turns on what they need, as
// RB3Enhanced does on a console with Xbox Live blocked. Call before the game
// runs.
void Start();

// Ends what Start began that runs on threads of its own (the Liveless Rooms
// client, and the port mapping, which it deletes from the router). Call when
// the window closes or at shutdown, before the test server stops and the
// kernel goes.
void Stop();

// Set by Start, for the hooks:
// players count as signed in to Live, and Quazal skips Live's security
bool LiveSpoofed();
// Rock Central goes to GoCentral
bool GoCentral();
// GoCentral is on with gocentral_song_names: the game's hooks tell
// NoteSong each song as it starts, and ScoresUploading when the game is about
// to upload its scores, which sends that song's name (song_names.h)
bool SongNamesOn();
void NoteSong(int32_t id, const std::string& title, const std::string& artist);
void ScoresUploading();
// online sessions go straight to another player
bool Liveless();

// Liveless: the port of the game to join (from liveless_connect), the port
// this game plays on (liveless_port), both in host order, and this PC's
// address as others reach it, IPv4 in network order.
uint16_t LivelessJoinPort();
uint16_t LivelessPort();
uint32_t LivelessExternalAddress();

// Liveless: this PC's public address as band3 knows it, IPv4 in network
// order: liveless_external_ip when it's set, else the address the Liveless
// Rooms server saw this PC at, else the router's (asked at start, before the
// game is online, or told with the mapping); 0 when there's none. Never this PC's address on the local network, which
// players elsewhere can't reach. `source`, when given, is set to where it came
// from ("setting", "rooms server", "port mapping"). Any thread; never locks
// (the game thread's XNetGetTitleXnAddr asks it).
uint32_t KnownPublicAddress(const char** source = nullptr);

// Liveless: makes `host`:`port` the game to join from now on, as
// liveless_connect does at launch; false if guest memory ran out.
bool SetLivelessJoin(const std::string& host, uint16_t port);

// Liveless: has the game accept an invite to the game at `host`:`port`, as
// the console does when the player accepts one from the guide: it's told of
// the invite (XN_LIVE_INVITE_ACCEPTED, for player 1), its
// XInviteGetAcceptedInfo then reads one for that game, and the join goes
// there. `force_flag` also sets the BandUI's "joined through an invite" flag
// first. Returns an error, or empty.
std::string FakeInvite(const std::string& host, uint16_t port, bool force_flag);

// Liveless: takes the game online as Play Online in player 1's overshell
// does (with Rock Band 3 Deluxe, refused with its warning when slots aren't
// the standard four), for a join made before the player went online. Returns
// an error, or empty once the game was asked; going online then takes a
// moment, and may still not happen (the warning, no player in a slot). Not
// during a song. Any thread but the game's: it waits for the next frame.
std::string GoOnline();

// The address RB3Enhanced's session search hands the game for the game to
// join (192.0.2.1, reserved for documentation), which Quazal then looks up by
// name; band3 sends it to the real one. Network order.
inline constexpr uint32_t kJoinStandIn = 0x010200C0;
inline constexpr const char* kJoinStandInName = "192.0.2.1";

}
