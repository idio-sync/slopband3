#include "src/Hooks/blitz_model.h"
#include <algorithm>
#include <utility>

namespace band3::blitz {

const char* PartName(int part) {
    switch (part) {
    case kDrums: return "Drums";
    case kBass: return "Bass";
    case kGuitar: return "Guitar";
    case kKeys: return "Keys";
    default: return "";
    }
}

std::vector<size_t> HitTogether(std::span<const int> ticks) {
    std::vector<size_t> first(ticks.size());
    for (size_t i = 1; i < ticks.size(); i++) {
        first[i] = ticks[i] - ticks[first[i - 1]] < kTogetherTicks ? first[i - 1] : i;
    }
    return first;
}

std::vector<uint32_t> ReduceDrums(std::span<const two_lanes::Note> notes) {
    using two_lanes::kBoth, two_lanes::kLeft, two_lanes::kRight;
    constexpr uint32_t kKick = 1, kSnare = 2, kYellow = 4;
    std::vector<uint32_t> out;
    out.reserve(notes.size());
    for (size_t i = 0; i < notes.size(); i++) {
        const uint32_t pads = notes[i].slots;
        const uint32_t accent = pads & ~(kKick | kSnare | kYellow);
        if (!pads) {
            out.push_back(0);
        } else if (pads & kKick) {
            out.push_back(pads & kSnare || accent ? kBoth : kLeft);
        } else {
            uint32_t lane = pads == kYellow ? kLeft : kRight;
            // a run on the same pads changes hands, as a drummer's would
            if (i > 0 && notes[i - 1].slots == pads && notes[i].ms - notes[i - 1].ms < two_lanes::kFastMs) {
                lane = out.back() ^ kBoth;
            }
            out.push_back(lane);
        }
    }
    return out;
}

void HoldRolls(std::span<const uint32_t> rolls, std::vector<uint32_t>& lanes) {
    for (size_t i = 1; i < lanes.size() && i < rolls.size(); i++) {
        if (rolls[i] && rolls[i] == rolls[i - 1] && lanes[i]) lanes[i] = lanes[i - 1];
    }
}

std::vector<float> PlanStretches(std::span<const float> sections, float last_note_ms) {
    std::vector<float> starts{0};
    for (const float ms : sections) {
        if (ms - starts.back() >= kShortestStretchMs && last_note_ms - ms >= kShortestStretchMs) {
            starts.push_back(ms);
        }
    }
    return starts;
}

Run::Run(const Charts& charts, std::vector<float> stretches) : starts_(std::move(stretches)) {
    if (starts_.empty()) starts_.push_back(0);
    needed_.resize(starts_.size());
    resting_.resize(starts_.size());
    std::vector<std::array<int, kParts>> counts(starts_.size());
    for (int p = 0; p < kParts; p++) {
        has_[p] = static_cast<int>(charts[p].size()) >= kFewestNotes;
        if (!has_[p]) continue;
        end_ = std::max(end_, charts[p].back().ms);
        size_t s = 0;
        for (const ChartNote& note : charts[p]) {
            while (s + 1 < starts_.size() && note.ms >= starts_[s + 1]) s++;
            counts[s][p]++;
        }
    }
    // Only one part can be played at a time, so a stretch has about one
    // part's notes to give, shared between raising them all a cap step. Three
    // quarters of them, as some go by while the player changes parts.
    for (size_t s = 0; s < starts_.size(); s++) {
        int playing = 0, notes = 0;
        for (const int count : counts[s]) {
            playing += count > 0;
            notes += count;
        }
        const int share = playing ? notes * 3 / (4 * kCapStep * playing * playing) : 0;
        needed_[s] = std::clamp(share, 1, 10);
        for (int p = 0; p < kParts; p++) resting_[s][p] = counts[s][p] < kCapStep * needed_[s];
    }
}

void Run::Reset() {
    stretch_ = 0;
    cap_ = kFirstCap;
    level_.fill(1);
    fill_.fill(0);
    streak_ = 0;
    paid_ = 0;
}

int Run::Place(int part) const {
    int place = 0;
    for (int p = 0; p < part && p < kParts; p++) place += has_[p];
    return place;
}

float Run::Middle(int part) const {
    return static_cast<float>(Place(kParts) - 1) / 2 - static_cast<float>(Place(part));
}

int Run::Step(int part, int steps) const {
    for (int p = part, left = steps; left != 0;) {
        p += left > 0 ? 1 : -1;
        if (p < 0 || p >= kParts) break;
        if (!has_[p]) continue;
        part = p;
        left += left > 0 ? -1 : 1;
    }
    return part;
}

int Run::Fill(int part) const {
    return AtCap(part) ? Needed() : std::min(fill_[part], Needed());
}

bool Run::Resting(int part) const {
    return !Has(part) || resting_.empty() || resting_[stretch_][part];
}

int Run::Lowest() const {
    int lowest = 0;
    for (int p = 0; p < kParts; p++) {
        if (!Resting(p) && (!lowest || level_[p] < lowest)) lowest = level_[p];
    }
    return lowest;
}

float Run::StretchDone(float ms) const {
    if (starts_.empty()) return 0;
    const float start = starts_[stretch_];
    const float end = stretch_ + 1 < starts_.size() ? starts_[stretch_ + 1] : end_;
    return end > start ? std::clamp((ms - start) / (end - start), 0.0f, 1.0f) : 1.0f;
}

void Run::Hit(int part, int notes) {
    if (!Has(part)) return;
    for (int i = 0; i < notes && !AtCap(part); i++) {
        if (++fill_[part] < Needed()) continue;
        fill_[part] = 0;
        level_[part]++;
    }
}

bool Run::Advance(float ms) {
    bool passed = false;
    while (stretch_ + 1 < starts_.size() && ms >= starts_[stretch_ + 1]) {
        if (const int lowest = Lowest()) {
            cap_ = std::max(cap_, lowest + kCapStep);
            // a part that had nothing to play isn't left behind for it
            for (int p = 0; p < kParts; p++) {
                if (Has(p) && Resting(p)) level_[p] = std::max(level_[p], lowest);
            }
        }
        stretch_++;
        passed = true;
    }
    return passed;
}

int Run::Streak(int streak) {
    if (streak < streak_) paid_ = 0;
    streak_ = streak;
    int points = 0;
    while (kBonusStreak + paid_ * kBonusEvery <= streak) {
        points += kBonusPoints * std::min(++paid_, kBonusMost);
    }
    return points;
}

double StarScale(const Charts& charts, const std::vector<float>& stretches, int own, int most) {
    // changing parts costs a moment, and a wait longer than kGap is spent on another
    constexpr float kChangeMs = 500, kGapMs = 3000;
    Run run(charts, stretches);
    if (!run.Has(own)) return 1;
    double alone = 0;
    for (const ChartNote& note : charts[own]) alone += static_cast<double>(most) * note.lanes;

    std::array<size_t, kParts> next{};
    float now = -1;
    const auto next_ms = [&](int p) {
        const std::vector<ChartNote>& notes = charts[p];
        while (next[p] < notes.size() && notes[next[p]].ms <= now) next[p]++;
        return run.Has(p) && next[p] < notes.size() ? notes[next[p]].ms : -1.0f;
    };
    // the part to be on: the lowest below the cap, or with all of them there
    // the highest, among those with a note coming soon
    const auto choose = [&](int part) {
        float first = -1;
        for (int p = 0; p < kParts; p++) {
            const float ms = next_ms(p);
            if (ms >= 0 && (first < 0 || ms < first)) first = ms;
        }
        if (first < 0) return -1;
        const auto soon = [&](int p) {
            const float ms = next_ms(p);
            return ms >= 0 && ms <= first + kGapMs;
        };
        if (soon(part) && !run.AtCap(part)) return part;
        int best = -1;
        for (int p = 0; p < kParts; p++) {
            if (!soon(p) || run.AtCap(p) || run.Resting(p)) continue;
            if (best < 0 || run.Level(p) < run.Level(best)) best = p;
        }
        if (best >= 0) return best;
        if (soon(part)) best = part;
        for (int p = 0; p < kParts; p++) {
            if (soon(p) && (best < 0 || run.Level(p) > run.Level(best))) best = p;
        }
        return best;
    };

    double score = 0;
    for (int part = own;;) {
        const int wanted = choose(part);
        if (wanted < 0) break;
        if (wanted != part) {
            part = wanted;
            if (now >= 0) now += kChangeMs;
            if (next_ms(part) < 0) continue;
        }
        const ChartNote& note = charts[part][next[part]];
        now = note.ms;
        run.Advance(now);
        score += static_cast<double>(run.Level(part)) * note.lanes;
        run.Hit(part, 1);
    }
    return score > 0 && alone > 0 ? score / alone : 1;
}

float SlideLeft(float from, float ms) {
    const float t = std::clamp(ms / kSlideMs, 0.0f, 1.0f);
    return from * (1 - t * t * (3 - 2 * t));
}

float CameraAt(float left, float middle) { return middle + (left - middle) * kFollow; }

int Ladder::Row(int level) const { return top - std::clamp(level, bottom, top); }

Ladder LadderFor(int lowest, int cap, int next_cap) {
    Ladder ladder;
    ladder.top = std::max({cap, next_cap, std::max(lowest, 1) + kLadderRows - 1});
    ladder.bottom = ladder.top - kLadderRows + 1;
    return ladder;
}

}  // namespace band3::blitz
