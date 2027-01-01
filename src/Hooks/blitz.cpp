#include "src/Hooks/blitz.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/guest_layout.h"
#include "src/Hooks/blitz_road.h"
#include "src/Hooks/song_gems.h"
#include "src/Hooks/song_pause.h"
#include "src/Hooks/two_lane_model.h"
#include "src/Hooks/two_lanes.h"
#include "src/Input/song_state.h"
#include "src/settings.h"

// Blitz (gamepad_blitz): one player plays the song's drums, bass, guitar and
// keys, a part at a time, on two lanes (two_lanes.cpp), as in Rock Band Blitz.
//
// To the game it's a song with one guitarist or bassist, whose track is theirs
// throughout. A track has a chart for each of four difficulties, and the game
// can change difficulty mid-song (GemPlayer::ChangeDifficulty, the pause
// menu's). So once the song is loaded, the other parts' charts at the
// player's difficulty change places with the track's other three, and changing
// parts is that same change of difficulty, without what it costs: the score,
// overdrive and streak stay. Nothing is made or freed, only pointers trade
// places, so the song's tracks clean up as ever.
//
// What belongs to a part apart from its chart goes along: its rolls (looked up
// in its own track, PartRolls) and its audio (the track's TrackInfo is pointed
// at the part's stem, so misses mute what's being played). The overdrive
// phrases stay the player's own part's, over whichever notes are there.
//
// The multiplier is the part's from blitz_model.h, in place of the streak's
// (Player::GetIndividualMultiplier), and the streak meter shows it. There are
// no solos: they'd be the player's own part's. The star scores are scaled to
// what the multipliers can reach.
//
// Everything here runs on the game's thread; the song's setup, as it loads,
// is done before g_on says so. Only the snapshot is for others.
//
// rb3-xenon: src/band3/game (GemPlayer.cpp, SongDB.cpp, Player.cpp, Scoring.cpp),
// src/system/beatmatch (SongData.cpp, MasterAudio.cpp),
// src/system/bandobj (BandTrack.cpp, GemTrackDir.cpp, StreakMeter.cpp).

