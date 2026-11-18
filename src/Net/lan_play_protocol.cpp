#include "lan_play_protocol.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace band3::lan {

namespace {

constexpr auto kExpiry = std::chrono::seconds(3);
// magic, version, session, two ports and two player counts: everything before the strings
constexpr size_t kFixedSize = 4 + 1 + 8 + 2 + 2 + 1 + 1;

void PutBe(std::vector<uint8_t>& out, uint64_t value, size_t bytes) {
    for (size_t i = bytes; i-- > 0;) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

void PutString(std::vector<uint8_t>& out, const std::string& text, size_t limit) {
    const size_t length = std::min(text.size(), limit);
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

bool PrivateAddress(uint32_t address_network_order) {
    // The bytes in wire order, so this reads the same on any host
    uint8_t b[4];
    std::memcpy(b, &address_network_order, 4);
    return b[0] == 10 || b[0] == 127 ||
           (b[0] == 172 && b[1] >= 16 && b[1] <= 31) ||
           (b[0] == 192 && b[1] == 168) ||
           (b[0] == 100 && b[1] >= 64 && b[1] <= 127);
}

HostList::HostList(uint64_t own_session) : own_session_(own_session) {}

void HostList::Heard(const Announcement& a, uint32_t address,
                     std::chrono::steady_clock::time_point now) {
    if (a.session == own_session_) return;
    HostEntry entry{a, address, now};
    for (HostEntry& existing : hosts_) {
        if (existing.announcement.session == a.session) {
            existing = std::move(entry);
            return;
        }
    }
    hosts_.push_back(std::move(entry));
}

std::vector<HostEntry> HostList::Current(std::chrono::steady_clock::time_point now) {
    std::erase_if(hosts_, [now](const HostEntry& h) { return now - h.heard >= kExpiry; });
    std::vector<HostEntry> sorted = hosts_;
    std::sort(sorted.begin(), sorted.end(), [](const HostEntry& x, const HostEntry& y) {
        if (x.announcement.name != y.announcement.name)
            return x.announcement.name < y.announcement.name;
        return x.announcement.session < y.announcement.session;
    });
    return sorted;
}

}  // namespace band3::lan
