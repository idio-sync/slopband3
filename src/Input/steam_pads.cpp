#include "steam_pads.h"
#include <algorithm>
#include <cctype>

namespace band3::input {

namespace {

constexpr std::string_view kValve = "0x28de/";
constexpr uint16_t kValveVendor = 0x28de, kSteamPadProduct = 0x11ff;

std::string_view Trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

// the list's entries, trimmed, without empty ones
std::vector<std::string_view> Entries(std::string_view list) {
    std::vector<std::string_view> out;
    while (!list.empty()) {
        const size_t end = list.find(',');
        const std::string_view entry = Trim(list.substr(0, end));
        if (!entry.empty()) out.push_back(entry);
        if (end == std::string_view::npos) break;
        list.remove_prefix(end + 1);
    }
    return out;
}

bool IsValve(std::string_view entry) {
    if (entry.size() < kValve.size()) return false;
    for (size_t i = 0; i < kValve.size(); i++) {
        if (std::tolower(static_cast<unsigned char>(entry[i])) != kValve[i]) return false;
    }
    return true;
}

}

std::string SteamHiddenDevices(std::string_view ignore_list) {
    std::string out;
    for (const std::string_view entry : Entries(ignore_list)) {
        if (!IsValve(entry)) continue;
        if (!out.empty()) out += ',';
        out += entry;
    }
    return out;
}

size_t IgnoreListSize(std::string_view ignore_list) { return Entries(ignore_list).size(); }

uint32_t SteamPadMatcher::PressedNear(const Pad& pad, uint64_t time) {
    uint32_t mask = 0;
    for (const Press& press : pad.presses) {
        const uint64_t apart = press.time > time ? press.time - time : time - press.time;
        if (apart <= kWindowMs) mask |= press.mask;
    }
    return mask;
}

void SteamPadMatcher::Score(uint32_t steam, uint32_t real, bool both) {
    Pair& pair = pairs_[{steam, real}];
    pair.score = std::clamp(pair.score + (both ? 1 : -1), -kMaxScore, kMaxScore);
    if (pair.score >= kCopyScore) pair.confirmed = true;
    if (pair.score <= 0) pair.confirmed = false;
}

SteamPadMatcher::Verdict SteamPadMatcher::Decide(uint32_t steam_id, const Pad& steam) const {
    // input says so: it presses what one of them presses
    bool any_real = false, all_apart = true;
    for (const auto& [id, pad] : pads_) {
        if (pad.steam) continue;
        any_real = true;
        const auto it = pairs_.find({steam_id, id});
        if (it != pairs_.end() && it->second.confirmed) return {true, id};
        if (it == pairs_.end() || it->second.score > kApartScore) all_apart = false;
    }
    // or that it presses what none of them do
    if (!any_real || all_apart) return {false, 0};
    // A pad Steam hasn't named yet ("Steam Virtual Gamepad", with its own
    // ids) is taken for a copy too: Steam names it within moments, and the
    // copies are silent while band3 reads their controllers, so one let play
    // would sit in the band as a player no one has
    if (steam.vendor == kValveVendor && steam.product == kSteamPadProduct) return {true, 0};
    // otherwise Steam's ids are the guess, unless input has told the pad
    // apart from the controller they name
    for (const auto& [id, pad] : pads_) {
        if (pad.steam || pad.vendor != steam.vendor || pad.product != steam.product) continue;
        const auto it = pairs_.find({steam_id, id});
        if (it == pairs_.end() || it->second.score > kApartScore) return {true, 0};
    }
    return {false, 0};
}

bool SteamPadMatcher::Update(const std::vector<PadSample>& samples, uint64_t now_ms) {
    bool changed = false;

    // the controllers gone, and what was known of them: a Steam pad's at once,
    // a controller's once its grace is over
    for (auto it = pads_.begin(); it != pads_.end();) {
        const uint32_t id = it->first;
        Pad& gone = it->second;
        const bool present = std::any_of(samples.begin(), samples.end(),
                                         [&](const PadSample& s) { return s.id == id; });
        if (present) {
            gone.gone_at = 0;
            ++it;
            continue;
        }
        if (!gone.steam) {
            if (gone.gone_at == 0) {
                gone.gone_at = now_ms;
                gone.presses.clear();
            }
            if (now_ms < gone.gone_at + kGoneGraceMs) {
                ++it;
                continue;
            }
        }
        if (gone.steam) {
            verdicts_.erase(id);
            changed = true;
        }
        for (auto pair = pairs_.begin(); pair != pairs_.end();) {
            pair = pair->first.first == id || pair->first.second == id ? pairs_.erase(pair)
                                                                       : std::next(pair);
        }
        it = pads_.erase(it);
    }

    // their presses since the last poll; a new controller's held buttons
    // aren't presses
    for (const PadSample& sample : samples) {
        auto [it, added] = pads_.try_emplace(sample.id);
        Pad& pad = it->second;
        if (!added) {
            const uint32_t pressed = sample.buttons & ~pad.buttons;
            if (pressed) pad.presses.push_back({now_ms, pressed});
        }
        pad.steam = sample.steam;
        pad.vendor = sample.vendor;
        pad.product = sample.product;
        pad.buttons = sample.buttons;
    }

    // each press once the window around it has passed: a Steam pad's against
    // each controller SDL reads itself, and theirs against each Steam pad
    for (auto& [id, pad] : pads_) {
        for (Press& press : pad.presses) {
            if (press.scored || press.time + kWindowMs > now_ms) continue;
            press.scored = true;
            for (const auto& [other_id, other] : pads_) {
                if (other.steam == pad.steam || other.gone_at) continue;
                const bool both = (PressedNear(other, press.time) & press.mask) == press.mask;
                if (pad.steam) {
                    Score(id, other_id, both);
                } else {
                    Score(other_id, id, both);
                }
            }
        }
        std::erase_if(pad.presses,
                      [&](const Press& p) { return p.scored && p.time + 3 * kWindowMs < now_ms; });
    }

    for (const auto& [id, pad] : pads_) {
        if (!pad.steam) continue;
        const Verdict verdict = Decide(id, pad);
        auto [it, added] = verdicts_.try_emplace(id, verdict);
        if (added || !(it->second == verdict)) changed = true;
        it->second = verdict;
    }
    return changed;
}

bool SteamPadMatcher::IsCopy(uint32_t id) const {
    const auto it = verdicts_.find(id);
    return it != verdicts_.end() && it->second.copy;
}

uint32_t SteamPadMatcher::MatchedTo(uint32_t id) const {
    const auto it = verdicts_.find(id);
    return it == verdicts_.end() ? 0 : it->second.matched;
}

}
