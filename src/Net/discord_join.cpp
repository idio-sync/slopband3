#include "discord_join.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include "src/Net/json.h"

namespace band3::discord_join {

namespace {

constexpr std::string_view kVersion = "b3j1";

std::vector<std::string_view> Split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    size_t start = 0;
    for (;;) {
        const size_t at = text.find(separator, start);
        parts.push_back(text.substr(start, at == std::string_view::npos ? at : at - start));
        if (at == std::string_view::npos) return parts;
        start = at + 1;
    }
}

bool AllDigits(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// digits only, no sign or spaces, at most `max`
std::optional<uint32_t> ParseDecimal(std::string_view text, uint32_t max) {
    if (!AllDigits(text) || text.size() > 5) return std::nullopt;
    uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value > max) return std::nullopt;
    return value;
}

// a dotted quad, to network order; nullopt for anything else
std::optional<uint32_t> ParseIpv4(std::string_view text) {
    const auto parts = Split(text, '.');
    if (parts.size() != 4) return std::nullopt;
    uint8_t bytes[4];
    for (size_t i = 0; i < 4; i++) {
        if (parts[i].size() > 3) return std::nullopt;
        const auto value = ParseDecimal(parts[i], 255);
        if (!value) return std::nullopt;
        bytes[i] = static_cast<uint8_t>(*value);
    }
    uint32_t address;
    std::memcpy(&address, bytes, sizeof(address));
    return address;
}

// Discord's user IDs: snowflakes, decimal
bool IsUserId(std::string_view id) { return AllDigits(id) && id.size() <= 20; }

std::string DisplayName(const json::Value& user) {
    std::string name = user["global_name"].Text();
    if (name.empty()) name = user["username"].Text();
    return name;
}

}  // namespace

std::string Ipv4Text(uint32_t address) {
    uint8_t b[4];
    std::memcpy(b, &address, sizeof(b));
    char text[16];
    std::snprintf(text, sizeof(text), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return text;
}

std::string EncodeSecret(const Secret& secret) {
    return std::string(kVersion) + ":" + Ipv4Text(secret.public_ipv4) + ":" +
           std::to_string(secret.port) + ":" + Ipv4Text(secret.local_ipv4);
}

std::optional<Secret> DecodeSecret(std::string_view text) {
    if (text.size() > kMaxSecretLength) return std::nullopt;
    const auto parts = Split(text, ':');
    if (parts.size() != 4 || parts[0] != kVersion) return std::nullopt;
    const auto public_ipv4 = ParseIpv4(parts[1]);
    const auto port = ParseDecimal(parts[2], 65535);
    const auto local_ipv4 = ParseIpv4(parts[3]);
    if (!public_ipv4 || *public_ipv4 == 0 || !port || *port == 0 || !local_ipv4 || *local_ipv4 == 0) {
        return std::nullopt;
    }
    return Secret{*public_ipv4, static_cast<uint16_t>(*port), *local_ipv4};
}

uint32_t JoinAddress(const Secret& host, uint32_t own_public_ipv4) {
    return own_public_ipv4 != 0 && own_public_ipv4 == host.public_ipv4 ? host.local_ipv4 : host.public_ipv4;
}

std::string WhyNotJoinable(const HostState& state) {
    if (!state.join_setting) return "discord_join is off";
    if (!state.liveless) return "liveless is off";
    if (state.refused) return "Discord refused the join events";
    if (state.in_song) return "a song is playing";
    if (state.players >= kMaxPlayers) return "the band is full";
    // a LAN address would send friends elsewhere to nothing
    if (state.public_ipv4 == 0) {
        return "no public address: set liveless_external_ip, or let band3 map the port or log in to Rooms";
    }
    return {};
}

void Requests::Add(Request request) {
    const auto same = std::find_if(requests_.begin(), requests_.end(),
                                   [&](const Request& r) { return r.user_id == request.user_id; });
    if (same != requests_.end()) {
        *same = std::move(request);
    } else {
        requests_.push_back(std::move(request));
    }
}

std::vector<Request> Requests::Expire(Clock::time_point now) {
    std::vector<Request> expired;
    for (auto it = requests_.begin(); it != requests_.end();) {
        if (now - it->received >= kRequestLifetime) {
            expired.push_back(std::move(*it));
            it = requests_.erase(it);
        } else {
            ++it;
        }
    }
    return expired;
}

const Request* Requests::Front() const { return requests_.empty() ? nullptr : &requests_.front(); }

std::optional<Request> Requests::Take(std::string_view user_id) {
    const auto it = std::find_if(requests_.begin(), requests_.end(),
                                 [&](const Request& r) { return r.user_id == user_id; });
    if (it == requests_.end()) return std::nullopt;
    Request request = std::move(*it);
    requests_.erase(it);
    return request;
}

std::vector<Request> Requests::TakeAll() {
    std::vector<Request> all(std::make_move_iterator(requests_.begin()),
                             std::make_move_iterator(requests_.end()));
    requests_.clear();
    return all;
}

std::string PartyId(uint64_t random) {
    char text[32];
    std::snprintf(text, sizeof(text), "band3-%016llx", static_cast<unsigned long long>(random));
    return text;
}

std::optional<Event> ParseEvent(std::string_view text) {
    const auto parsed = json::Parse(text);
    if (!parsed || !parsed->IsObject()) return std::nullopt;
    const json::Value& frame = *parsed;
    Event event;
    event.cmd = frame["cmd"].Text();
    event.evt = frame["evt"].Text();
    event.nonce = frame["nonce"].Text();
    const json::Value& data = frame["data"];
    if (event.evt == "ERROR") {
        event.kind = Event::Kind::kError;
        event.error_code = static_cast<int>(data["code"].Number());
        event.error_message = data["message"].Text();
    } else if (event.evt == "READY") {
        event.kind = Event::Kind::kReady;
        event.user_id = data["user"]["id"].Text();
        event.user_name = DisplayName(data["user"]);
    } else if (event.evt == "ACTIVITY_JOIN") {
        event.kind = Event::Kind::kJoin;
        event.secret = data["secret"].Text();
    } else if (event.evt == "ACTIVITY_JOIN_REQUEST") {
        event.user_id = data["user"]["id"].Text();
        event.user_name = DisplayName(data["user"]);
        if (IsUserId(event.user_id)) event.kind = Event::Kind::kJoinRequest;
    }
    return event;
}

}  // namespace band3::discord_join
