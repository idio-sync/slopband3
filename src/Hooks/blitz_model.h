#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
#include "src/Hooks/two_lane_model.h"

// Blitz (gamepad_blitz): one player on a gamepad plays a whole song's
// instruments, a part at a time, as in Rock Band Blitz. The rules, apart from
// the hooks (src/Hooks/blitz.cpp) so they can be tested; nothing here needs
// the game.
//
// Each part has a multiplier of its own, raised by the notes hit on it and
// never lowered by a miss. None goes past the cap, and the cap goes up only at
// a checkpoint, to the lowest part's multiplier plus three, so every part has
// to be looked after. A long streak pays bonus points.

namespace band3::blitz {

// the parts, in the order LB and RB go through them
enum Part : int { kDrums, kBass, kGuitar, kKeys, kParts };
const char* PartName(int part);

// The lane of a five-lane highway whose color is each part's: drums green, bass
// red, guitar yellow, keys orange. Blue would be the vocals'.
constexpr std::array<int, kParts> kPartSlots{0, 1, 2, 4};

// The lanes -------------------------------------------------------------------

// Which notes are one: for each of `ticks`, in order, the first of the notes hit
// together with it. RB3 keeps a drum hit with others as a note of its own, and a
// chord's too if they're held for different times. As close as this is together,
// as GameGemList::MergeChordGems has it.
constexpr int kTogetherTicks = 10;
std::vector<size_t> HitTogether(std::span<const int> ticks);

// A drum chart on two lanes, one per note: the kick is the left and the snare
// the right, each taking the cymbal or tom it's hit with along; hit alone, a
// yellow is the left and the others the right, changing sides while they
// repeat fast. The kick with the snare, or with a green or blue (an accent),
// is both.
std::vector<uint32_t> ReduceDrums(std::span<const two_lanes::Note> notes);

// Notes in one roll (a tremolo, a drum roll) all go in the first's lanes, so
// it's one lane tapped fast. `rolls`: for each note, the lanes of the roll
// it's in as the song has them, 0 for none.
void HoldRolls(std::span<const uint32_t> rolls, std::vector<uint32_t>& lanes);

// The song --------------------------------------------------------------------

struct ChartNote {
    float ms = 0;
    int lanes = 1;
};
// each part's notes in time order; none for a part the song hasn't
using Charts = std::array<std::vector<ChartNote>, kParts>;

// a part with fewer notes than this isn't offered
constexpr int kFewestNotes = 10;

// Where the checkpoints are: the song's sections (`sections`, their starts in
// ms, in order), the short ones joined to the one before so each stretch is
// at least kShortestStretchMs, the last too. The first stretch starts the
// song, so the first value is 0 and each other one is a checkpoint.
constexpr float kShortestStretchMs = 15000;
std::vector<float> PlanStretches(std::span<const float> sections, float last_note_ms);

constexpr int kFirstCap = 4;
constexpr int kCapStep = 3;

// The streak that starts paying, the notes between bonuses, the first bonus
// and the most times over it one gets to be. At its most that's 50 a note, two
// more on the multiplier: worth having, but not worth staying on an easy part for.
constexpr int kBonusStreak = 30;
constexpr int kBonusEvery = 10;
constexpr int kBonusPoints = 50;
constexpr int kBonusMost = 10;

// One play of a song
class Run {
public:
    Run() = default;
    Run(const Charts& charts, std::vector<float> stretches);

    // from the start again
    void Reset();

    bool Has(int part) const { return part >= 0 && part < kParts && has_[part]; }
    // where the part's road is, from the left: the parts the song has, side by side
    int Place(int part) const;
    // how far right of the part's road the middle of them all is, in roads
    float Middle(int part) const;
    // the next part `steps` along (left negative) that the song has, stopping at the ends
    int Step(int part, int steps) const;

    int Level(int part) const { return level_[part]; }
    int Cap() const { return cap_; }
    bool AtCap(int part) const { return level_[part] >= cap_; }
    // notes hit toward the part's next multiplier, and how many it takes in
    // this stretch; all of them at the cap
    int Fill(int part) const;
    int Needed() const { return needed_.empty() ? 1 : needed_[stretch_]; }
    // the part has too few notes in this stretch to count at the checkpoint
    bool Resting(int part) const;
    // the lowest multiplier of the parts that count now, which the next
    // checkpoint's cap is worked out from
    int Lowest() const;

    size_t Stretch() const { return stretch_; }
    size_t Stretches() const { return starts_.size(); }
    // how far through this stretch `ms` is, 0 to 1
    float StretchDone(float ms) const;

    void Hit(int part, int notes);
    // The song is at `ms`: passes any checkpoints up to there. True if there
    // was one.
    bool Advance(float ms);
    // The player's streak is now `streak`: the bonus points it pays, 0 mostly
    int Streak(int streak);
    // the streak is a paying one
    bool OnFire() const { return streak_ >= kBonusStreak; }

private:
    std::array<bool, kParts> has_{};
    std::vector<float> starts_;
    float end_ = 0;
    std::vector<int> needed_;                       // for each stretch
    std::vector<std::array<bool, kParts>> resting_;

    size_t stretch_ = 0;
    int cap_ = kFirstCap;
    std::array<int, kParts> level_{1, 1, 1, 1};
    std::array<int, kParts> fill_{};
    int streak_ = 0;
    int paid_ = 0;  // bonuses this streak has paid
};

// How many times harder than the part `own` alone the song's star scores are:
// what a good player scores, by a simple way of playing (raise the part to the
// cap, go to the lowest, repeat), over that part's notes at `most`, the
// highest multiplier the game gives it (4, 6 for bass), which is what the game
// works its star scores out from. 1 if either can't be worked out.
double StarScale(const Charts& charts, const std::vector<float>& stretches, int own, int most);

// The look --------------------------------------------------------------------

// How far the camera still has to go, `ms` into going `from` (in roads) to the
// part changed to: it starts and stops gently
constexpr float kSlideMs = 250;
float SlideLeft(float from, float ms);

// How far right of the played part's road the camera is, in roads: `left` as
// SlideLeft has it, `middle` as Run::Middle does. It goes only this much of the
// way from the middle of the roads to the part's, so they all stay in view.
constexpr float kFollow = 0.3f;
float CameraAt(float left, float middle);

// The ladder: a row for each multiplier, the parts on the rows of theirs. It
// starts at the lowest of the parts that count and goes up to the highest any
// can get to now or after the checkpoint, and climbs as they do.
constexpr int kLadderRows = 5;
struct Ladder {
    int bottom = 1;
    int top = kLadderRows;
    // the row a multiplier is on, from the top; one below the ladder is on its last
    int Row(int level) const;
};
// `lowest` as Run::Lowest has it, 0 for none
Ladder LadderFor(int lowest, int cap, int next_cap);

}  // namespace band3::blitz
