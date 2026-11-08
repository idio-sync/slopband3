#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Steam Input on Linux, kept apart from SDL so it can be unit tested.
// src/Input/steam_input.cpp feeds it from SDL.
//
// A game Steam launches gets one virtual Xbox 360 pad (28de:11ff) for each
// controller Steam Input handles, and Steam asks SDL to hide the controllers
// themselves (SDL_GAMECONTROLLER_IGNORE_DEVICES). SDL learns which controller
// is behind each pad from a file Steam writes, and that file lags behind
// hotplugs: a pad that connects can take the name and ids of the controller
// that had its number before, or none ("Steam Virtual Gamepad"), and the
// SDK reads a pad's type once, as it connects. So drums played as a guitar,
// pads took each other's names, and the Deck's own controls were taken for
// another controller. Steam also hides controllers it makes no pad for (an
// Xbox 360 wireless receiver's, at times), which then can't play at all.
//
// So band3 has SDL read the controllers themselves too (SteamHiddenDevices),
// and leaves out each Steam pad that copies one of them. Which ones do is
// told by input: a copy presses what its controller presses, a few
// milliseconds later. Until a pad has pressed anything, the ids Steam gives
// it are the guess, and a pad Steam hasn't named yet is taken for a copy. A
// pad that copies nothing band3 reads (the Deck's own controls, a controller
// only Steam can read) keeps playing. Steam was seen to feed its copies
// nothing at all while band3 read their controllers, so for them the guess is
// what counts; input tells apart the pads that do play.

namespace band3::input {

// SDL_GAMECONTROLLER_IGNORE_DEVICES as Steam sets it ("0xVVVV/0xPPPP,..."),
// keeping only Valve's own devices (the Deck's and Steam Controllers' lizard
// mode and the like, which only Steam reads properly): the others SDL reads
// alongside Steam's pads
std::string SteamHiddenDevices(std::string_view ignore_list);

// the number of devices an ignore list names
size_t IgnoreListSize(std::string_view ignore_list);

// One controller SDL reads, at one poll.
struct PadSample {
    // SDL's instance id, never reused in a run
    uint32_t id = 0;
    // one of Steam Input's virtual pads
    bool steam = false;
    // as SDL reports them: for a Steam pad, the controller Steam says it has
    uint16_t vendor = 0;
    uint16_t product = 0;
    // a bit per SDL_GamepadButton held
    uint32_t buttons = 0;
};

class SteamPadMatcher {
public:
    // presses this far apart, either way, are the same press
    static constexpr uint64_t kWindowMs = 80;
    // a pair's score: +1 for a press both made, -1 for one only one made
    static constexpr int kCopyScore = 3;
    static constexpr int kApartScore = -2;
    static constexpr int kMaxScore = 8;
    // a controller SDL lets go of keeps its copies left out this long, as
    // Steam takes its pad away a moment later: they'd join the game as a
    // player of their own for that moment otherwise
    static constexpr uint64_t kGoneGraceMs = 1500;

    // Takes the controllers SDL has at `now_ms` (every few milliseconds).
    // True when a Steam pad's verdict changed, or a Steam pad came or went.
    bool Update(const std::vector<PadSample>& pads, uint64_t now_ms);

    // whether Steam pad `id` copies a controller SDL reads itself (false for
    // an id it doesn't know)
    bool IsCopy(uint32_t id) const;

    // why: the controller it was matched to by input, or 0 when the verdict
    // is the guess from Steam's ids
    uint32_t MatchedTo(uint32_t id) const;

private:
    struct Press {
        uint64_t time = 0;
        uint32_t mask = 0;
        bool scored = false;
    };
    struct Pad {
        bool steam = false;
        uint16_t vendor = 0;
        uint16_t product = 0;
        uint32_t buttons = 0;
        std::vector<Press> presses;
        // SDL let go of it then (a controller SDL reads itself), 0 while it's there
        uint64_t gone_at = 0;
    };
    struct Pair {
        int score = 0;
        // reached kCopyScore and hasn't fallen to 0 since
        bool confirmed = false;
    };
    struct Verdict {
        bool copy = false;
        uint32_t matched = 0;
        bool operator==(const Verdict&) const = default;
    };

    // the presses `pad` made within kWindowMs of `time`
    static uint32_t PressedNear(const Pad& pad, uint64_t time);
    void Score(uint32_t steam, uint32_t real, bool both);
    Verdict Decide(uint32_t steam_id, const Pad& steam) const;

    std::map<uint32_t, Pad> pads_;
    // by (Steam pad, controller SDL reads itself)
    std::map<std::pair<uint32_t, uint32_t>, Pair> pairs_;
    std::map<uint32_t, Verdict> verdicts_;
};

}
