#include "song_requests_protocol.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <span>
#include "http_request.h"
#include "json.h"
#include "rhythmverse.h"
#include "sha1.h"

namespace band3::requests {

namespace {

using http::JsonString;

constexpr std::pair<State, std::string_view> kStates[] = {
    {State::kQueued, "queued"},       {State::kDownloading, "downloading"},
    {State::kDone, "done"},           {State::kInLibrary, "in_library"},
    {State::kHave, "have"},           {State::kFailed, "failed"},
    {State::kNotHosted, "not_hosted"}, {State::kNoFolder, "no_folder"},
};

int64_t Whole(const json::Value& value) {
    const double d = value.Number(0);
    return std::isfinite(d) && std::abs(d) < 9e15 ? static_cast<int64_t>(d) : 0;
}

std::string Join(std::string_view server, std::string_view path) {
    std::string out(server);
    while (!out.empty() && out.back() == '/') out.pop_back();
    return out + std::string(path);
}

}  // namespace

std::string DiscoveryPacket(std::string_view game_id) {
    return "{\"band3\":1,\"want\":\"requests\",\"game_id\":" + JsonString(game_id) + "}";
}

std::string NormalizeServer(std::string_view url) {
    while (!url.empty() && (url.front() == ' ' || url.front() == '\t')) url.remove_prefix(1);
    while (!url.empty() && (url.back() == ' ' || url.back() == '\t' || url.back() == '/')) {
        url.remove_suffix(1);
    }
    size_t scheme = 0;
    if (url.starts_with("http://")) {
        scheme = 7;
    } else if (url.starts_with("https://")) {
        scheme = 8;
    } else {
        return {};
    }
    const std::string_view host = url.substr(scheme, url.find_first_of("/?#", scheme) - scheme);
    if (host.empty() || host.front() == ':') return {};
    // no spaces or control characters anywhere: it goes into a request line
    if (std::ranges::any_of(url, [](char c) { return static_cast<unsigned char>(c) <= 0x20; })) return {};
    return std::string(url);
}

std::optional<Bot> ParseDiscoveryReply(std::string_view packet) {
    const auto reply = json::Parse(packet);
    if (!reply || !reply->IsObject()) return std::nullopt;
    if (Whole((*reply)["band3_bot"]) != 1 || Whole((*reply)["protocol"]) != kProtocol) return std::nullopt;
    Bot bot;
    bot.bot_id = (*reply)["bot_id"].Text();
    bot.name = (*reply)["name"].Text();
    bot.url = NormalizeServer((*reply)["url"].Text());
    if (bot.bot_id.empty() || bot.bot_id.size() > 128 || bot.url.empty()) return std::nullopt;
    if (bot.name.empty()) bot.name = "band3-bot";
    if (bot.name.size() > 100) bot.name.resize(100);
    return bot;
}

std::string PairStartBody(std::string_view game_id, std::string_view name) {
    return "{\"game_id\":" + JsonString(game_id) + ",\"name\":" + JsonString(name) + "}";
}

std::optional<PairStart> ParsePairStart(std::string_view body) {
    const auto reply = json::Parse(body);
    if (!reply) return std::nullopt;
    PairStart start;
    start.pair_id = (*reply)["pair_id"].Text();
    start.code = (*reply)["code"].Text();
    if (const int64_t expires = Whole((*reply)["expires_in"]); expires > 0) {
        start.expires_in = static_cast<int>(std::min<int64_t>(expires, 3600));
    }
    if (start.pair_id.empty() || start.code.empty() || start.code.size() > 16) return std::nullopt;
    return start;
}

std::string PairFinishBody(std::string_view pair_id) {
    return "{\"pair_id\":" + JsonString(pair_id) + "}";
}

PairFinish ParsePairFinish(int status, std::string_view body) {
    PairFinish finish;
    const auto reply = json::Parse(body);
    const std::string state = reply ? (*reply)["state"].Text() : std::string();
    if (status == 202 || (status == 200 && state == "waiting")) {
        finish.state = PairFinish::State::kWaiting;
    } else if (status == 410 || state == "expired") {
        finish.state = PairFinish::State::kExpired;
    } else if (status == 200 && reply) {
        finish.token = (*reply)["token"].Text();
        finish.bot_id = (*reply)["bot_id"].Text();
        finish.name = (*reply)["name"].Text();
        if (state == "paired" && !finish.token.empty()) {
            finish.state = PairFinish::State::kPaired;
        } else {
            finish.error = "the bot's answer had no token";
        }
    } else {
        finish.error = status ? "the bot answered " + std::to_string(status) : "no answer";
    }
    return finish;
}

std::string RequestsUrl(std::string_view server, int64_t since) {
    return Join(server, "/api/v1/requests?since=" + std::to_string(std::max<int64_t>(since, 0)));
}

std::optional<Poll> ParsePoll(std::string_view body) {
    const auto reply = json::Parse(body);
    if (!reply || !reply->IsObject() || !(*reply)["requests"].IsArray()) return std::nullopt;
    Poll poll;
    poll.cursor = Whole((*reply)["cursor"]);
    for (const json::Value& item : (*reply)["requests"].Items()) {
        poll.listed++;
        Request r;
        r.id = Whole(item["id"]);
        r.file_id = item["file_id"].Text();
        r.title = item["title"].Text();
        r.artist = item["artist"].Text();
        r.requested_by = item["requested_by"].Text();
        r.requested_at = Whole(item["requested_at"]);
        if (r.id <= 0) continue;
        poll.requests.push_back(std::move(r));
    }
    std::ranges::stable_sort(poll.requests, {}, &Request::id);
    poll.want_library = (*reply)["want_library"].Bool(false);
    for (const json::Value& item : (*reply)["want_art"].Items()) {
        if (poll.want_art.size() == kMaxArt) break;
        std::string shortname = item.Text();
        if (ValidShortname(shortname) && std::ranges::find(poll.want_art, shortname) == poll.want_art.end()) {
            poll.want_art.push_back(std::move(shortname));
        }
    }
    return poll;
}

std::string_view StateName(State state) {
    for (const auto& [s, name] : kStates) {
        if (s == state) return name;
    }
    return "failed";
}

std::optional<State> StateFromName(std::string_view name) {
    for (const auto& [s, n] : kStates) {
        if (n == name) return s;
    }
    return std::nullopt;
}

bool Finished(State state) {
    return state != State::kQueued && state != State::kDownloading && state != State::kDone;
}

int64_t LookUpAgainMs(int failures) {
    constexpr int64_t kFirst = 30 * 1000;
    constexpr int64_t kMost = 30 * 60 * 1000;
    return std::min(kFirst << std::clamp(failures - 1, 0, 10), kMost);
}

std::string StatusUrl(std::string_view server, int64_t id) {
    return Join(server, "/api/v1/requests/" + std::to_string(id) + "/status");
}

std::string StatusBody(State state, int64_t received, int64_t total, std::string_view error) {
    return "{\"state\":" + JsonString(StateName(state)) + ",\"received\":" + std::to_string(received) +
           ",\"total\":" + std::to_string(total) + ",\"error\":" + JsonString(error) + "}";
}

bool ShouldSend(std::optional<State> sent, int64_t sent_at_ms, State now, int64_t now_ms) {
    if (!sent) return true;
    if (now == State::kDownloading) {
        return *sent != State::kDownloading || now_ms - sent_at_ms >= kDownloadingGap;
    }
    return *sent != now;
}

std::string SongsJson(const std::vector<LibrarySong>& songs) {
    std::string out = "[";
    for (const LibrarySong& s : songs) {
        if (out.size() > 1) out += ',';
        out += "{\"shortname\":" + JsonString(s.shortname) + ",\"song_id\":" + std::to_string(s.song_id) +
               ",\"title\":" + JsonString(s.title) + ",\"artist\":" + JsonString(s.artist) +
               ",\"album\":" + JsonString(s.album) + ",\"origin\":" + JsonString(s.origin) +
               ",\"genre\":" + JsonString(s.genre) + ",\"year\":" + std::to_string(s.year) +
               ",\"length_ms\":" + std::to_string(s.length_ms) +
               ",\"vocal_parts\":" + std::to_string(s.vocal_parts) + ",\"tiers\":{";
        for (size_t i = 0; i < s.tiers.size(); i++) {
            if (i) out += ',';
            out += JsonString(s.tiers[i].first) + ":" + std::to_string(s.tiers[i].second);
        }
        out += "}}";
    }
    return out + "]";
}

std::string LibraryHash(const std::vector<LibrarySong>& songs) {
    const std::string text = SongsJson(songs);
    const auto digest = net::Sha1(std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    for (const uint8_t b : digest) {
        out += kHex[b >> 4];
        out += kHex[b & 15];
    }
    return out;
}

std::string LibraryBody(const std::vector<LibrarySong>& songs, std::string_view hash) {
    return "{\"hash\":" + JsonString(hash) + ",\"songs\":" + SongsJson(songs) + "}";
}

bool ValidShortname(std::string_view shortname) {
    if (shortname.empty() || shortname.size() > 64) return false;
    return std::ranges::all_of(shortname, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
               c == '-';
    });
}

std::string ArtUrl(std::string_view server, std::string_view shortname) {
    if (!ValidShortname(shortname)) return {};
    return Join(server, "/api/v1/art/" + std::string(shortname));
}

Cursor ParseCursor(std::string_view text) {
    Cursor cursor;
    const auto value = json::Parse(text);
    if (!value) return cursor;
    cursor.bot_id = (*value)["bot_id"].Text();
    cursor.name = (*value)["name"].Text();
    cursor.since = std::max<int64_t>(Whole((*value)["since"]), 0);
    for (const json::Value& item : (*value)["active"].Items()) {
        Active a;
        a.id = Whole(item["id"]);
        a.file_id = item["file_id"].Text();
        a.title = item["title"].Text();
        a.artist = item["artist"].Text();
        a.error = item["error"].Text();
        a.song_id = static_cast<int32_t>(std::clamp<int64_t>(Whole(item["song_id"]), 0, INT32_MAX));
        const auto state = StateFromName(item["state"].Text());
        if (a.id <= 0 || !state) continue;
        a.state = *state;
        cursor.active.push_back(std::move(a));
    }
    return cursor;
}

std::string FormatCursor(const Cursor& cursor) {
    std::string out = "{\"bot_id\":" + JsonString(cursor.bot_id) + ",\"name\":" + JsonString(cursor.name) +
                      ",\"since\":" + std::to_string(cursor.since) + ",\"active\":[";
    for (size_t i = 0; i < cursor.active.size(); i++) {
        const Active& a = cursor.active[i];
        if (i) out += ',';
        out += "{\"id\":" + std::to_string(a.id) + ",\"file_id\":" + JsonString(a.file_id) +
               ",\"title\":" + JsonString(a.title) + ",\"artist\":" + JsonString(a.artist) +
               ",\"state\":" + JsonString(StateName(a.state)) + ",\"error\":" + JsonString(a.error) +
               ",\"song_id\":" + std::to_string(a.song_id) + "}";
    }
    return out + "]}\n";
}

std::string FormatUuid(const uint8_t (&bytes)[16]) {
    uint8_t b[16];
    std::copy(std::begin(bytes), std::end(bytes), b);
    b[6] = static_cast<uint8_t>((b[6] & 0x0F) | 0x40);
    b[8] = static_cast<uint8_t>((b[8] & 0x3F) | 0x80);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
        out += kHex[b[i] >> 4];
        out += kHex[b[i] & 15];
    }
    return out;
}

}  // namespace band3::requests
