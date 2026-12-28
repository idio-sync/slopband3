#include "seat_table.h"

#include "src/Lights/stagekit.h"

#include <cctype>
#include <cstdio>
#include <utility>

namespace band3::input {

namespace {

// the Xbox 360 subtype of a Stage Kit (Lights/stagekit.h's kSubtypeStageKit)
constexpr uint8_t kStageKitSubtype = 9;

bool SameText(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// the USB vendor and product in SDL's 32-hex-digit GUID, where it holds them
std::optional<std::pair<uint16_t, uint16_t>> SdlGuidIds(std::string_view guid) {
    if (guid.size() != 32) return std::nullopt;
    uint8_t b[16];
    for (size_t i = 0; i < 16; i++) {
        unsigned v = 0;
        for (size_t j = 0; j < 2; j++) {
            const char c = guid[i * 2 + j];
            const int d = c >= '0' && c <= '9' ? c - '0'
                          : c >= 'a' && c <= 'f' ? c - 'a' + 10
                          : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                 : -1;
            if (d < 0) return std::nullopt;
            v = v * 16 + unsigned(d);
        }
        b[i] = uint8_t(v);
    }
    // SDL keeps them as little-endian words 2 and 4, with words 3 and 5 zero
    if (b[6] || b[7] || b[10] || b[11]) return std::nullopt;
    return std::make_pair(uint16_t(b[4] | b[5] << 8), uint16_t(b[8] | b[9] << 8));
}

// a v0.10 entry ("name|<SDL GUID>") for this pad: the same name and USB ids
bool LeftOutByV010Entry(std::string_view list, const SeatSource& s) {
    if (!s.vendor && !s.product) return false;
    std::string name = LeftOutKey(s.name, "");
    name.pop_back();  // the '|'
    for (const std::string& entry : LeftOutKeys(list)) {
        const size_t bar = entry.rfind('|');
        if (bar == std::string::npos || !SameText(std::string_view(entry).substr(0, bar), name)) continue;
        const auto ids = SdlGuidIds(std::string_view(entry).substr(bar + 1));
        if (ids && ids->first == s.vendor && ids->second == s.product) return true;
    }
    return false;
}

}  // namespace

SdlPadFacts ClassifySdlPad(std::string_view name, uint16_t vendor, uint16_t product, uint8_t sdl_subtype,
                           std::optional<uint8_t> windows_subtype, std::optional<uint16_t> release) {
    SdlPadFacts facts;
    facts.stage_kit = sdl_subtype == kStageKitSubtype || windows_subtype == kStageKitSubtype ||
                      (release && lights::IsSantrollerStageKit(vendor, product, *release));
    facts.deck = IsSteamDeckControls(name, vendor, product);
    return facts;
}

std::string SdlPadGuid(uint16_t vendor, uint16_t product, std::string_view serial) {
    char ids[32];
    std::snprintf(ids, sizeof(ids), "usb:%04x:%04x", vendor, product);
    std::string guid = ids;
    if (!serial.empty()) {
        guid += ':';
        guid += serial;
    }
    return guid;
}

bool SeatTable::Assign(std::vector<SeatSource> sources, const SeatOptions& options) {
    // before the game, a controller left out (or brought back) and the others
    // close up, as if it had never connected (GameStarted)
    if (!game_started_ &&
        (options.left_out != options_.left_out || options.leave_out_deck != options_.leave_out_deck)) {
        Forget();
    }
    sources_ = std::move(sources);
    options_ = options;
    const size_t n = sources_.size();

    // the controllers left out: those the player named, and a Deck's own
    // controls while another plays
    std::vector<bool> left_out(n), deck(n);
    bool another = false;
    for (size_t i = 0; i < n; i++) {
        const SeatSource& s = sources_[i];
        if (s.skipped || s.steam_copy || s.kind == DeviceKind::kVirtual) continue;
        left_out[i] = IsLeftOut(options_.left_out, LeftOutKey(s.name, s.guid)) ||
                      LeftOutByV010Entry(options_.left_out, s);
        deck[i] = s.deck;
        if (!left_out[i] && !deck[i]) another = true;
    }
    if (!another || !options_.leave_out_deck) deck.assign(n, false);

    std::vector<SlotDevice> slots(n);
    for (size_t i = 0; i < n; i++) {
        const SeatSource& s = sources_[i];
        SlotDevice& slot = slots[i];
        if (auto seat = seats_.find(s.key); seat != seats_.end()) slot.seat = seat->second;
        if (s.kind == DeviceKind::kVirtual && s.virtual_player > 0) {
            slot.kind = SlotDevice::Kind::kVirtual;
            slot.virtual_player = s.virtual_player;
        } else if (s.skipped || s.steam_copy || left_out[i] || deck[i]) {
            slot.kind = SlotDevice::Kind::kSkipped;
        }
    }

    const auto players = AssignPlayers(slots, options_.reserved);
    seats_.clear();
    for (uint32_t seat = 0; seat < kPlayers; seat++) {
        for (size_t i : players[seat]) {
            if (slots[i].kind == SlotDevice::Kind::kPad) seats_.emplace(sources_[i].key, int(seat) + 1);
        }
    }

    std::vector<InputDevice> devices(n);
    for (size_t i = 0; i < n; i++) {
        devices[i].id = sources_[i].key;
        devices[i].name = sources_[i].name;
        devices[i].guid = sources_[i].guid;
        devices[i].kind = sources_[i].kind;
        devices[i].left_out = left_out[i];
        devices[i].deck_aside = deck[i];
        devices[i].steam_copy = sources_[i].steam_copy;
    }
    std::array<std::vector<uint64_t>, kPlayers> next;
    for (uint32_t player = 0; player < kPlayers; player++) {
        for (size_t i : RoutedDevices(players, slots, route_, player)) {
            next[player].push_back(sources_[i].key);
            if (devices[i].player == 0) devices[i].player = int(player) + 1;
        }
    }
    devices_ = std::move(devices);
    const bool changed = next != players_;
    players_ = std::move(next);
    return changed;
}

bool SeatTable::Remap(const PlayerRoute& remap) {
    const auto next = RemapRoute(route_, remap);
    if (!next) return false;
    route_ = *next;
    Assign(sources_, options_);
    return true;
}

void SeatTable::Forget() { seats_.clear(); }

const std::vector<uint64_t>& SeatTable::Player(uint32_t player) const {
    static const std::vector<uint64_t> kNone;
    return player < kPlayers ? players_[player] : kNone;
}

bool SeatTable::AwaitsInstrument(uint32_t player) const {
    return player < kPlayers && route_[player] < kPlayers && options_.reserved[route_[player]] &&
           players_[player].empty();
}

std::vector<InputDevice> SeatTable::Devices() const { return devices_; }

std::optional<uint32_t> MatchSdlGamepad(const std::vector<SdlGamepadInfo>& gamepads, std::string_view name,
                                        uint16_t vendor, uint16_t product, std::string_view serial,
                                        int xinput_slot) {
    std::optional<uint32_t> found;
    int matches = 0;
    for (const SdlGamepadInfo& pad : gamepads) {
        if (pad.vendor != vendor || pad.product != product || pad.serial != serial || pad.name != name) continue;
        if (xinput_slot >= 0 && pad.player_index != xinput_slot) continue;
        found = pad.id;
        matches++;
    }
    return matches == 1 ? found : std::nullopt;
}

}  // namespace band3::input
