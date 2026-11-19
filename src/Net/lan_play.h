#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "src/Net/lan_play_protocol.h"

// LAN Play: band3s on one network find each other without a code or a server.
// While Liveless is on, one thread here holds the discovery socket (UDP
// kDiscoveryPort, shared by every band3 on the PC) and this game's clock socket
// (its own port, carried in the announcement for the clock channel). Once a
// second it announces this game, if it's online with room in its band, no song
// playing and not in another game's band (lan_play_protocol.h's
// WhyNotAnnouncing), to the broadcasts of the networks with a private address
// only (AnnounceTargets); it keeps the hosts it hears in a HostList. Joining one is Liveless's own join
// (liveless_join.h), so the host needs nothing but to be online.
//
// The sockets and the thread are src/Net/lan_play.cpp's; the game's side (what
// GameInfo says, the join) is src/Hooks/lan_play.cpp's.
namespace band3::lan {

struct Status {
    bool running = false;      // Start ran and the discovery socket is open
    bool announcing = false;   // the last second's announcement went out
    // why it didn't (WhyUnannounced; kNone while announcing), and the name the
    // game goes by in it (player 1's), as of the last second's check
    Unannounced unannounced = Unannounced::kOffline;
    std::string name;
    std::vector<HostEntry> hosts;
    // in another game's band (JoinState), and that game's address, network order
    bool joined_other = false;
    uint32_t joined_address = 0;
    // why it isn't running (the discovery port taken), or empty
    std::string error;
};

// From online::Start, when liveless is on: opens the sockets and starts the
// thread, which asks `game_info` once a second (any thread may answer it).
void Start(std::function<GameInfo()> game_info);
// From online::Stop, before the kernel goes: game_info's answers need it.
void Stop();
bool Running();
Status GetStatus();

// Joins the host heard with `session` as Liveless's join does (taking the game
// online first if it isn't), and marks this game a LAN guest. An error, or
// empty. Any thread but the game's. Implemented in src/Hooks/lan_play.cpp.
std::string Join(uint64_t session);
// Joined from the LAN list, and still in that band
bool IsLanGuest();
// This game's clock socket's port, host order; 0 while LAN Play isn't running
uint16_t ClockPort();
// A join this game made by another way (a Rooms code, Discord, the search's
// liveless_connect), to `address` (network order): it stops announcing until it
// leaves online. Any thread.
void NoteJoinedOther(uint32_t address);
// The game heard its join was turned away (JoinResultMsg, liveless.cpp): it's
// in no other band, so it's announced again. Any thread.
void NoteJoinFailed();

// For Join: the host heard with `session`, if it's still listed
std::optional<HostEntry> FindHost(uint64_t session);
// For Join: a join from the LAN list to `address` went ahead; the host's clock
// socket is on `clock_port` (host order, from its announcement)
void NoteLanJoin(uint32_t address, uint16_t clock_port);

// The clock channel (stage 2). A LAN guest that doesn't play its own audio
// (lan_guest_audio off) asks its host's clock socket the time 10 times a second;
// every game answers a private address's requests with its own song time, so any
// game can be a host. While the host answers (a reply in the last kHostQuietUs:
// WhyNotListening) the guest listens to it: it's muted, and its ClockEstimate and
// Follower (lan_clock.h) run each frame of its song, with Follower::kLanGuestSlew,
// kLanGuestJumpHoldMs and kLanGuestMaxFirstJumpMs, and the hook adds the
// follower's correction to the song time the game's tracks and judging read, so
// the guest's song runs at the host's as its speakers play it. Before the first
// reply, 5 s after the last, and for a song whose first jump was refused (the
// host's song seconds away), it plays as in stage 1: its own sound and clock.
//
// Song times are in the audio's domain (Game::Poll's de-jitter input less
// GetSongToTaskMgrMs: src/Hooks/lan_play.cpp), so neither game's de-jitter
// offset gets into the comparison.
struct ClockStatus {
    // a LAN guest listening to its host: muted, following its clock
    bool following = false;
    // while it isn't, why (WhyNotListening)
    std::string why_not;
    // ClockEstimate's: the host's clock minus this one's, and the round trip
    std::optional<int64_t> offset_us, rtt_us;
    // the follower's error, as the last whole second's mean (WindowMean), and
    // the song's largest such mean, after its first jump; ms
    double error_ms = 0, worst_ms = 0;
    int jumps = 0;
    // no reply for 2 s (or none yet): the follower is fed the host not playing
    bool stale = true;
    // the last frame followed: a song on both sides, the audio started
    bool playing = false;
    // what the follower adds to the song time, and the song's start skew:
    // this game's song time minus its target at the song's first jump
    double correction_ms = 0;
    std::optional<double> start_skew_ms;
};
ClockStatus GetClockStatus();
// What the hook adds to the game's song time now, ms: the follower's correction
// on a LAN guest listening to its host once its song's first jump is made (held
// through a pause or a host quiet for under kHostQuietUs), else 0
double Correction();
// A LAN guest listening to its host (ClockStatus::following), while LAN Play runs:
// its mix is silenced (src/Hooks/groovy_audio.cpp) so its players hear the host's
// speakers. Any thread, without a lock (the audio thread's).
bool MuteGuest();
// The clock channel's time: this PC's monotonic clock, µs
int64_t NowUs();
// From the game thread, each frame of a song, at Game::Poll's de-jitter with its
// time on entry (NowUs): the song's time in the audio's domain, whether it plays
// (not paused, the audio started), and the audio lag. Publishes it for this
// game's guests and, on a following LAN guest, runs the follower.
void SongFrame(int64_t now_us, double song_ms, bool playing, double audio_lag_ms);
// A song loaded (Game's constructor), finished (MetaPerformer::
// TriggerSongCompletion) or left (Game's destructor): the follower starts over
// at the start; the song's log line comes at its finish, or as it's left if it
// never finished
void SongStarted();
void SongCompleted();
void SongEnded();

// What the game says of itself (src/Hooks/lan_play.cpp), for Start
GameInfo CurrentGameInfo();

}  // namespace band3::lan
