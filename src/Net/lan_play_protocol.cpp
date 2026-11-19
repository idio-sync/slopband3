#include "lan_play_protocol.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace band3::lan {

namespace {

constexpr auto kExpiry = std::chrono::seconds(3);
// JoinState's: offline this long is leaving the band; a join never online this long is gone
constexpr auto kLeftOnline = std::chrono::seconds(3);
constexpr auto kJoinNeverOnline = std::chrono::seconds(40);
constexpr auto kLogEvery = std::chrono::minutes(1);
// magic, version, session, two ports and two player counts: everything before the strings
constexpr size_t kFixedSize = 4 + 1 + 8 + 2 + 2 + 1 + 1;

void PutBe(std::vector<uint8_t>& out, uint64_t value, size_t bytes) {
    for (size_t i = bytes; i-- > 0;) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

bool Continuation(uint8_t byte) { return (byte & 0xC0) == 0x80; }

void PutString(std::vector<uint8_t>& out, const std::string& text, size_t limit) {
    size_t length = std::min(text.size(), limit);
    // a cut through a character would leave half of it, which CleanText shows as '?'
    if (length < text.size()) {
        while (length > 0 && Continuation(static_cast<uint8_t>(text[length]))) --length;
    }
    out.push_back(static_cast<uint8_t>(length));
    out.insert(out.end(), text.begin(), text.begin() + length);
}

// Reads a packet front to back; once anything runs past the end, ok stays false
// and the rest read as zero, so Decode checks it once.
class Reader {
public:
    explicit Reader(std::span<const uint8_t> bytes) : bytes_(bytes) {}

    uint64_t Be(size_t count) {
        uint64_t value = 0;
        if (!Have(count)) return 0;
        for (size_t i = 0; i < count; ++i) value = (value << 8) | bytes_[pos_++];
        return value;
    }
    // A string whose length byte exceeds limit is malformed, not cut
    std::string String(size_t limit) {
        const size_t length = static_cast<size_t>(Be(1));
        if (length > limit) ok_ = false;
        if (!Have(length)) return {};
        std::string text(reinterpret_cast<const char*>(bytes_.data() + pos_), length);
        pos_ += length;
        return text;
    }
    bool ok() const { return ok_; }

private:
    bool Have(size_t count) {
        if (!ok_ || bytes_.size() - pos_ < count) ok_ = false;
        return ok_;
    }
    std::span<const uint8_t> bytes_;
    size_t pos_ = 0;
    bool ok_ = true;
};

}  // namespace

std::vector<uint8_t> Encode(const Announcement& a) {
    std::vector<uint8_t> out;
    out.reserve(kFixedSize + kMaxName + kMaxBuild);
    PutBe(out, kMagic, 4);
    out.push_back(kVersion);
    PutBe(out, a.session, 8);
    PutBe(out, a.liveless_port, 2);
    PutBe(out, a.clock_port, 2);
    out.push_back(a.players);
    out.push_back(a.max_players);
    PutString(out, a.name, kMaxName);
    PutString(out, a.build, kMaxBuild);
    return out;
}

std::optional<Announcement> Decode(std::span<const uint8_t> bytes) {
    Reader in(bytes);
    if (in.Be(4) != kMagic || !in.ok()) return std::nullopt;
    if (in.Be(1) > kVersion || !in.ok()) return std::nullopt;

    Announcement a;
    a.session = in.Be(8);
    a.liveless_port = static_cast<uint16_t>(in.Be(2));
    a.clock_port = static_cast<uint16_t>(in.Be(2));
    a.players = static_cast<uint8_t>(in.Be(1));
    a.max_players = static_cast<uint8_t>(in.Be(1));
    a.name = in.String(kMaxName);
    a.build = in.String(kMaxBuild);
    if (!in.ok()) return std::nullopt;
    return a;
}

namespace {

constexpr uint8_t kClockRequest = 1, kClockReply = 2;

void PutClockHeader(std::vector<uint8_t>& out, uint8_t kind, int64_t t0) {
    PutBe(out, kClockMagic, 4);
    out.push_back(kVersion);
    out.push_back(kind);
    PutBe(out, static_cast<uint64_t>(t0), 8);
}

void PutDouble(std::vector<uint8_t>& out, double value) {
    PutBe(out, std::bit_cast<uint64_t>(value), 8);
}

// The header's t0, if the packet is a clock packet of that kind this version reads
std::optional<int64_t> ClockHeader(Reader& in, uint8_t kind) {
    if (in.Be(4) != kClockMagic || !in.ok()) return std::nullopt;
    if (in.Be(1) > kVersion || !in.ok()) return std::nullopt;
    if (in.Be(1) != kind || !in.ok()) return std::nullopt;
    const auto t0 = static_cast<int64_t>(in.Be(8));
    if (!in.ok()) return std::nullopt;
    return t0;
}

}  // namespace

std::vector<uint8_t> EncodeClockRequest(const ClockRequest& r) {
    std::vector<uint8_t> out;
    PutClockHeader(out, kClockRequest, r.t0);
    return out;
}

std::vector<uint8_t> EncodeClockReply(const ClockReply& r) {
    std::vector<uint8_t> out;
    PutClockHeader(out, kClockReply, r.t0);
    PutBe(out, static_cast<uint64_t>(r.t1), 8);
    PutBe(out, static_cast<uint64_t>(r.t2), 8);
    PutBe(out, static_cast<uint64_t>(r.host.host_us), 8);
    PutDouble(out, r.host.song_ms);
    PutDouble(out, r.host.audio_lag_ms);
    out.push_back(r.host.playing ? 1 : 0);
    return out;
}

std::optional<ClockRequest> DecodeClockRequest(std::span<const uint8_t> bytes) {
    Reader in(bytes);
    const std::optional<int64_t> t0 = ClockHeader(in, kClockRequest);
    if (!t0) return std::nullopt;
    return ClockRequest{*t0};
}

std::optional<ClockReply> DecodeClockReply(std::span<const uint8_t> bytes) {
    Reader in(bytes);
    const std::optional<int64_t> t0 = ClockHeader(in, kClockReply);
    if (!t0) return std::nullopt;
    ClockReply r;
    r.t0 = *t0;
    r.t1 = static_cast<int64_t>(in.Be(8));
    r.t2 = static_cast<int64_t>(in.Be(8));
    r.host.host_us = static_cast<int64_t>(in.Be(8));
    r.host.song_ms = std::bit_cast<double>(in.Be(8));
    r.host.audio_lag_ms = std::bit_cast<double>(in.Be(8));
    r.host.playing = in.Be(1) != 0;
    if (!in.ok()) return std::nullopt;
    // a NaN fails both comparisons, so isfinite is for the infinities' sake alone
    if (!std::isfinite(r.host.song_ms) || !(std::abs(r.host.song_ms) <= kMaxSongMs)) {
        return std::nullopt;
    }
    if (!std::isfinite(r.host.audio_lag_ms) || !(std::abs(r.host.audio_lag_ms) <= kMaxAudioLagMs)) {
        return std::nullopt;
    }
    return r;
}

bool ReplyInTime(int64_t t0, int64_t received_us) {
    // received_us is this PC's own clock, far from either end, so only t0 can be
    // anything: compared, never subtracted
    return t0 <= received_us && t0 > received_us - kReplyWithinUs;
}

bool PrivateAddress(uint32_t address_network_order) {
    // The bytes in wire order, so this reads the same on any host
    uint8_t b[4];
    std::memcpy(b, &address_network_order, 4);
    return b[0] == 10 || b[0] == 127 ||
           (b[0] == 172 && b[1] >= 16 && b[1] <= 31) ||
           (b[0] == 192 && b[1] == 168) ||
           (b[0] == 100 && b[1] >= 64 && b[1] <= 127);
}

bool AcceptDatagram(uint32_t address_network_order, uint16_t port) {
    return port != 0 && PrivateAddress(address_network_order);
}

std::vector<uint32_t> AnnounceTargets(std::span<const net::Interface> interfaces,
                                      uint32_t default_route) {
    std::vector<uint32_t> targets;
    if (PrivateAddress(default_route)) targets.push_back(0xFFFFFFFFu);
    std::vector<net::Interface> private_ones;
    for (const net::Interface& i : interfaces) {
        if (PrivateAddress(i.address)) private_ones.push_back(i);
    }
    // the default route's own network is the one 255.255.255.255 reaches
    for (const uint32_t broadcast : net::OtherBroadcasts(private_ones, default_route)) {
        if (std::find(targets.begin(), targets.end(), broadcast) == targets.end()) {
            targets.push_back(broadcast);
        }
    }
    return targets;
}

std::string CleanText(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<uint8_t>(text[i]);
        if (lead < 0x80) {
            if (lead >= 0x20 && lead != 0x7F) out += static_cast<char>(lead);
            ++i;
            continue;
        }
        // the sequence's length, and the range its second byte must be in to be the
        // shortest form of a code point below U+110000 that isn't a surrogate
        size_t length = 0;
        uint8_t low = 0x80, high = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            if (lead == 0xE0) low = 0xA0;
            if (lead == 0xED) high = 0x9F;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            if (lead == 0xF0) low = 0x90;
            if (lead == 0xF4) high = 0x8F;
        }
        bool valid = length > 0 && i + length <= text.size();
        for (size_t k = 1; valid && k < length; ++k) {
            const auto byte = static_cast<uint8_t>(text[i + k]);
            valid = k == 1 ? byte >= low && byte <= high : Continuation(byte);
        }
        if (!valid) {
            // one '?' for this byte; the next is read afresh
            out += '?';
            ++i;
            continue;
        }
        // U+0080-U+009F, the C1 controls, are C2 80-C2 9F
        const bool c1 = lead == 0xC2 && static_cast<uint8_t>(text[i + 1]) <= 0x9F;
        if (!c1) out.append(text.substr(i, length));
        i += length;
    }
    return out;
}

