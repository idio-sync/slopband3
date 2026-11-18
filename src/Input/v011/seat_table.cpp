#include "seat_table.h"

#include <utility>

namespace band3::input {

bool SeatTable::Assign(std::vector<SeatSource> sources, const SeatOptions& options) {
    sources_ = std::move(sources);
    options_ = options;
    const size_t n = sources_.size();

    // the controllers left out: those the player named, and a Deck's own
    // controls while another plays
    std::vector<bool> left_out(n), deck(n);
    bool another = false;
    for (size_t i = 0; i < n; i++) {
        const SeatSource& s = sources_[i];
        if (s.skipped || s.kind == DeviceKind::kVirtual) continue;
        left_out[i] = IsLeftOut(options_.left_out, LeftOutKey(s.name, s.guid));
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
        } else if (s.skipped || left_out[i] || deck[i]) {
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

std::vector<InputDevice> SeatTable::Devices() const { return devices_; }

}  // namespace band3::input
