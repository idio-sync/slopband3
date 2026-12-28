#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Discord song requests' protocol, version 1 (song_requests.h runs it): what
// band3 sends a request bot (band3-bot) and makes of its answers. JSON, UTF-8.
// Nothing here needs a network or the game.

namespace band3::requests {

inline constexpr uint16_t kDiscoveryPort = 21072;
inline constexpr int kProtocol = 1;

// ---- Discovery (UDP kDiscoveryPort)

// {"band3": 1, "want": "requests", "game_id": "<game_id>"}
std::string DiscoveryPacket(std::string_view game_id);

// a bot's answer to it: {"band3_bot": 1, "protocol": 1, "bot_id", "name", "url"}
struct Bot {
    std::string bot_id;
    std::string name;
    std::string url;  // http:// or https://, without a / at the end
};
// nullopt for anything but a protocol-1 answer with a bot ID and an http(s) URL
std::optional<Bot> ParseDiscoveryReply(std::string_view packet);

// "http://host:port" as band3 keeps it: trimmed, without the /s at its end;
// "" for anything that isn't an http:// or https:// URL with a host
std::string NormalizeServer(std::string_view url);

// ---- Pairing

// POST /api/v1/pair/start {"game_id", "name"}
std::string PairStartBody(std::string_view game_id, std::string_view name);
struct PairStart {
    std::string pair_id;
    std::string code;  // 4 digits
    int expires_in = 300;
};
// a 200's body; nullopt without a pair_id and a code
std::optional<PairStart> ParsePairStart(std::string_view body);

// POST /api/v1/pair/finish {"pair_id"}
std::string PairFinishBody(std::string_view pair_id);
struct PairFinish {
    enum class State {
        kWaiting,  // 202: nobody has typed the code yet
        kPaired,   // 200
        kExpired,  // 410: 5 minutes, or 5 wrong tries
        kFailed,   // anything else: `error` says what
    };
    State state = State::kFailed;
    std::string token;  // kPaired's
    std::string bot_id;
    std::string name;
    std::string error;
};
PairFinish ParsePairFinish(int status, std::string_view body);

// ---- Requests

// <server>/api/v1/requests?since=<since>
std::string RequestsUrl(std::string_view server, int64_t since);

struct Request {
    int64_t id = 0;
    std::string file_id;
    std::string title;
    std::string artist;
    std::string requested_by;
    int64_t requested_at = 0;
};

// GET /api/v1/requests' answer
struct Poll {
    int64_t cursor = 0;
    // in id order; ones without an id are left out
    std::vector<Request> requests;
    // how many the answer listed, the unusable too: kPollPage of them means
    // ask again at once
    size_t listed = 0;
    bool want_library = false;
    std::vector<std::string> want_art;  // at most kMaxArt, each a ValidShortname
};
inline constexpr size_t kPollPage = 50;
inline constexpr size_t kMaxArt = 20;
std::optional<Poll> ParsePoll(std::string_view body);

// what's become of a request on this game
enum class State {
    kQueued,
    kDownloading,
    kDone,       // downloaded
    kInLibrary,  // and the game has taken it in
    kHave,       // it was already in the content folders
    kFailed,
    kNotHosted,  // nowhere band3 downloads from
    kNoFolder,   // content_folders names no folder
};
std::string_view StateName(State state);
std::optional<State> StateFromName(std::string_view name);
// nothing more happens to a request in this state
bool Finished(State state);

// RhythmVerse didn't answer when requests were looked up on it: how long to
// leave it before asking again, by how many times in a row it hasn't. From half
// a minute (so the next poll, for a network that's still coming up) to 30.
int64_t LookUpAgainMs(int failures);

// <server>/api/v1/requests/<id>/status
std::string StatusUrl(std::string_view server, int64_t id);
// {"state", "received", "total", "error"}
std::string StatusBody(State state, int64_t received, int64_t total, std::string_view error);

// A request's state, sent again only when it changes, and `downloading` at
// most every kDownloadingGap ms (its progress changes all the time)
inline constexpr int64_t kDownloadingGap = 2000;
bool ShouldSend(std::optional<State> sent, int64_t sent_at_ms, State now, int64_t now_ms);

// ---- Library and art

// a song as /list_songs and /song_details give it
struct LibrarySong {
    std::string shortname;
    int32_t song_id = 0;
    std::string title;
    std::string artist;
    std::string album;
    std::string origin;
    std::string genre;
    int32_t year = 0;
    int32_t length_ms = 0;
    int32_t vocal_parts = 0;
    std::vector<std::pair<std::string, int32_t>> tiers;
};

// the songs' JSON array, as the upload's "songs"
std::string SongsJson(const std::vector<LibrarySong>& songs);
// the SHA-1 of SongsJson, in hex: the library's hash
std::string LibraryHash(const std::vector<LibrarySong>& songs);
// PUT /api/v1/library's body: {"hash", "songs"}
std::string LibraryBody(const std::vector<LibrarySong>& songs, std::string_view hash);

// shortnames as the game has them: letters, digits, _ and -, at most 64
bool ValidShortname(std::string_view shortname);
// <server>/api/v1/art/<shortname>; "" for a shortname that isn't ValidShortname
std::string ArtUrl(std::string_view server, std::string_view shortname);

// ---- What band3 keeps: band3_requests.json in the user data root

// a request taken from the bot whose last state the bot hasn't been sent
// yet, or that's still going
struct Active {
    int64_t id = 0;
    std::string file_id;
    std::string title;
    std::string artist;
    State state = State::kQueued;
    std::string error;    // kFailed's
    int32_t song_id = 0;  // once kDone: the game's song ID, to tell kInLibrary by (0 for none)
};
// {"bot_id": the bot the cursor is for, "name": its name, "since": the highest
// request id handled, "active": [requests to pick up at the next start]}
struct Cursor {
    std::string bot_id;
    std::string name;
    int64_t since = 0;
    std::vector<Active> active;
};
Cursor ParseCursor(std::string_view json);
std::string FormatCursor(const Cursor& cursor);

// ---- Settings

// a random version 4 UUID from 16 random bytes
std::string FormatUuid(const uint8_t (&bytes)[16]);

}