HostList::HostList(uint64_t own_session) : own_session_(own_session) {}

void HostList::DropExpired(std::chrono::steady_clock::time_point now) {
    std::erase_if(hosts_, [now](const HostEntry& h) { return now - h.heard >= kExpiry; });
}

void HostList::Heard(const Announcement& a, uint32_t address,
                     std::chrono::steady_clock::time_point now) {
    if (a.session == own_session_) return;
    // here as well as in Current, so a list nobody looks at still makes room
    DropExpired(now);
    HostEntry entry{a, address, now};
    entry.announcement.name = CleanText(a.name);
    entry.announcement.build = CleanText(a.build);
    for (HostEntry& existing : hosts_) {
        if (existing.announcement.session == a.session) {
            existing = std::move(entry);
            return;
        }
    }
    if (hosts_.size() >= kMaxHosts) return;
    hosts_.push_back(std::move(entry));
}

std::vector<HostEntry> HostList::Current(std::chrono::steady_clock::time_point now) {
    DropExpired(now);
    std::vector<HostEntry> sorted = hosts_;
    std::sort(sorted.begin(), sorted.end(), [](const HostEntry& x, const HostEntry& y) {
        if (x.announcement.name != y.announcement.name)
            return x.announcement.name < y.announcement.name;
        return x.announcement.session < y.announcement.session;
    });
    return sorted;
}

