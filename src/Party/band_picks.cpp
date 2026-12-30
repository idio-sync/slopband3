#include "band_picks.h"
#include <algorithm>
#include <utility>
#include <vector>

namespace band3::party_queue {

namespace {

constexpr size_t kInstruments = 5;  // the lead and the harmonies are one player

struct SignUp {
    std::array<int, 3> guests{};  // up to three sing
    int difficulty = kNoDifficulty;
    bool harmonies = false;
    bool Has(int guest) const { return guest && std::ranges::find(guests, guest) != guests.end(); }
    bool Taken() const { return guests[0] || guests[1] || guests[2]; }
};

SignUp SignUpFor(const Entry& entry, size_t instrument) {
    SignUp up;
    const size_t last = instrument == static_cast<size_t>(Part::kVocals) ? kParts : instrument + 1;
    for (size_t i = instrument; i < last; i++) {
        const Slot& slot = entry.slots[i];
        if (!slot.guest) continue;
        up.guests[i - instrument] = slot.guest;
        if (up.difficulty == kNoDifficulty) up.difficulty = slot.difficulty;
        if (i > instrument) up.harmonies = true;
    }
    return up;
}

constexpr int kDrumKit = 0, kGuitar = 1, kMic = 2, kKeyboard = 3;  // ControllerType

// in the order they're given
std::vector<Part> Plays(int controller) {
    switch (controller) {
        case kDrumKit: return {Part::kDrums};
        case kGuitar: return {Part::kGuitar, Part::kBass, Part::kKeys};
        case kMic: return {Part::kVocals};
        case kKeyboard: return {Part::kKeys};
        default: return {};  // a pro guitar's player chooses between its own parts
    }
}

}  // namespace

std::optional<Part> PartOfTrack(int track) {
    switch (track) {
        case 0: return Part::kDrums;
        case 1: case 6: case 7: return Part::kGuitar;  // and real_guitar, real_guitar_22fret
        case 2: case 8: case 9: return Part::kBass;    // and real_bass, real_bass_22fret
        case 3: return Part::kVocals;
        case 4: case 5: return Part::kKeys;  // and real_keys
        default: return std::nullopt;
    }
}

BandPicks PickParts(const Entry& entry, const std::array<BandMember, Remote::kPlayers>& band,
                    const PadGuests& guests) {
    std::array<SignUp, kInstruments> ups;
    for (size_t i = 0; i < kInstruments; i++) ups[i] = SignUpFor(entry, i);
    std::array<bool, kInstruments> gone{};
    bool keyboard = false;
    for (const BandMember& m : band) {
        if (!m.place.joined) continue;
        if (m.controller == kKeyboard) keyboard = true;
        if (const auto part = PartOfTrack(m.track); m.picked && part) gone[static_cast<size_t>(*part)] = true;
    }

    BandPicks picks;
    const auto give = [&](size_t pad, bool own) {
        const BandMember& m = band[pad];
        if (!m.place.joined || m.picked || picks[pad]) return;
        for (const Part part : Plays(m.controller)) {
            const size_t i = static_cast<size_t>(part);
            // left to the controller made for it, if there is one
            if (part == Part::kKeys && m.controller != kKeyboard && keyboard) continue;
            if (gone[i] || !ups[i].Taken() || (own && !ups[i].Has(guests[pad]))) continue;
            gone[i] = true;
            picks[pad] = BandPick{part, ups[i].harmonies, ups[i].difficulty};
            return;
        }
    };
    for (const bool own : {true, false}) {
        for (size_t pad = 0; pad < band.size(); pad++) give(pad, own);
    }
    return picks;
}

std::optional<int> VocalsSignUp(const Entry& entry) {
    const SignUp up = SignUpFor(entry, static_cast<size_t>(Part::kVocals));
    return up.Taken() ? std::optional(up.difficulty) : std::nullopt;
}

void NotePadGuests(const Entry& entry, const std::array<BandMember, Remote::kPlayers>& band, PadGuests& guests) {
    std::array<bool, kInstruments> seen{};
    for (size_t pad = 0; pad < band.size(); pad++) {
        const auto part = band[pad].place.joined ? PartOfTrack(band[pad].track) : std::nullopt;
        // with two on an instrument, the first is the guest's
        if (!part || std::exchange(seen[static_cast<size_t>(*part)], true)) continue;
        const SignUp up = SignUpFor(entry, static_cast<size_t>(*part));
        const auto guest = std::ranges::find_if(up.guests, [](int g) { return g != 0; });
        if (guest == up.guests.end()) continue;
        // nobody holds two
        std::ranges::replace(guests, *guest, 0);
        guests[pad] = *guest;
    }
}

}  // namespace band3::party_queue
