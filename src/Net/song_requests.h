#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include "song_requests_protocol.h"

// Discord song requests: band3's side of a band3-bot (song_requests_protocol.h
// has the protocol). On a thread of its own, band3 looks for request bots on
// the local network (UDP broadcasts on kDiscoveryPort), pairs with one when
// the player asks in Settings > Other Apps (the bot gives a code, someone types it
// in Discord), and then asks the paired bot for new requests every minute:
// each is downloaded from RhythmVerse (song_downloads.h's QueueDownload), and
// its progress reported back. With requests_share_library it also sends the
// bot the game's song list, when that changes and the game isn't in a song,
// and album art when the bot asks for it.
//
// The pairing (requests_server, requests_token, requests_bot_id) and the
// game's ID (requests_game_id) are saved to band3.toml here, as they change;
// how far through the bot's requests this game is goes in band3_requests.json
// in the user data root. The token is never shown or logged.

namespace band3::requests {

// Starts the thread, once (again does nothing): discovery and pairing from
// now, for the launcher's settings too; requests only after GameStarted.
// `config_path` is band3.toml.
void Start(const std::filesystem::path& config_path);
// the game is running: requests are polled for, and downloaded
void GameStarted();
void Stop();

struct FoundBot {
    Bot bot;
    int64_t seen = 0;  // seconds since 1970
};

struct Status {
    bool running = false;
    bool enabled = false;  // requests_enabled
    // every bot that answered this session, the paired one too
    std::vector<FoundBot> bots;

    enum class Pairing {
        kIdle,
        kStarting,  // asking the bot for a code
        kWaiting,   // showing the code, waiting for someone to type it
        kPaired,    // just now
        kExpired,
        kFailed,
    };
    Pairing pairing = Pairing::kIdle;
    std::string pairing_bot;  // the name of the bot being paired with
    std::string code;
    std::string pairing_error;

    // requests_server and requests_token are set
    bool paired = false;
    std::string server;
    std::string bot_id;
    std::string bot_name;  // as the bot or its pairing said; may be empty
    int64_t last_contact = 0;  // seconds since 1970; 0 for none this session
    std::string last_error;
    // the bot answered 401 and the token was cleared
    bool dropped = false;

    int64_t since = 0;
    std::vector<Active> active;
    size_t library_songs = 0;  // in the last list read from the game
    std::string library_hash;
    int64_t library_sent = 0;  // when the bot was last sent it; 0 for not this session
    size_t art_sent = 0;
};
Status Current();
std::string_view PairingName(Status::Pairing pairing);

// the settings are showing the requests' rows, for `seconds` more: look for
// bots now and then (every 10 s while they show), and keep a pairing going
void Look(int seconds = 15);
// asks this bot (found by discovery) for a pairing code, or with no bot ID
// the bot at `url` (one typed in, which broadcasts may not reach); "" or why not
std::string Pair(std::string_view bot_id, std::string_view url = {});
void CancelPairing();
// forgets the pairing here (the bot keeps the game until it's unpaired in Discord)
void Unpair();

// What the thread last saved to band3.toml, for the settings to take into
// what they save; `generation` goes up with each change
struct Saved {
    uint64_t generation = 0;
    std::string server;
    std::string token;
    std::string bot_id;
    std::string game_id;
};
Saved SavedSettings();

// for the test harness's `requests`: the status as JSON, without the token
std::string StatusJson();

}