extern "C" void __imp__GemPlayer__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemPlayer__ChangeDifficulty(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemPlayer__Miss(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemPlayer__SpuriousMiss(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemPlayer__Pass(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MsgSource__Export_827677D8(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemPlayer__CheckSolo(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemPlayer__HandleSoloGem(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Player__GetIndividualMultiplier(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongData__RollStartsAt(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongData__GetNextRoll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongData__GetRollingSlotsAtTick(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemTrackDir__SetStreak(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemTrackDir__RefreshStreakMeter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__StreakMeter__SetMultiplier(PPCContext& ctx, uint8_t* base);
REX_EXTERN(GemPlayer__FinishAllHeldNotes);
REX_EXTERN(GemPlayer__ResetGemStates);
REX_EXTERN(GemPlayer__IgnoreGemsUntil);
REX_EXTERN(GemStatus__Resize);
REX_EXTERN(GemTrack__ChangeDifficulty);
REX_EXTERN(GemTrackDir__SetStreak);
REX_EXTERN(BandTrack__SetMaxMultiplier);
REX_EXTERN(Player__AddPoints);
REX_EXTERN(SongDB__ChangeDifficulty);
REX_EXTERN(SongDB__ClearArpeggioPhrases);
REX_EXTERN(SongDB__ClearQuarantinedPhrases);
REX_EXTERN(SongDB__SetupTrackPhrases);
REX_EXTERN(SongDB__GetBaseScores);
REX_EXTERN(SongData__GetDrumFillInfo);
REX_EXTERN(MasterAudio__ResetTrack_8277F918);
REX_EXTERN(MasterAudio__SetTrack);
REX_EXTERN(MasterAudio__SetFX_8277E928);
REX_EXTERN(MsToTick);
REX_EXTERN(TickToMs);

namespace {

namespace guest = band3::guest;
namespace blitz = band3::blitz;
namespace two_lanes = band3::two_lanes;
using namespace band3::song_gems;
using blitz::kParts;

constexpr uint32_t kTheGameMode = 0x82E02530;  // GameMode*
constexpr uint32_t kGameModeMode = 28;         // its mMode (Symbol)
constexpr uint32_t kTheSongDB = 0x82E023F8;    // SongDB*
// SongDB: mSongData +4, mCodaStartTick +24, mPracticeSections +32 (36 bytes
// each, start tick +4)
constexpr uint32_t kSongDB_SongData = 4;
constexpr uint32_t kSongDB_CodaStart = 24;
constexpr uint32_t kSongDB_Sections = 32;
constexpr uint32_t kSectionSize = 36;
constexpr uint32_t kSection_Start = 4;
// SongData: mTrackInfos (a TrackInfo* per track) +0x44; TrackInfo: audio track
// +12, TrackType +16
constexpr uint32_t kSongData_TrackInfos = 0x44;
constexpr uint32_t kTrackInfo_Audio = 12;
constexpr uint32_t kTrackInfo_Type = 16;
// its PhraseAnalyzer* +200; PhraseAnalyzer's raw phrases (24 bytes each: end
// tick +12) +20
constexpr uint32_t kSongData_PhraseAnalyzer = 200;
constexpr uint32_t kAnalyzer_RawPhrases = 20;
constexpr uint32_t kRawPhraseSize = 24;
constexpr uint32_t kRawPhrase_End = 12;
// FillInfo: mFills (12 bytes each: start tick +0, end tick +4) +16
constexpr uint32_t kFillInfo_Fills = 16;
constexpr uint32_t kFillSize = 12;
// GemPlayer: mGemStatus +776, mTrack (GemTrack*) +0x3A4; GemStatus: a byte of
// flags a note +0, notes hit +12, missed +16. Its BeatMatchSink, which the
// notes' results are called on, is +768.
constexpr uint32_t kGemPlayer_Sink = 768;
constexpr uint32_t kGemStatus_Ignored = 8;
constexpr uint32_t kGemPlayer_GemStatus = 776;
constexpr uint32_t kGemPlayer_Track = 0x3A4;
constexpr uint32_t kGemStatus_Hits = 12;
constexpr uint32_t kGemStatus_Misses = 16;
// the message GemPlayer::Pass sends (a static Message, its DataArray* +4)
constexpr uint32_t kPassMessage = 0x82E02FD0;
// GemTrackDir: its StreakMeter* +64. StreakMeter: the multiplier +476, and the
// one its number was last set to +824
constexpr uint32_t kTrackDir_StreakMeter = 64;
constexpr uint32_t kStreakMeter_Multiplier = 476;
constexpr uint32_t kStreakMeter_Shown = 824;
// Performer: mStats +0x10, whose notes ignored are at +0xC
constexpr uint32_t kPlayer_NotesIgnored = 0x10 + 0xC;
// Scoring: mStarThresholds (vector<int>), the band's, +192. PlayerScoreInfo, 32
// bytes: the player's thresholds (vector<int>) +20
constexpr uint32_t kScoring_Thresholds = 192;
constexpr uint32_t kScoreInfoSize = 32;
constexpr uint32_t kScoreInfo_Thresholds = 20;
constexpr uint32_t kUnreachable = 999999999;

constexpr int kDifficulties = 4;
// a sustain as short as this is a plain note to the game's parser
constexpr int kShortSustainTicks = 160;
// the gap left between a sustain cut short and the next note
constexpr int kSustainGapTicks = 60;
// changing parts lets this much of the new one go by without a miss, for the
// player to see what's coming
constexpr float kGraceMs = 300;
// and what's played on the last of those notes comes up to this much later
constexpr float kGraceLateMs = 100;
// before any time in a song, whose count-in is under 0
constexpr float kNoGrace = std::numeric_limits<float>::lowest();
// Rock Band 3 Deluxe takes the number off the streak meter at the song's first
// miss, as it's 1x from there in any other game. How long after to put it back,
// once the meter has finished.
constexpr float kNumberBackMs = 500;
// a song without sections has a checkpoint this often
constexpr float kTimeStretchMs = 30000;
// the streak meter's most, past any song's
constexpr int kMostMultiplier = 999;

// a part's TrackType: drums, bass, guitar, keys
constexpr std::array<uint32_t, kParts> kTrackTypes{0, 2, 1, 4};

struct Song {
    uint32_t song_data = 0;
    int32_t track = -1;  // the player's
    int pad = -1;
    int own = blitz::kGuitar;  // the part that is
    uint32_t difficulty = 0;   // the player's
    // each part's own track, -1 without one, and its audio track
    std::array<int32_t, kParts> source{-1, -1, -1, -1};
    std::array<uint32_t, kParts> audio{};
    // the difficulty of the player's track each part's chart is at now
    std::array<uint32_t, kParts> at{};
    int current = blitz::kGuitar;
    std::vector<float> stretches;
    blitz::Run run;
    double star_scale = 1;
    bool road = false;  // blitz_road, as the song loaded
    // the notes hit and missed as last read; -1 to read them afresh
    int hits = -1;
    int streak = 0;  // the game's, as it last showed it
    int last_streak = 0;  // and as it was a frame before
    uint32_t streak_dir = 0;  // the highway's BandTrack, which shows it
    float grace_until = kNoGrace;  // what's played before this isn't a miss
    bool broken = false;      // the streak has been, since the song started
    float number_back_at = -1;  // when to put the streak meter's number back
};
Song g_song;
// the song is being loaded for Blitz, and it's ready
bool g_loading = false;
std::atomic<bool> g_on{false};
// the game's MasterAudio and the player's UserGuid, as the player last took
// their stem
struct Owner {
    uint32_t audio = 0;
    int32_t track = -1;
    std::array<uint32_t, 4> guid{};
    bool reverb = false;  // their overdrive's is on
};
Owner g_owner;
uint32_t g_scoring = 0;  // the Scoring that last worked out the star scores
bool g_showing_streak = false;  // in our GemTrackDir::SetStreak
bool g_passing_ignored = false;  // in GemPlayer::Pass, with a note let go by

std::mutex g_now_mutex;
blitz::Snapshot g_now;

bool On() { return g_on.load(std::memory_order_acquire); }

// `player` is the one playing Blitz
bool IsBlitzer(uint8_t* base, uint32_t player) {
    return On() && player &&
           static_cast<int32_t>(REX_LOAD_U32(player + guest::kPlayerTrack)) == g_song.track;
}

float CallTickToMs(const PPCContext& ctx, uint8_t* base, int tick) {
    PPCContext call = CallContext(ctx);
    call.f1.f64 = static_cast<double>(tick);
    TickToMs(call, base);
    return static_cast<float>(call.f1.f64);
}
int CallMsToTick(const PPCContext& ctx, uint8_t* base, float ms) {
    PPCContext call = CallContext(ctx);
    call.f1.f64 = static_cast<double>(ms);
    MsToTick(call, base);
    return static_cast<int>(call.f1.f64);
}

uint32_t TrackInfo(uint8_t* base, uint32_t song_data, int32_t track) {
    return REX_LOAD_U32(REX_LOAD_U32(song_data + kSongData_TrackInfos) + track * 4);
}
uint32_t DifficultyAt(uint8_t* base, uint32_t song_data, int32_t track) {
    return REX_LOAD_U32(song_data + kSongData_TrackDifficulties) + track * 4;
}

// Getting the parts ready --------------------------------------------------------

// the parts the song has: the first track of each type
void FindParts(uint8_t* base, Song& song) {
    const uint32_t infos = REX_LOAD_U32(song.song_data + kSongData_TrackInfos);
    const int count =
        static_cast<int>(REX_LOAD_U32(song.song_data + kSongData_TrackInfos + 4) - infos) / 4;
    for (int t = 0; t < count; t++) {
        const uint32_t info = REX_LOAD_U32(infos + t * 4);
        if (!info || static_cast<int32_t>(REX_LOAD_U32(info + kTrackInfo_Audio)) < 0) continue;
        if (TrackListSlots(base, song.song_data, t).size() < kDifficulties) continue;
        for (int p = 0; p < kParts; p++) {
            if (REX_LOAD_U32(info + kTrackInfo_Type) != kTrackTypes[p]) continue;
            if (t == song.track) song.own = p;
            if (song.source[p] < 0 || t == song.track) {
                song.source[p] = t;
                song.audio[p] = REX_LOAD_U32(info + kTrackInfo_Audio);
            }
        }
    }
}

// the lanes of the song's own roll each note of `gems` is in, 0 for none
std::vector<uint32_t> RollsOf(const PPCContext& ctx, uint8_t* base, uint32_t song_data, int32_t track,
                              uint32_t difficulty, const Gems& gems) {
    const uint32_t at = DifficultyAt(base, song_data, track);
    const uint32_t was = REX_LOAD_U32(at);
    REX_STORE_U32(at, difficulty);
    std::vector<uint32_t> rolls(gems.count);
    for (uint32_t i = 0; i < gems.count; i++) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = song_data;
        call.r4.s64 = track;
        call.r5.s64 = static_cast<int32_t>(REX_LOAD_U32(gems.At(i) + kGem_Tick));
        __imp__SongData__GetRollingSlotsAtTick(call, base);
        rolls[i] = call.r3.u32;
    }
    REX_STORE_U32(at, was);
    return rolls;
}

// Makes one note of each lot hit together, with all their slots, held as long as
// the longest
void JoinChords(uint8_t* base, uint32_t list) {
    const Gems gems = GemsOf(base, list);
    std::vector<int> ticks(gems.count);
    for (uint32_t i = 0; i < gems.count; i++) {
        ticks[i] = static_cast<int32_t>(REX_LOAD_U32(gems.At(i) + kGem_Tick));
    }
    const std::vector<size_t> first = blitz::HitTogether(ticks);
    uint32_t count = 0;
    for (uint32_t i = 0; i < gems.count; i++) {
        const uint32_t gem = gems.At(i);
        if (first[i] == i) {
            // a note owns nothing, so its bytes are all of it
            if (count != i) std::memcpy(base + gems.At(count), base + gem, kGemSize);
            count++;
            continue;
        }
        const uint32_t chord = gems.At(count - 1);
        REX_STORE_U32(chord + kGem_Slots, REX_LOAD_U32(chord + kGem_Slots) | REX_LOAD_U32(gem + kGem_Slots));
        if (REX_LOAD_U16(gem + kGem_DurationTicks) > REX_LOAD_U16(chord + kGem_DurationTicks)) {
            REX_STORE_U16(chord + kGem_DurationTicks, REX_LOAD_U16(gem + kGem_DurationTicks));
            REX_STORE_U16(chord + kGem_DurationMs, REX_LOAD_U16(gem + kGem_DurationMs));
            const uint8_t flags = REX_LOAD_U8(chord + kGem_Flags) & static_cast<uint8_t>(~kGemNoSustain);
            REX_STORE_U8(chord + kGem_Flags, flags | (REX_LOAD_U8(gem + kGem_Flags) & kGemNoSustain));
        }
    }
    if (count != gems.count) REX_STORE_U32(list + kGemList_End, gems.At(count));
}

// Puts another part's chart on two lanes, for a guitar's highway: no HOPOs or
// cymbals, and no note held into the next, as keys can be
void MakePlayable(const PPCContext& ctx, uint8_t* base, uint32_t song_data, int32_t track, int part,
                  uint32_t difficulty, uint32_t list) {
    JoinChords(base, list);
    const Gems gems = GemsOf(base, list);
    std::vector<two_lanes::Note> notes(gems.count);
    for (uint32_t i = 0; i < gems.count; i++) {
        notes[i].ms = std::bit_cast<float>(REX_LOAD_U32(gems.At(i) + kGem_Ms));
        notes[i].slots = REX_LOAD_U32(gems.At(i) + kGem_Slots);
    }
    std::vector<uint32_t> lanes =
        part == blitz::kDrums ? blitz::ReduceDrums(notes) : two_lanes::Reduce(notes);
    blitz::HoldRolls(RollsOf(ctx, base, song_data, track, difficulty, gems), lanes);
    for (uint32_t i = 0; i < gems.count; i++) {
        const uint32_t gem = gems.At(i);
        uint8_t flags = REX_LOAD_U8(gem + kGem_Flags) & static_cast<uint8_t>(~(kGemNoStrum | kGemCymbal));
        if (i + 1 < gems.count && !(flags & kGemNoSustain)) {
            const int room = static_cast<int32_t>(REX_LOAD_U32(gems.At(i + 1) + kGem_Tick)) -
                             static_cast<int32_t>(REX_LOAD_U32(gem + kGem_Tick));
            const int ticks = REX_LOAD_U16(gem + kGem_DurationTicks);
            if (ticks > room) {
                const int cut = std::max(room - kSustainGapTicks, 1);
                const int ms = REX_LOAD_U16(gem + kGem_DurationMs);
                REX_STORE_U16(gem + kGem_DurationTicks, static_cast<uint16_t>(cut));
                REX_STORE_U16(gem + kGem_DurationMs, static_cast<uint16_t>(ms * cut / ticks));
                if (cut <= kShortSustainTicks) flags |= kGemNoSustain;
            }
        }
        REX_STORE_U32(gem + kGem_Slots, lanes[i]);
        REX_STORE_U32(gem + kGem_Mark, 0);
        REX_STORE_U8(gem + kGem_Flags, flags);
    }
}

// A Big Rock Ending is played on the player's track whatever the part, so the
// notes in it go, as SongDB::DisableCodaGems takes a part's own
void TakeCodaNotes(const PPCContext& ctx, uint8_t* base, uint32_t song_db, const Song& song) {
    const int coda = static_cast<int32_t>(REX_LOAD_U32(song_db + kSongDB_CodaStart));
    if (coda < 0) return;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = song.song_data;
    call.r4.s64 = song.track;
    SongData__GetDrumFillInfo(call, base);
    const uint32_t info = call.r3.u32;
    if (!info) return;
    const uint32_t end = REX_LOAD_U32(info + kFillInfo_Fills + 4);
    if (end == REX_LOAD_U32(info + kFillInfo_Fills)) return;
    const int fill_start = static_cast<int32_t>(REX_LOAD_U32(end - kFillSize));
    const int fill_end = static_cast<int32_t>(REX_LOAD_U32(end - kFillSize + 4));
    if (fill_start < coda) return;
    for (int p = 0; p < kParts; p++) {
        if (song.source[p] < 0 || p == song.own) continue;
        for (const uint32_t list : TrackLists(base, song.song_data, song.source[p])) {
            const Gems gems = GemsOf(base, list);
            for (uint32_t i = 0; i < gems.count; i++) {
                const int tick = static_cast<int32_t>(REX_LOAD_U32(gems.At(i) + kGem_Tick));
                if (tick >= fill_start && tick <= fill_end) {
                    REX_STORE_U8(gems.At(i) + kGem_Players, kGemPlayersCoda);
                }
            }
        }
    }
}

// where the song's sections start, in ms
std::vector<float> SectionStarts(const PPCContext& ctx, uint8_t* base, uint32_t song_db) {
    std::vector<float> starts;
    const uint32_t end = REX_LOAD_U32(song_db + kSongDB_Sections + 4);
    for (uint32_t s = REX_LOAD_U32(song_db + kSongDB_Sections); s < end; s += kSectionSize) {
        starts.push_back(
            CallTickToMs(ctx, base, static_cast<int32_t>(REX_LOAD_U32(s + kSection_Start))));
    }
    std::sort(starts.begin(), starts.end());
    return starts;
}

// Trades the other parts' charts at the player's difficulty with the player's
// track's other difficulties; doing it again puts them back
void TradeCharts(uint8_t* base, const Song& song) {
    const std::vector<uint32_t> own = TrackListSlots(base, song.song_data, song.track);
    for (int p = 0; p < kParts; p++) {
        if (song.source[p] < 0 || p == song.own) continue;
        const uint32_t theirs =
            TrackListSlots(base, song.song_data, song.source[p])[song.difficulty];
        const uint32_t ours = own[song.at[p]];
        const uint32_t list = REX_LOAD_U32(theirs);
        REX_STORE_U32(theirs, REX_LOAD_U32(ours));
        REX_STORE_U32(ours, list);
    }
}

// the parts' charts at the player's difficulty onto the player's track, and the
// rules for them
void DealCharts(uint8_t* base, Song& song) {
    // the player's own part stays where it is, so the game's own loading and
    // its change of difficulty find it
    uint32_t next = 0;
    for (int p = 0; p < kParts; p++) {
        if (p == song.own) {
            song.at[p] = song.difficulty;
            continue;
        }
        if (next == song.difficulty) next++;
        song.at[p] = next++;
    }
    TradeCharts(base, song);
    blitz::Charts charts;
    const std::vector<uint32_t> lists = TrackLists(base, song.song_data, song.track);
    for (int p = 0; p < kParts; p++) {
        if (song.source[p] < 0) continue;
        const Gems gems = GemsOf(base, lists[song.at[p]]);
        for (uint32_t i = 0; i < gems.count; i++) {
            const uint32_t gem = gems.At(i);
            if (REX_LOAD_U8(gem + kGem_Players) == kGemPlayersCoda) continue;
            charts[p].push_back({std::bit_cast<float>(REX_LOAD_U32(gem + kGem_Ms)),
                                 std::popcount(REX_LOAD_U32(gem + kGem_Slots))});
        }
    }
    song.run = blitz::Run(charts, song.stretches);
    song.star_scale =
        blitz::StarScale(charts, song.stretches, song.own, song.own == blitz::kBass ? 6 : 4);
    song.current = song.own;
    song.hits = -1;
    song.broken = false;
    song.grace_until = kNoGrace;
    song.number_back_at = -1;
}

// scales a vector<int> of star scores
void ScaleScores(uint8_t* base, uint32_t scores, double scale) {
    const uint32_t end = REX_LOAD_U32(scores + 4);
    for (uint32_t at = REX_LOAD_U32(scores); at < end; at += 4) {
        const uint32_t score = REX_LOAD_U32(at);
        if (score && score < kUnreachable) {
            REX_STORE_U32(at, static_cast<uint32_t>(std::lround(score * scale)));
        }
    }
}

void ScaleStars(const PPCContext& ctx, uint8_t* base, uint32_t scoring) {
    const uint32_t song_db = REX_LOAD_U32(kTheSongDB);
    if (!scoring || !song_db) return;
    ScaleScores(base, scoring + kScoring_Thresholds, g_song.star_scale);
    PPCContext call = CallContext(ctx);
    call.r3.u64 = song_db;
    SongDB__GetBaseScores(call, base);
    const uint32_t end = REX_LOAD_U32(call.r3.u32 + 4);
    for (uint32_t info = REX_LOAD_U32(call.r3.u32); info < end; info += kScoreInfoSize) {
        ScaleScores(base, info + kScoreInfo_Thresholds, g_song.star_scale);
    }
}

// Changing parts -----------------------------------------------------------------

// Makes the player's track sound as `part`: the stem it was becomes background
// audio, as a leaving player's does, and the new one the player's
void TakeStem(const PPCContext& ctx, uint8_t* base, int part) {
    const uint32_t info = TrackInfo(base, g_song.song_data, g_song.track);
    if (REX_LOAD_U32(info + kTrackInfo_Audio) == g_song.audio[part]) return;
    const bool known = g_owner.audio && g_owner.track == g_song.track &&
                       REX_LOAD_U32(g_owner.audio + guest::kMasterAudioSongData) == g_song.song_data;
    const auto reset = [&](bool playing) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = g_owner.audio;
        call.r4.s64 = g_song.track;
        call.r5.u64 = playing;
        MasterAudio__ResetTrack_8277F918(call, base);
    };
    const auto reverb = [&](bool on) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = g_owner.audio;
        call.r4.s64 = g_song.track;
        call.r5.u64 = 1;  // kFXCore1, as GemPlayer::SetReverb
        call.r6.u64 = on;
        MasterAudio__SetFX_8277E928(call, base);
    };
    const bool deployed = known && g_owner.reverb;
    if (deployed) reverb(false);
    if (known) reset(false);
    REX_STORE_U32(info + kTrackInfo_Audio, g_song.audio[part]);
    if (!known) return;
    reset(true);
    if (deployed) reverb(true);
    PPCContext call = CallContext(ctx);
    // the player's UserGuid, on the stack above the call's own
    const uint32_t guid = ctx.r1.u32 - 0x100;
    for (uint32_t i = 0; i < g_owner.guid.size(); i++) REX_STORE_U32(guid + i * 4, g_owner.guid[i]);
    call.r3.u64 = g_owner.audio + guest::kMasterAudioSink;
    call.r4.u64 = guid;
    call.r5.s64 = g_song.track;
    MasterAudio__SetTrack(call, base);
}

// GemPlayer::ChangeDifficulty's steps for the notes, in an order that keeps
// the overdrive phrases: the notes gone by are ignored while there are none,
// so none is won for them.
void ChangePart(const PPCContext& ctx, uint8_t* base, uint32_t player, float ms, int part) {
    const uint32_t song_db = REX_LOAD_U32(kTheSongDB);
    const uint32_t status = REX_LOAD_U32(player + kGemPlayer_GemStatus);
    const uint32_t highway = REX_LOAD_U32(player + kGemPlayer_Track);
    if (!song_db || !status || !highway) return;
    const uint32_t hits = REX_LOAD_U32(status + kGemStatus_Hits);
    const uint32_t misses = REX_LOAD_U32(status + kGemStatus_Misses);
    const uint32_t ignored = REX_LOAD_U32(player + kPlayer_NotesIgnored);
    const int32_t track = g_song.track;

    PPCContext call = CallContext(ctx);
    call.r3.u64 = player;
    call.f1.f64 = ms;
    GemPlayer__FinishAllHeldNotes(call, base);
    TakeStem(ctx, base, part);
    g_song.current = part;
    g_song.grace_until = ms + kGraceMs + kGraceLateMs;

    call = CallContext(ctx);
    call.r3.u64 = song_db;
    call.r4.s64 = track;
    SongDB__ClearArpeggioPhrases(call, base);
    call = CallContext(ctx);
    call.r3.u64 = song_db;
    call.r4.s64 = track;
    call.r5.u64 = g_song.at[part];
    SongDB__ChangeDifficulty(call, base);
    call = CallContext(ctx);
    call.r3.u64 = song_db;
    call.r4.s64 = track;
    SongDB__ClearQuarantinedPhrases(call, base);

    call = CallContext(ctx);
    call.r3.u64 = player;
    call.f1.f64 = ms;
    GemPlayer__ResetGemStates(call, base);
    const std::vector<uint32_t> lists = TrackLists(base, g_song.song_data, track);
    call = CallContext(ctx);
    call.r3.u64 = status;
    call.r4.u64 = GemsOf(base, lists[g_song.at[part]]).count;
    GemStatus__Resize(call, base);
    call = CallContext(ctx);
    call.r3.u64 = player;
    call.r4.s64 = CallMsToTick(ctx, base, ms + kGraceMs);
    GemPlayer__IgnoreGemsUntil(call, base);
    REX_STORE_U32(status + kGemStatus_Hits, hits);
    REX_STORE_U32(status + kGemStatus_Misses, misses);
    REX_STORE_U32(player + kPlayer_NotesIgnored, ignored);

    call = CallContext(ctx);
    call.r3.u64 = song_db;
    call.r4.s64 = track;
    SongDB__SetupTrackPhrases(call, base);
    // the highway draws the track's notes; the difficulty is only for its log
    call = CallContext(ctx);
    call.r3.u64 = highway;
    call.r4.u64 = g_song.difficulty;
    call.r5.s64 = CallMsToTick(ctx, base, ms);
    GemTrack__ChangeDifficulty(call, base);
    REXLOG_DEBUG("Blitz: {} at {:.1f} s, on {}x", blitz::PartName(part), ms / 1000,
                 g_song.run.Level(part));
}

// The song is in its Big Rock Ending, which the game scores by itself, so the
// part stays
bool InEnding(const PPCContext& ctx, uint8_t* base, float ms) {
    const uint32_t song_db = REX_LOAD_U32(kTheSongDB);
    const int coda = song_db ? static_cast<int32_t>(REX_LOAD_U32(song_db + kSongDB_CodaStart)) : -1;
    return coda >= 0 && CallMsToTick(ctx, base, ms) >= coda;
}

// The multiplier on the streak meter ----------------------------------------------

// what the highway is told to show: its wipe is streak / notes, the part's way
// to its next multiplier. Never 1x, which would break the streak, or the 4x or
// more that lights the track up, as it then stays lit for a lower part;
// StreakMeter::SetMultiplier has the real one.
void PartOnMeter(PPCRegister& streak, PPCRegister& multiplier, PPCRegister& notes) {
    const blitz::Run& run = g_song.run;
    streak.s64 = run.Fill(g_song.current);
    multiplier.s64 = std::clamp(run.Level(g_song.current), 2, 3);
    notes.s64 = run.Needed();
}

void ShowOnMeter(const PPCContext& ctx, uint8_t* base) {
    if (!g_song.streak_dir) return;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = g_song.streak_dir;
    call.r4.s64 = g_song.streak;
    call.r5.u64 = 1;
    call.r6.u64 = 1;
    call.r7.u64 = 0;
    GemTrackDir__SetStreak(call, base);
}

// Puts the streak meter's number back (kNumberBackMs), as if the multiplier had
// just gone up to what it is
void BringNumberBack(const PPCContext& ctx, uint8_t* base) {
    const uint32_t meter = g_song.streak_dir ? REX_LOAD_U32(g_song.streak_dir + kTrackDir_StreakMeter) : 0;
    if (!meter) return;
    REX_STORE_U32(meter + kStreakMeter_Multiplier, 1);
    REX_STORE_U32(meter + kStreakMeter_Shown, 1);
    ShowOnMeter(ctx, base);
}

// Each frame ---------------------------------------------------------------------

void AddPoints(const PPCContext& ctx, uint8_t* base, uint32_t player, int points) {
    // Player::AddPoints(float, bool multiplied, bool by the streak)
    PPCContext call = CallContext(ctx);
    call.r3.u64 = player;
    call.f1.f64 = points;
    Player__AddPoints(call, base);
}

void Publish(float ms) {
    const blitz::Run& run = g_song.run;
    std::lock_guard lock(g_now_mutex);
    g_now.show = true;
    g_now.road = g_song.road;
    g_now.plane = blitz::PlaneNow();
    for (int p = 0; p < kParts; p++) {
        g_now.parts[p] = {.has = run.Has(p),
                          .level = run.Level(p),
                          .fill = static_cast<float>(run.Fill(p)) / static_cast<float>(run.Needed()),
                          .at_cap = run.AtCap(p),
                          .resting = run.Resting(p)};
    }
    g_now.current = g_song.current;
    g_now.cap = run.Cap();
    g_now.lowest = run.Lowest();
    g_now.next_cap = run.Lowest() ? std::max(run.Cap(), run.Lowest() + blitz::kCapStep) : run.Cap();
    g_now.done = run.StretchDone(ms);
    g_now.stretch = static_cast<int>(run.Stretch()) + 1;
    g_now.stretches = static_cast<int>(run.Stretches());
    g_now.streak = g_song.streak;
    g_now.on_fire = run.OnFire();
}

// the notes hit since the last frame, checkpoints and the streak's bonuses
void KeepScore(const PPCContext& ctx, uint8_t* base, uint32_t player, float ms) {
    const uint32_t status = REX_LOAD_U32(player + kGemPlayer_GemStatus);
    if (!status) return;
    blitz::Run& run = g_song.run;
    const int hits = static_cast<int32_t>(REX_LOAD_U32(status + kGemStatus_Hits));
    bool changed = false;
    // fewer than before: the game started its count over
    if (g_song.hits >= 0 && hits > g_song.hits) {
        run.Hit(g_song.current, hits - g_song.hits);
        changed = true;
    }
    g_song.hits = hits;
    if (run.Advance(ms)) {
        changed = true;
        REXLOG_DEBUG("Blitz: checkpoint {} of {} at {:.1f} s, up to {}x now", run.Stretch(),
                     run.Stretches() - 1, ms / 1000, run.Cap());
        std::lock_guard lock(g_now_mutex);
        g_now.checkpoints++;
    }
    // the song's first miss
    if (!g_song.broken && g_song.streak < g_song.last_streak) {
        g_song.broken = true;
        g_song.number_back_at = ms + kNumberBackMs;
    }
    g_song.last_streak = g_song.streak;
    if (g_song.number_back_at >= 0 && ms >= g_song.number_back_at) {
        g_song.number_back_at = -1;
        BringNumberBack(ctx, base);
    }
    if (const int bonus = run.Streak(g_song.streak)) {
        AddPoints(ctx, base, player, bonus);
        std::lock_guard lock(g_now_mutex);
        g_now.bonuses++;
        g_now.bonus = bonus;
    }
    if (changed) ShowOnMeter(ctx, base);
    Publish(ms);
}

}  // namespace

namespace band3::blitz {

bool WantedNow(uint8_t* base) {
    if (!REXCVAR_GET(gamepad_blitz)) return false;
    const uint32_t mode = REX_LOAD_U32(kTheGameMode);
    const uint32_t name = mode ? REX_LOAD_U32(mode + kGameModeMode) : 0;
    return name && std::strcmp(rex::memory::GuestPtr<const char*>(base, name), "qp_coop") == 0;
}

void ForgetSong() {
    g_on.store(false, std::memory_order_release);
    g_loading = false;
    g_song = {};
    ForgetRoad();
    band3::input::SetBlitzPad(-1);
    std::lock_guard lock(g_now_mutex);
    g_now = {};
}

void Begin(uint32_t song_data, int32_t track, int pad) {
    g_song = {};
    g_song.song_data = song_data;
    g_song.track = track;
    g_song.pad = pad;
    // a headset draws the highway again from where its own camera is
    g_song.road = REXCVAR_GET(blitz_road) && !REXCVAR_GET(vr);
    g_loading = true;
}

void OnSongReady(PPCContext& ctx, uint8_t* base, uint32_t song_db) {
    if (!std::exchange(g_loading, false)) return;
    Song& song = g_song;
    if (REX_LOAD_U32(song_db + kSongDB_SongData) != song.song_data) return;
    FindParts(base, song);
    song.difficulty = REX_LOAD_U32(DifficultyAt(base, song.song_data, song.track));
    if (song.source[song.own] != song.track || song.difficulty >= kDifficulties) {
        REXLOG_WARN("Blitz: off, as track {} isn't one it knows", song.track);
        return;
    }
    // every difficulty, for one changed from the pause menu
    for (int p = 0; p < kParts; p++) {
        if (song.source[p] < 0 || p == song.own) continue;
        const std::vector<uint32_t> lists = TrackLists(base, song.song_data, song.source[p]);
        for (uint32_t d = 0; d < kDifficulties; d++) {
            MakePlayable(ctx, base, song.song_data, song.source[p], p, d, lists[d]);
        }
    }
    TakeCodaNotes(ctx, base, song_db, song);

    // the last note, whoever's
    float last = 0;
    for (int p = 0; p < kParts; p++) {
        if (song.source[p] < 0) continue;
        const Gems gems =
            GemsOf(base, TrackLists(base, song.song_data, song.source[p])[song.difficulty]);
        if (gems.count) {
            last = std::max(last, std::bit_cast<float>(REX_LOAD_U32(gems.At(gems.count - 1) + kGem_Ms)));
        }
    }
    std::vector<float> sections = SectionStarts(ctx, base, song_db);
    if (sections.empty()) {
        for (float ms = kTimeStretchMs; ms < last; ms += kTimeStretchMs) sections.push_back(ms);
    }
    song.stretches = PlanStretches(sections, last);
    DealCharts(base, song);
    g_on.store(true, std::memory_order_release);
    ScaleStars(ctx, base, g_scoring);
    band3::input::SetBlitzPad(song.pad);

    std::string parts;
    for (int p = 0; p < kParts; p++) {
        if (song.run.Has(p)) parts += (parts.empty() ? "" : ", ") + std::string(PartName(p));
    }
    REXLOG_INFO("Blitz: player {} has {}, starting on {}, with {} checkpoints; star scores x{:.2f}",
                song.pad + 1, parts, PartName(song.own), song.stretches.size() - 1, song.star_scale);
}

void OnRestart() {
    if (!On()) return;
    // on whichever part it was; the charts don't change
    g_song.run.Reset();
    g_song.hits = -1;
    g_song.streak = g_song.last_streak = 0;
    g_song.broken = false;
    g_song.grace_until = kNoGrace;
    g_song.number_back_at = -1;
    band3::input::TakePartSteps();
    std::lock_guard lock(g_now_mutex);
    g_now = {};
}

bool Playing(uint8_t* base) { return On() && REX_LOAD_U32(guest::kTheGame) != 0; }

bool PhrasePastNotes(uint8_t* base, uint32_t song_db, int32_t track, int32_t index) {
    if (!On() || track != g_song.track || REX_LOAD_U32(song_db + kSongDB_SongData) != g_song.song_data) {
        return false;
    }
    const Gems gems =
        GemsOf(base, TrackLists(base, g_song.song_data, track)[g_song.at[g_song.current]]);
    if (!gems.count) return true;
    const uint32_t analyzer = REX_LOAD_U32(g_song.song_data + kSongData_PhraseAnalyzer);
    const uint32_t phrase = REX_LOAD_U32(analyzer + kAnalyzer_RawPhrases) + index * kRawPhraseSize;
    return static_cast<int32_t>(REX_LOAD_U32(phrase + kRawPhrase_End)) >
           static_cast<int32_t>(REX_LOAD_U32(gems.At(gems.count - 1) + kGem_Tick));
}

void OnStarScores(PPCContext& ctx, uint8_t* base, uint32_t scoring) {
    // the first are worked out as the song loads, before Blitz is ready
    g_scoring = scoring;
    if (On()) ScaleStars(ctx, base, scoring);
}

void OnStem(uint8_t* base, uint32_t audio, uint32_t guid, int32_t track) {
    g_owner = {.audio = audio, .track = track, .reverb = g_owner.reverb};
    for (uint32_t i = 0; i < g_owner.guid.size(); i++) g_owner.guid[i] = REX_LOAD_U32(guid + i * 4);
}

void OnReverb(int32_t track, bool on) {
    if (track == g_owner.track) g_owner.reverb = on;
}

PartRolls::PartRolls(PPCContext& ctx, uint8_t* base) : base_(base) {
    if (!On() || ctx.r3.u32 != g_song.song_data || ctx.r4.s32 != g_song.track) return;
    const int32_t source = g_song.source[g_song.current];
    at_ = DifficultyAt(base, g_song.song_data, source);
    was_ = REX_LOAD_U32(at_);
    REX_STORE_U32(at_, g_song.difficulty);
    ctx.r4.s64 = source;
}

PartRolls::~PartRolls() {
    uint8_t* base = base_;
    if (at_) REX_STORE_U32(at_, was_);
}

bool RoadOn() { return On() && g_song.road; }

RoadSong RoadSongNow() {
    return {g_song.run, g_song.current, g_song.song_data, g_song.track, g_song.at};
}

Snapshot Now() {
    std::lock_guard lock(g_now_mutex);
    return g_now;
}

}  // namespace band3::blitz

// GemPlayer::Poll(float ms, const SongPos&): the player's frame. Parts change
// before it judges any notes.
extern "C" REX_FUNC(GemPlayer__Poll)
{
    const uint32_t player = ctx.r3.u32;
    if (!IsBlitzer(base, player)) {
        __imp__GemPlayer__Poll(ctx, base);
        return;
    }
    const float ms = static_cast<float>(ctx.f1.f64);
    if (const int steps = band3::input::TakePartSteps(); steps && !band3::song_pause::Paused()) {
        const int part = g_song.run.Step(g_song.current, steps);
        if (part != g_song.current && !InEnding(ctx, base, ms)) {
            ChangePart(ctx, base, player, ms, part);
            ShowOnMeter(ctx, base);
        }
    }
    const PPCContext saved = ctx;
    __imp__GemPlayer__Poll(ctx, base);
    KeepScore(saved, base, player, ms);
}

// The notes' results, called on the player's BeatMatchSink. The first moments of
// a part (kGraceMs) are for finding your place, so what's played then on a note
// let go by, or on none, doesn't end the streak.
//
// GemPlayer::Miss(float ms, int track, int slot, int note, ...) and
// SpuriousMiss(float ms, ...): a strum that hit nothing
extern "C" REX_FUNC(GemPlayer__Miss)
{
    if (IsBlitzer(base, ctx.r3.u32 - kGemPlayer_Sink) && ctx.f1.f64 < g_song.grace_until) return;
    __imp__GemPlayer__Miss(ctx, base);
}

extern "C" REX_FUNC(GemPlayer__SpuriousMiss)
{
    if (IsBlitzer(base, ctx.r3.u32 - kGemPlayer_Sink) && ctx.f1.f64 < g_song.grace_until) return;
    __imp__GemPlayer__SpuriousMiss(ctx, base);
}

// GemPlayer::Pass(float ms, int track, int note, bool): a note gone by. For one
// let go by it costs nothing, but still sends the message, which Rock Band 3
// Deluxe's streak counter and full combo take for a miss.
extern "C" REX_FUNC(GemPlayer__Pass)
{
    const uint32_t player = ctx.r3.u32 - kGemPlayer_Sink;
    bool ignored = false;
    if (IsBlitzer(base, player) && ctx.r6.s32 >= 0) {
        const uint32_t flags = REX_LOAD_U32(REX_LOAD_U32(player + kGemPlayer_GemStatus));
        ignored = REX_LOAD_U8(flags + ctx.r6.u32) & kGemStatus_Ignored;
    }
    const bool was = std::exchange(g_passing_ignored, ignored);
    __imp__GemPlayer__Pass(ctx, base);
    g_passing_ignored = was;
}

// MsgSource::Export(DataArray* message, bool)
extern "C" REX_FUNC(MsgSource__Export_827677D8)
{
    if (g_passing_ignored && ctx.r4.u32 == REX_LOAD_U32(kPassMessage + 4)) return;
    __imp__MsgSource__Export_827677D8(ctx, base);
}

// GemPlayer::ChangeDifficulty(Difficulty): the pause menu's, which starts the
// score over. The parts are dealt again at the new one, on the player's own.
extern "C" REX_FUNC(GemPlayer__ChangeDifficulty)
{
    if (IsBlitzer(base, ctx.r3.u32) && ctx.r4.u32 < kDifficulties) {
        TakeStem(ctx, base, g_song.own);
        TradeCharts(base, g_song);
        g_song.difficulty = ctx.r4.u32;
        DealCharts(base, g_song);
        REXLOG_INFO("Blitz: difficulty {}, from the first multiplier", g_song.difficulty);
    }
    __imp__GemPlayer__ChangeDifficulty(ctx, base);
}

// GemPlayer::CheckSolo(float ms) and HandleSoloGem(gem, hit, ms, solo button):
// solos starting, ending and counting. None in Blitz.
extern "C" REX_FUNC(GemPlayer__CheckSolo)
{
    if (IsBlitzer(base, ctx.r3.u32)) return;
    __imp__GemPlayer__CheckSolo(ctx, base);
}

extern "C" REX_FUNC(GemPlayer__HandleSoloGem)
{
    if (IsBlitzer(base, ctx.r3.u32)) return;
    __imp__GemPlayer__HandleSoloGem(ctx, base);
}

// int Player::GetIndividualMultiplier() const: the streak's multiplier, for the
// score and the streak meter
extern "C" REX_FUNC(Player__GetIndividualMultiplier)
{
    if (IsBlitzer(base, ctx.r3.u32)) {
        ctx.r3.s64 = g_song.run.Level(g_song.current);
        return;
    }
    __imp__Player__GetIndividualMultiplier(ctx, base);
}

// bool SongData::RollStartsAt(int track, int tick, int& end) const and
// GetNextRoll(int track, int tick, unsigned int& slots, int& end) const
extern "C" REX_FUNC(SongData__RollStartsAt)
{
    const band3::blitz::PartRolls rolls(ctx, base);
    __imp__SongData__RollStartsAt(ctx, base);
}

extern "C" REX_FUNC(SongData__GetNextRoll)
{
    const band3::blitz::PartRolls rolls(ctx, base);
    __imp__SongData__GetNextRoll(ctx, base);
}

// GemTrackDir::SetStreak(int streak, int multiplier, int notes, bool at once):
// the streak meter, told whenever the streak changes
extern "C" REX_FUNC(GemTrackDir__SetStreak)
{
    if (!On()) {
        __imp__GemTrackDir__SetStreak(ctx, base);
        return;
    }
    // from RefreshStreakMeter the streak is the part's already (below)
    if (!g_showing_streak) g_song.streak = ctx.r4.s32;
    g_song.streak_dir = ctx.r3.u32;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = g_song.streak_dir;
    call.r4.s64 = kMostMultiplier;
    BandTrack__SetMaxMultiplier(call, base);
    PartOnMeter(ctx.r4, ctx.r5, ctx.r6);
    const bool was = std::exchange(g_showing_streak, true);
    __imp__GemTrackDir__SetStreak(ctx, base);
    g_showing_streak = was;
}

// GemTrackDir::RefreshStreakMeter(int streak, int multiplier, int notes): the
// same at once, as the HUD is made again; it sets the wipe itself too
extern "C" REX_FUNC(GemTrackDir__RefreshStreakMeter)
{
    if (!On()) {
        __imp__GemTrackDir__RefreshStreakMeter(ctx, base);
        return;
    }
    g_song.streak = ctx.r4.s32;
    PartOnMeter(ctx.r4, ctx.r5, ctx.r6);
    const bool was = std::exchange(g_showing_streak, true);
    __imp__GemTrackDir__RefreshStreakMeter(ctx, base);
    g_showing_streak = was;
}

// bool StreakMeter::SetMultiplier(int): the number on the meter
extern "C" REX_FUNC(StreakMeter__SetMultiplier)
{
    if (On() && g_showing_streak) ctx.r4.s64 = g_song.run.Level(g_song.current);
    __imp__StreakMeter__SetMultiplier(ctx, base);
}