Unannounced WhyUnannounced(const GameInfo& game, bool setting, bool joined_other,
                           bool private_network) {
    if (!setting) return Unannounced::kSettingOff;
    if (!game.online) return Unannounced::kOffline;
    if (joined_other) return Unannounced::kJoinedOther;
    // nobody can join during a song, nor a full band
    if (game.in_song) return Unannounced::kInSong;
    if (game.players >= game.max_players) return Unannounced::kBandFull;
    // so a player's name isn't broadcast on a public network
    if (!private_network) return Unannounced::kNoPrivateNetwork;
    return Unannounced::kNone;
}

std::string WhyNotAnnouncing(const GameInfo& game, bool setting, bool joined_other,
                             bool private_network) {
    switch (WhyUnannounced(game, setting, joined_other, private_network)) {
        case Unannounced::kNone: return {};
        case Unannounced::kSettingOff: return "lan_play_announce is off";
        case Unannounced::kOffline: return "the game isn't online";
        case Unannounced::kJoinedOther: return "this game joined another's band";
        case Unannounced::kInSong: return "a song is playing";
        case Unannounced::kBandFull: return "the band is full";
        case Unannounced::kNoPrivateNetwork: return "this PC is on no network with a private address";
    }
    return {};
}

std::string WhyNotListening(bool lan_guest, bool guest_audio, uint16_t host_clock_port,
                            std::optional<int64_t> last_reply_us, int64_t now_us,
                            std::optional<double> refused_jump_ms) {
    if (!lan_guest) return "this game isn't a LAN guest";
    if (guest_audio) return "lan_guest_audio is on";
    // an older host, or one whose clock socket didn't open: it can't be asked
    if (host_clock_port == 0) return "the host announced no clock port";
    // muted with nobody answering, its players would hear nothing at all
    if (!last_reply_us) return "no clock reply from the host yet";
    if (now_us - *last_reply_us > kHostQuietUs) return "no clock reply from the host for 5 s";
    if (refused_jump_ms) {
        char text[64];
        std::snprintf(text, sizeof text, "the host's song is %.1f s away",
                      std::abs(*refused_jump_ms) / 1000.0);
        return text;
    }
    return {};
}

void JoinState::Note(uint32_t address, bool lan, std::chrono::steady_clock::time_point now) {
    const bool same = joined_ && address == address_;
    if (lan) {
        lan_ = true;
    } else if (!same) {
        lan_ = false;
    }
    if (same) return;
    joined_ = true;
    address_ = address;
    noted_ = now;
    seen_online_ = false;
    offline_since_.reset();
}

void JoinState::Update(bool online, std::chrono::steady_clock::time_point now) {
    if (!joined_) return;
    if (online) {
        seen_online_ = true;
        offline_since_.reset();
        return;
    }
    bool left = false;
    if (seen_online_) {
        if (!offline_since_) offline_since_ = now;
        left = now - *offline_since_ >= kLeftOnline;
    } else {
        left = now - noted_ >= kJoinNeverOnline;
    }
    if (left) *this = JoinState{};
}

bool LogLimiter::Allow(uint32_t address, std::chrono::steady_clock::time_point now) {
    std::erase_if(logged_, [now](const auto& entry) { return now - entry.second >= kLogEvery; });
    for (const auto& entry : logged_) {
        if (entry.first == address) return false;
    }
    if (logged_.size() >= kMaxSenders) return false;
    logged_.emplace_back(address, now);
    return true;
}

}  // namespace band3::lan
