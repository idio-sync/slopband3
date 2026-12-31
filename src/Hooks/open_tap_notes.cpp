#include "src/Hooks/open_tap_notes.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/memory.h>
#include <rex/types.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "generated/band3_init.h"
#include "src/Game/File.h"
#include "src/Game/Script.h"
#include "src/Game/Symbol.h"
#include "src/Hooks/blitz_road.h"
#include "src/Hooks/dynamic_tex.h"
#include "src/Hooks/open_flash_texture.h"
#include "src/Hooks/open_tap_model.h"
#include "src/settings.h"

// Open notes and tap notes (open_and_tap_notes), as Clone Hero, YARG and
// Guitar Hero play them, on PART GUITAR and PART BASS. Rock Band 3 has
// neither on five-lane guitar: SongParser::PitchToSlot finds no difficulty
// for an open note's pitch (one below green), and MidiReader skips sysex.
//
// Reading: as SongParser::ReadMidiFile starts on a song, its MIDI file is read
// again here and scanned (open_tap_model.h's Scan); a song with neither keeps
// every hook below out of its way. While the parser reads a marked track
// (SongParser::OnNewTrack's index), an open note's pitch reads as its
// difficulty's green (PitchToSlot), and each gem SongParser::OnGemEnd makes is
// marked in GameGemList::AddGameGem (model's Decide and EncodeMark). A tap is
// made a HOPO there; GameGemList::WillBeNoStrum counts an open note as a lane
// of its own.
//
// Playing, on GuitarTrackWatcherImpl (guitar, bass and five-lane keys; only
// marked gems are treated differently):
// - an open note matches no frets held (FretMatch, IsChordSubset, InGem,
//   HarmlessFretDown), and a strum with frets held misses it
//   (HandleHitsAndMisses, judged as a strum with none, slot -1 as the game
//   gives one);
// - letting go of the last fret tries the HOPO, as pressing a fret does
//   (FretButtonUp, which the game only does while a fret is still held);
// - a tap can be hit by fretting whatever happened to the note before
//   (CanHopo, as Pro Guitar's taps are).
// Pressing a fret during an open note's sustain ends it, as pressing a wrong
// fret does on any sustain.
//
// Drawing (Gem::AddRep and AddInstance, GemManager::GetWidgetName): an open
// note in the middle lane, its sustain the yellow lane's, with the widget
// gem_open.wid (gem_open_hopo.wid, gem_open_star.wid, gem_open_star_hopo.wid
// for its HOPO and Overdrive looks) when the track has one, else the drums'
// kick bar (gem_kick.wid, star_kick.wid), which joins the track's
// guitar_gems.grp to be drawn (DrawWithGuitarGems) and is made purple on that
// track (PurpleKick). A tap as its lane's HOPO, or gem_<colour>_tap.wid when the
// track has it. No theme has those widgets yet. Hitting an open note flashes
// the strikeline as a kick does, in purple, instead of green's smash
// (GemManager::Hit, KickFlash).
//
// Off while the band is online: other players would have other notes.
//
// rb3-xenon: src/system/beatmatch (SongParser, GameGem, GameGemList,
// BaseGuitarTrackWatcherImpl, GuitarTrackWatcherImpl, TrackWatcherImpl),
// src/band3/bandtrack (Gem, GemManager). Offsets are TU5's as rb3-xenon
// gives them; those casual_timing.cpp shares were checked in the recompiled
// code there.

extern "C" void __imp__SongParser__ReadMidiFile(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongParser__MergeMidiFile(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongParser__OnNewTrack(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongParser__OnGemEnd(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GuitarTrackWatcherImpl__FretMatch(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GuitarTrackWatcherImpl__IsChordSubset(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GuitarTrackWatcherImpl__InGem(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GuitarTrackWatcherImpl__HarmlessFretDown(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GuitarTrackWatcherImpl__HandleHitsAndMisses(PPCContext& ctx,
                                                                   uint8_t* base);
extern "C" void __imp__GuitarTrackWatcherImpl__FretButtonUp(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__BaseGuitarTrackWatcherImpl__CanHopo(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Gem__AddRep(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Gem__AddInstance(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemManager__GetWidgetName(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemManager__Hit(PPCContext& ctx, uint8_t* base);
REX_EXTERN(ObjectDir__FindObject);
REX_EXTERN(FilePath__ct);
REX_EXTERN(FilePath__sdtor);
REX_EXTERN(DirLoader__LoadObjects);
REX_EXTERN(RndGroup__AddObject);
REX_EXTERN(RTDynamicCast);

namespace {

namespace model = band3::open_tap;

// globals
constexpr uint32_t kTheNetSession = 0x82CBFAF8;  // NetSession*
// NetSession: mState +104 (3-6 joining or in an online game), mOnlineEnabled +108
constexpr uint32_t kNetSession_State = 104;
constexpr uint32_t kNetSession_OnlineEnabled = 108;

// GameGem, 0x44 bytes
constexpr uint32_t kGemSize = 0x44;
constexpr uint32_t kGem_Tick = 0x4;      // int
constexpr uint32_t kGem_Slots = 0xC;     // a bit per lane, green first
constexpr uint32_t kGem_Flags = 0x10;    // mPlayed 0x80, mForceStrum 0x40
constexpr uint32_t kGem_RgFlags = 0x12;  // mRealGuitar 0x80
constexpr uint32_t kGem_Mark = 0x38;     // mRGChordID, Pro Guitar's only
constexpr uint8_t kGemPlayed = 0x80;
constexpr uint8_t kGemForceStrum = 0x40;
constexpr uint8_t kGemRealGuitar = 0x80;

// GameGemList: mHopoThreshold +0, std::vector<GameGem> at +4
constexpr uint32_t kGemList_HopoThreshold = 0;
constexpr uint32_t kGemList_Begin = 4;
constexpr uint32_t kGemList_End = 8;

// NoStrumState
constexpr uint32_t kStrumForceOn = 0;
// SongParser::PitchToSlot leaves the difficulty at this when it finds none
constexpr uint32_t kNoDifficulty = 4;

// TrackWatcherImpl and its guitar subclasses
constexpr uint32_t kWatcher_GemList = 0x1C;   // GameGemList*
constexpr uint32_t kWatcher_Parent = 0x20;    // TrackWatcherParent*
constexpr uint32_t kWatcher_Enabled = 0x41;   // bool
constexpr uint32_t kWatcher_FretsDown = 0xF4; // GuitarTrackWatcherImpl::mFretButtonsDown
// virtual functions, by vtable offset
constexpr uint32_t kVt_NonStrumSwing = 36;       // void (int slot, bool down, bool solo)
constexpr uint32_t kVt_ClosestUnplayedGem = 160; // int (float ms, int slot)
// TrackWatcherParent's
constexpr uint32_t kVtParent_GetNow = 4;  // float () const

// Gem (bandtrack: a gem as the track draws it)
constexpr uint32_t kTrackGem_Manager = 0x0;  // GemManager*
constexpr uint32_t kTrackGem_GameGem = 0x4;  // const GameGem&
constexpr uint32_t kTrackGem_Hopo = 0x2F;    // bool
constexpr uint32_t kTrackGem_Slots = 0x34;   // unsigned int
// GemManager
constexpr uint32_t kGemManager_TrackDir = 0x0;  // TrackDir*
constexpr uint32_t kGemManager_Gems = 0x8;      // std::vector<Gem>, 140 bytes each
constexpr uint32_t kTrackGemSize = 140;
// TrackDir's virtual RndDir* SmasherPlate() (GemManager::UpdateLeftyFlip's call)
constexpr uint32_t kVtTrackDir_SmasherPlate = 72;
// DynamicTex (dynamic_tex.cpp's): its RndTex*
constexpr uint32_t kDynamicTex_Tex = 0x4;

// RTTI type descriptors (default.xex TU5), for __RTDynamicCast
constexpr uint32_t kType_Object = 0x82C649D4;    // Hmx::Object
constexpr uint32_t kType_RndGroup = 0x82C6B580;  // RndGroup

// how far above a hook's stack pointer its callers' temporaries can be
constexpr uint32_t kStackReach = 0x10000;

constexpr int kMiddleLane = 2;
constexpr size_t kMaxMidi = 16 * 1024 * 1024;
constexpr size_t kMaxPath = 255;

// The song being read: its chart, for the SongParser reading it. Only the
// parser's hooks use it, on the thread loading the song.
struct Parse {
    uint32_t parser = 0;
    model::Chart chart;
    int track = -1;  // the MTrk chunk being read
    bool merging = false;  // an extra MIDI file (a Pro upgrade): not read
};
Parse g_parse;

// The loaded song has open or tap notes, and its gems carry marks: the only
// time any hook here changes what the game does.
std::atomic<bool> g_song_marked{false};

// SongParser::OnGemEnd is making a gem of this track's, for this difficulty
struct GemEnd {
    const model::Track* track = nullptr;
    int difficulty = -1;
};
thread_local GemEnd g_gem_end;

// Gem::AddInstance is drawing a marked gem
struct Drawing {
    uint8_t marks = 0;
    uint32_t manager = 0;
};
thread_local Drawing g_drawing;

std::string GuestString(uint8_t* base, uint32_t addr) {
    std::string out;
    if (!addr) return out;
    for (size_t i = 0; i < kMaxPath; i++) {
        const char c = static_cast<char>(REX_LOAD_U8(addr + i));
        if (!c) break;
        out += c;
    }
    return out;
}

// the band is online, or can be joined online (casual_timing.cpp's test)
bool Online(uint8_t* base) {
    const uint32_t session = REX_LOAD_U32(kTheNetSession);
    if (!session) return false;
    const int32_t state = static_cast<int32_t>(REX_LOAD_U32(session + kNetSession_State));
    return (state >= 3 && state <= 6) || REX_LOAD_U8(session + kNetSession_OnlineEnabled) != 0;
}

// a context for calling the game from a hook: a stack below the hooked frame
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x400;
    call.r13 = ctx.r13;
    return call;
}

void CallVirtual(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t offset) {
    const uint32_t vtable = REX_LOAD_U32(object);
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(vtable + offset));
}

// a gem's marks; none unless the loaded song has them
uint8_t Marks(uint8_t* base, uint32_t gem) {
    if (!gem || !g_song_marked.load(std::memory_order_relaxed)) return 0;
    if (REX_LOAD_U8(gem + kGem_RgFlags) & kGemRealGuitar) return 0;
    return model::DecodeMark(REX_LOAD_U32(gem + kGem_Mark));
}

// a watcher's gem `i`, or 0
uint32_t WatcherGem(uint8_t* base, uint32_t watcher, int32_t i) {
    if (i < 0 || !watcher) return 0;
    const uint32_t list = REX_LOAD_U32(watcher + kWatcher_GemList);
    if (!list) return 0;
    const uint32_t begin = REX_LOAD_U32(list + kGemList_Begin);
    const uint32_t end = REX_LOAD_U32(list + kGemList_End);
    if (end < begin || static_cast<uint32_t>(i) >= (end - begin) / kGemSize) return 0;
    return begin + static_cast<uint32_t>(i) * kGemSize;
}

bool OpenGem(uint8_t* base, uint32_t watcher, int32_t i) {
    return Marks(base, WatcherGem(base, watcher, i)) & model::kOpen;
}

uint32_t FretsDown(uint8_t* base, uint32_t watcher) {
    return REX_LOAD_U32(watcher + kWatcher_FretsDown);
}

// the track being read, when it has marks
const model::Track* MarkedTrack(uint32_t parser) {
    if (!parser || parser != g_parse.parser || g_parse.merging) return nullptr;
    if (g_parse.track < 0 || static_cast<size_t>(g_parse.track) >= g_parse.chart.tracks.size())
        return nullptr;
    const model::Track& track = g_parse.chart.tracks[static_cast<size_t>(g_parse.track)];
    return track.HasMarks() ? &track : nullptr;
}

void ForgetSong() {
    g_parse = Parse{};
    g_song_marked.store(false, std::memory_order_relaxed);
}

void Describe(const std::string& path, const model::Chart& chart) {
    for (const model::Track& t : chart.tracks) {
        if (!t.HasMarks()) continue;
        size_t opens = 0, open_spans = 0, tap_spans = 0;
        for (int d = 0; d < model::kDifficulties; d++) {
            if (t.enhanced_opens) opens += t.open_notes[d].size();
            open_spans += t.open_ranges[d].size();
            tap_spans += t.tap_ranges[d].size();
        }
        REXLOG_INFO("Open and tap notes: {} {}: {} open notes, {} open and {} tap sysex or note "
                    "104 spans",
                    path, t.name, opens, open_spans, tap_spans);
    }
}

void ScanSong(PPCContext& ctx, uint8_t* base, uint32_t parser, const std::string& path) {
    const std::optional<std::string> bytes = band3::files::ReadAll(ctx, base, path, kMaxMidi);
    if (!bytes) {
        REXLOG_WARN("Open and tap notes: couldn't read {}, so its open and tap notes aren't read",
                    path);
        return;
    }
    std::optional<model::Chart> chart = model::Scan(*bytes);
    if (!chart) {
        REXLOG_WARN("Open and tap notes: {} isn't a MIDI file band3 can read", path);
        return;
    }
    if (!chart->HasMarks()) return;
    Describe(path, *chart);
    g_parse.parser = parser;
    g_parse.chart = std::move(*chart);
    g_song_marked.store(true, std::memory_order_relaxed);
}

// Drawing: widget names as interned Symbol strings, and whether a track has
// one (ObjectDir::FindObject, which gives 0 where GemManager::GetWidgetByName
// would fail)
uint32_t SymbolString(PPCContext& ctx, uint8_t* base, const char* name) {
    static std::unordered_map<std::string, uint32_t> interned;
    if (const auto it = interned.find(name); it != interned.end()) return it->second;
    const uint32_t str = band3::Symbol(ctx, base, name).value(base);
    if (str) interned.emplace(name, str);
    return str;
}

bool TrackHas(PPCContext& ctx, uint8_t* base, uint32_t manager, uint32_t name) {
    static std::unordered_map<uint64_t, bool> found;
    const uint32_t dir = manager ? REX_LOAD_U32(manager + kGemManager_TrackDir) : 0;
    if (!dir || !name) return false;
    const uint64_t key = (uint64_t(dir) << 32) | name;
    if (const auto it = found.find(key); it != found.end()) return it->second;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = dir;
    call.r4.u64 = name;
    call.r5.u64 = 0;
    ObjectDir__FindObject(call, base);
    const bool has = call.r3.u32 != 0;
    found.emplace(key, has);
    return has;
}

// A widget the track has (FindObject), or 0
uint32_t TrackObject(PPCContext& ctx, uint8_t* base, uint32_t manager, uint32_t name) {
    const uint32_t dir = manager ? REX_LOAD_U32(manager + kGemManager_TrackDir) : 0;
    if (!dir || !name) return 0;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = dir;
    call.r4.u64 = name;
    call.r5.u64 = 0;
    ObjectDir__FindObject(call, base);
    return call.r3.u32;
}

// A five-lane track draws its gem widgets through guitar_gems.grp
// (tracksystem.milo); the drums' kick bar (gem_kick.wid, star_kick.wid) is only
// in drum_gems.grp, which it never draws, so an open note's instances of it
// would never show. The widget joins the track's own group: RndGroup::AddObject
// appends it to the group's draws, and passes over one already there, so this
// is the same each time. Widgets with no instances draw nothing, so the rest of
// the track is as it was. A theme's own gem_open*.wid would be in the group
// already.
void DrawWithGuitarGems(PPCContext& ctx, uint8_t* base, uint32_t manager, uint32_t widget_name) {
    // FindObject gives the Hmx::Object, a virtual base not at the RndGroup's
    // start: the game's dynamic_cast finds the RndGroup AddObject wants
    const uint32_t object =
        TrackObject(ctx, base, manager, SymbolString(ctx, base, "guitar_gems.grp"));
    uint32_t group = 0;
    if (object) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = object;
        call.r4.u64 = 0;
        call.r5.u64 = kType_Object;
        call.r6.u64 = kType_RndGroup;
        call.r7.u64 = 0;
        RTDynamicCast(call, base);
        group = call.r3.u32;
    }
    const uint32_t widget = TrackObject(ctx, base, manager, widget_name);
    if (!group || !widget) {
        static std::atomic<bool> warned{false};
        if (!warned.exchange(true))
            REXLOG_WARN("Open and tap notes: couldn't find guitar_gems.grp or {} in the track, "
                        "so open notes may not show",
                        GuestString(base, widget_name));
        return;
    }
    PPCContext call = CallContext(ctx);
    call.r3.u64 = group;
    call.r4.u64 = widget;
    call.r5.u64 = 0;  // appended
    RndGroup__AddObject(call, base);
}

// The kick bar is orange from its part of the gems' texture (prism_gems.tex),
// with a white material colour, so no colour multiplied over it makes it
// purple: an open note's track draws it with the plain white texture and a
// purple colour instead. Each player's track has its own prism_mat_kick.mat,
// so the drums' kick bar keeps its look. The Overdrive kick bar (star_kick.wid)
// shares the material, so it's purple too. Once per track and song.
constexpr const char* kKickMat = "prism_mat_kick.mat";
constexpr const char* kPurpleKick =
    "{do {$this set diffuse_tex $band3_open_plain} {$this set color {pack_color 0.62 0.25 0.95}}}";
// The track panel stays loaded from song to song, and a track that drew open
// notes may be a drummer's next: every track's kick bar back to its own look
// (the gems' texture, white) as the next song is read, by name, as no track or
// material from the last song can be trusted to still be there.
constexpr const char* kRestoreKicks =
    "{do {set $band3_open_tp {get_track_panel}}"
    " {if $band3_open_tp {do {set $band3_open_tpd {$band3_open_tp loaded_dir}}"
    " {if $band3_open_tpd {$band3_open_tpd iterate GemTrackDir $band3_open_d"
    " {do {set $band3_open_m {$band3_open_d find prism_mat_kick.mat}}"
    " {if {&& $band3_open_m {== {$band3_open_m get diffuse_tex} {$band3_open_d find plain.tex}}}"
    " {do {$band3_open_m set diffuse_tex {$band3_open_d find prism_gems.tex}}"
    " {$band3_open_m set color {pack_color 1 1 1}}}}}}}}}}";

// tracks (TrackDir*) whose kick bar is purple this song, on the game thread
std::unordered_set<uint32_t> g_purple_tracks;

void PurpleKick(PPCContext& ctx, uint8_t* base, uint32_t manager) {
    const uint32_t dir = manager ? REX_LOAD_U32(manager + kGemManager_TrackDir) : 0;
    if (!dir || g_purple_tracks.contains(dir)) return;
    g_purple_tracks.insert(dir);
    const uint32_t mat = TrackObject(ctx, base, manager, SymbolString(ctx, base, kKickMat));
    const uint32_t plain = TrackObject(ctx, base, manager, SymbolString(ctx, base, "plain.tex"));
    if (!mat || !plain) {
        REXLOG_WARN("Open and tap notes: couldn't find {} or plain.tex in the track, so open "
                    "notes keep the kick bar's colour",
                    kKickMat);
        return;
    }
    band3::RunScriptWithThis(ctx, base, plain, "{set $band3_open_plain $this}");
    band3::RunScriptWithThis(ctx, base, mat, kPurpleKick);
}

void RestoreKicks(PPCContext& ctx, uint8_t* base) {
    if (g_purple_tracks.empty()) return;
    g_purple_tracks.clear();
    band3::RunScript(ctx, base, kRestoreKicks);
}

// The kick hit's flash for open notes. Hitting an open note would play green's
// smash (the game's lane for it); the drums' kick smasher (kick_smasher.milo,
// the drum strikeline's gem_smasher0) flashes across the whole strikeline
// instead, purple. A track's strikeline (its smasher plate, from
// GemTrackResourceManager's pool, kept from song to song) gets its own copy
// of the kick smasher, loaded the first time the plate shows an open note, at
// the plate's middle as on the drum plate, where it has no transform anim. Only
// the copy's flash mesh joins the plate's after_gems.grp, where the plate's
// setup_draworder gathers its own smashers' effects; the kick bar, its pedals
// and its smoke aren't drawn (the smoke, a particle system nothing here polls,
// would never clear). kick_flash.anim keys
// kick_flash.mat's colour white, and its texture (kick_flash.tex, shared with
// the drums' kick) is orange, which no colour over it makes purple: the copy's
// material draws open_flash_texture.h's white one, its brightness in its alpha
// (so blending by it, added), and its colour keys turn purple, keeping their
// alpha.
constexpr const char* kKickSmasherMilo = "ui/track/kick_smasher.milo";
constexpr const char* kSetupKickFlash =
    "{do {$this set trans_parent $band3_open_plate}"
    " {{$band3_open_plate find after_gems.grp} add_object {$this find kick_flash_front.mesh}}"
    " {if $band3_open_flash_tex {do"
    " {{$this find kick_flash.mat} set diffuse_tex $band3_open_flash_tex}"
    " {{$this find kick_flash.mat} set blend 4}}}"  // kBlendSrcAlphaAdd
    " {{$this find kick_flash.anim} foreach_keyframe {$this find kick_flash.mat} (color)"
    " $band3_open_f $band3_open_v"
    " {{$this find kick_flash.anim} replace_keyframe {pack_color 0.62 0.25 0.95}}}"
    " {{$this find reset.trig} trigger}}";

// open_flash_texture.h's texture (a DynamicTex, kept), loaded once; its RndTex
// is an Hmx::Object at its start
uint32_t g_open_flash = 0;
bool g_open_flash_failed = false;

uint32_t OpenFlashTex(PPCContext& ctx, uint8_t* base) {
    if (!g_open_flash && !g_open_flash_failed) {
        g_open_flash = band3::LoadDynamicTex(ctx, base, std::string(band3::open_tap::kOpenFlashPath),
                                             "band3_open_flash");
        g_open_flash_failed = !g_open_flash;
        if (g_open_flash_failed)
            REXLOG_WARN("Open and tap notes: the open notes' flash texture didn't load, so "
                        "their flash is the kick's orange");
    }
    return g_open_flash ? REX_LOAD_U32(g_open_flash + kDynamicTex_Tex) : 0;
}
constexpr const char* kKickFlashHit = "{{$this find hit_drums.trig} trigger}";

// strikeline (RndDir*) -> its kick smasher's Hmx::Object, 0 if it didn't load;
// on the game thread
std::unordered_map<uint32_t, uint32_t> g_kick_flash;

// An ObjectDir-derived object's Hmx::Object, its virtual base (through its
// vbtable at +4), as duplicate_parts.cpp sends setup_draworder to a plate
uint32_t ObjectOf(uint8_t* base, uint32_t dir) {
    return dir + REX_LOAD_U32(REX_LOAD_U32(dir + 4) + 4) + 4;
}

uint32_t SmasherPlate(PPCContext& ctx, uint8_t* base, uint32_t manager) {
    const uint32_t dir = manager ? REX_LOAD_U32(manager + kGemManager_TrackDir) : 0;
    if (!dir) return 0;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = dir;
    CallVirtual(call, base, dir, kVtTrackDir_SmasherPlate);
    return call.r3.u32;
}

// the kick smasher on the manager's strikeline, loaded the first time; 0 when
// there's none
uint32_t KickFlash(PPCContext& ctx, uint8_t* base, uint32_t manager) {
    const uint32_t plate = SmasherPlate(ctx, base, manager);
    if (!plate) return 0;
    if (const auto it = g_kick_flash.find(plate); it != g_kick_flash.end()) return it->second;

    // the stack below the hooked frame: the path's text, its FilePath, and the
    // calls' frames below them
    const uint32_t top = ctx.r1.u32;
    const uint32_t text_at = top - 0x200;
    const uint32_t file_path = top - 0x220;
    std::memcpy(base + text_at, kKickSmasherMilo, std::strlen(kKickSmasherMilo) + 1);
    PPCContext call = CallContext(ctx);
    call.r3.u64 = file_path;
    call.r4.u64 = text_at;
    FilePath__ct(call, base);
    call = CallContext(ctx);
    call.r3.u64 = file_path;
    call.r4.u64 = 0;  // no callback: loaded now
    call.r5.u64 = 0;
    DirLoader__LoadObjects(call, base);
    const uint32_t kick = call.r3.u32;
    call = CallContext(ctx);
    call.r3.u64 = file_path;
    call.r4.u64 = 0;  // destroy, don't free
    FilePath__sdtor(call, base);

    uint32_t object = 0;
    if (kick) {
        object = ObjectOf(base, kick);
        band3::RunScriptWithThis(ctx, base, ObjectOf(base, plate), "{set $band3_open_plate $this}");
        if (const uint32_t tex = OpenFlashTex(ctx, base))
            band3::RunScriptWithThis(ctx, base, tex, "{set $band3_open_flash_tex $this}");
        else
            band3::RunScript(ctx, base, "{set $band3_open_flash_tex 0}");
        band3::RunScriptWithThis(ctx, base, object, kSetupKickFlash);
        REXLOG_INFO("Open and tap notes: the kick flash for open notes is on a strikeline");
    } else {
        REXLOG_WARN("Open and tap notes: {} didn't load, so open notes flash green's smasher",
                    kKickSmasherMilo);
    }
    g_kick_flash.emplace(plate, object);
    return object;
}

// the first of `names` the track has, as a Symbol string, or 0
uint32_t FirstWidget(PPCContext& ctx, uint8_t* base, uint32_t manager,
                     std::initializer_list<const char*> names) {
    for (const char* name : names) {
        const uint32_t str = SymbolString(ctx, base, name);
        if (TrackHas(ctx, base, manager, str)) return str;
    }
    return 0;
}

// a widget kind with its _hopo, _cymbal and _arrhythmic endings taken off
std::string_view Kind(std::string_view type, bool& hopo) {
    hopo = false;
    for (bool again = true; again;) {
        again = false;
        for (std::string_view ending : {"_arrhythmic", "_cymbal", "_hopo"}) {
            if (type.size() > ending.size() && type.ends_with(ending)) {
                if (ending == "_hopo") hopo = true;
                type.remove_suffix(ending.size());
                again = true;
            }
        }
    }
    return type;
}

uint32_t OpenWidget(PPCContext& ctx, uint8_t* base, uint32_t manager, std::string_view type) {
    bool hopo = false;
    const std::string_view kind = Kind(type, hopo);
    if (kind == "normal") {
        return hopo ? FirstWidget(ctx, base, manager,
                                  {"gem_open_hopo.wid", "gem_open.wid", "gem_kick.wid"})
                    : FirstWidget(ctx, base, manager, {"gem_open.wid", "gem_kick.wid"});
    }
    if (kind == "star" || kind == "unison") {
        return hopo ? FirstWidget(ctx, base, manager,
                                  {"gem_open_star_hopo.wid", "gem_open_star.wid", "star_kick.wid"})
                    : FirstWidget(ctx, base, manager, {"gem_open_star.wid", "star_kick.wid"});
    }
    return 0;  // a miss, a dim gem and the rest: the middle lane's own
}

uint32_t TapWidget(PPCContext& ctx, uint8_t* base, uint32_t manager, std::string_view type,
                   int32_t slot) {
    static constexpr const char* kTaps[] = {"gem_green_tap.wid", "gem_red_tap.wid",
                                            "gem_yellow_tap.wid", "gem_blue_tap.wid",
                                            "gem_orange_tap.wid"};
    bool hopo = false;
    if (Kind(type, hopo) != "normal" || slot < 0 || slot >= 5) return 0;
    return FirstWidget(ctx, base, manager, {kTaps[slot]});
}

}  // namespace

namespace band3::open_tap_notes {

void AfterPitchToSlot(PPCContext& ctx, uint8_t* base, uint32_t parser, int32_t pitch,
                      uint32_t difficulty) {
    if (ctx.r3.s32 != -1 || !difficulty) return;
    const model::Track* track = MarkedTrack(parser);
    if (!track || !track->enhanced_opens) return;
    const int d = model::OpenPitchDifficulty(pitch);
    if (d < 0 || REX_LOAD_U32(difficulty) != kNoDifficulty) return;
    REX_STORE_U32(difficulty, static_cast<uint32_t>(d));
    ctx.r3.u64 = 0;  // green's lane
}

void BeforeAddGameGem(PPCContext& ctx, uint8_t* base) {
    if (!g_song_marked.load(std::memory_order_relaxed)) return;
    const uint32_t gem = ctx.r4.u32;
    if (!gem || (REX_LOAD_U8(gem + kGem_RgFlags) & kGemRealGuitar)) return;
    const GemEnd scope = g_gem_end;
    if (!scope.track) {
        // A gem of another track's, made on the stack (GameGemList::AddMultiGem's
        // GameGem(info)): the word the marks go in is as the stack left it,
        // perhaps the last marked gem's, so clear it. One from elsewhere, a
        // copy of a gem already in a list, keeps its mark.
        const uint32_t sp = ctx.r1.u32;
        if (gem >= sp && gem - sp < kStackReach) REX_STORE_U32(gem + kGem_Mark, 0);
        return;
    }
    const uint32_t slots = REX_LOAD_U32(gem + kGem_Slots);
    const model::Gem decided = model::Decide(*scope.track, scope.difficulty,
                                             REX_LOAD_U32(gem + kGem_Tick), slots);
    REX_STORE_U32(gem + kGem_Mark, model::EncodeMark(decided.marks));
    if (decided.slots != slots && decided.slots) {
        REX_STORE_U32(gem + kGem_Slots, decided.slots);
        REXLOG_DEBUG("Open and tap notes: an open note in a chord at tick {} is left out of it",
                     REX_LOAD_U32(gem + kGem_Tick));
    }
    if (decided.marks & model::kTap) {
        REX_STORE_U8(gem + kGem_Flags, REX_LOAD_U8(gem + kGem_Flags) | kGemForceStrum);
        ctx.r5.u64 = kStrumForceOn;
    }
}

bool WillBeNoStrum(uint8_t* base, uint32_t list, uint32_t gem, bool& no_strum) {
    if (!g_song_marked.load(std::memory_order_relaxed) || !list || !gem) return false;
    const uint32_t begin = REX_LOAD_U32(list + kGemList_Begin);
    const uint32_t end = REX_LOAD_U32(list + kGemList_End);
    if (end <= begin) return false;
    const uint32_t prev = end - kGemSize;
    if ((REX_LOAD_U8(gem + kGem_RgFlags) | REX_LOAD_U8(prev + kGem_RgFlags)) & kGemRealGuitar)
        return false;
    const uint8_t marks = Marks(base, gem);
    const uint8_t prev_marks = Marks(base, prev);
    if (!((marks | prev_marks) & model::kOpen)) return false;
    no_strum = model::WillBeNoStrum(REX_LOAD_U32(prev + kGem_Slots), prev_marks,
                                    REX_LOAD_U32(prev + kGem_Tick), REX_LOAD_U32(gem + kGem_Slots),
                                    marks, REX_LOAD_U32(gem + kGem_Tick),
                                    static_cast<int32_t>(REX_LOAD_U32(list + kGemList_HopoThreshold)));
    return true;
}

}  // namespace band3::open_tap_notes

// Reading

// void SongParser::ReadMidiFile(BinStream&, const char* path, SongInfo*): a
// song's main MIDI file, read again and scanned before the parser starts on it
extern "C" REX_FUNC(SongParser__ReadMidiFile)
{
    const uint32_t parser = ctx.r3.u32;
    const std::string path = GuestString(base, ctx.r5.u32);
    ForgetSong();
    RestoreKicks(ctx, base);
    if (REXCVAR_GET(open_and_tap_notes) && !path.empty()) {
        if (Online(base))
            REXLOG_INFO("Open and tap notes: off for {} while the band is online", path);
        else
            ScanSong(ctx, base, parser, path);
    }
    __imp__SongParser__ReadMidiFile(ctx, base);
}

// void SongParser::MergeMidiFile(BinStream&, const char*): a song's extra MIDI
// file (a Pro upgrade's), whose tracks aren't scanned
extern "C" REX_FUNC(SongParser__MergeMidiFile)
{
    if (ctx.r3.u32 == g_parse.parser) {
        g_parse.merging = true;
        g_parse.track = -1;
    }
    __imp__SongParser__MergeMidiFile(ctx, base);
}

// void SongParser::OnNewTrack(int): MidiReader starts its next MTrk chunk
extern "C" REX_FUNC(SongParser__OnNewTrack)
{
    if (ctx.r3.u32 == g_parse.parser && !g_parse.merging) g_parse.track = ctx.r4.s32;
    __imp__SongParser__OnNewTrack(ctx, base);
}

// void SongParser::OnGemEnd(int tick, unsigned char pitch): where a five-lane
// gem is made (through SongData::AddMultiGem to GameGemList::AddGameGem)
extern "C" REX_FUNC(SongParser__OnGemEnd)
{
    const model::Track* track = MarkedTrack(ctx.r3.u32);
    if (!track) return __imp__SongParser__OnGemEnd(ctx, base);
    const GemEnd saved = g_gem_end;
    g_gem_end = {track, model::GemPitchDifficulty(static_cast<int>(ctx.r5.u32 & 0xFF))};
    if (g_gem_end.difficulty < 0) g_gem_end = {};
    __imp__SongParser__OnGemEnd(ctx, base);
    g_gem_end = saved;
}

// Playing

// bool GuitarTrackWatcherImpl::FretMatch(int gem, bool, bool) const
extern "C" REX_FUNC(GuitarTrackWatcherImpl__FretMatch)
{
    const uint32_t watcher = ctx.r3.u32;
    if (OpenGem(base, watcher, ctx.r4.s32)) {
        ctx.r3.u64 = model::OpenFretMatch(FretsDown(base, watcher)) ? 1 : 0;
        return;
    }
    __imp__GuitarTrackWatcherImpl__FretMatch(ctx, base);
}

// bool GuitarTrackWatcherImpl::IsChordSubset(int gem) const: the frets held
// are part of the gem's (a chord being fretted)
extern "C" REX_FUNC(GuitarTrackWatcherImpl__IsChordSubset)
{
    const uint32_t watcher = ctx.r3.u32;
    if (OpenGem(base, watcher, ctx.r4.s32)) {
        ctx.r3.u64 = model::OpenFretMatch(FretsDown(base, watcher)) ? 1 : 0;
        return;
    }
    __imp__GuitarTrackWatcherImpl__IsChordSubset(ctx, base);
}

// bool GuitarTrackWatcherImpl::InGem(int slot, const GameGem&) const: no
// fret is part of an open note
extern "C" REX_FUNC(GuitarTrackWatcherImpl__InGem)
{
    if (Marks(base, ctx.r5.u32) & model::kOpen) {
        ctx.r3.u64 = 0;
        return;
    }
    __imp__GuitarTrackWatcherImpl__InGem(ctx, base);
}

// bool GuitarTrackWatcherImpl::HarmlessFretDown(int slot, int gem) const: a
// fret pressed below one held is harmless; on an open note no other is
extern "C" REX_FUNC(GuitarTrackWatcherImpl__HarmlessFretDown)
{
    const uint32_t watcher = ctx.r3.u32;
    const int32_t slot = ctx.r4.s32;
    if (OpenGem(base, watcher, ctx.r5.s32)) {
        bool harmless = false;
        if (slot >= 0 && slot < 32) {
            const int32_t bit = int32_t(1) << slot;
            harmless = bit < static_cast<int32_t>(FretsDown(base, watcher) - uint32_t(bit));
        }
        ctx.r3.u64 = harmless ? 1 : 0;
        return;
    }
    __imp__GuitarTrackWatcherImpl__HarmlessFretDown(ctx, base);
}

// bool GuitarTrackWatcherImpl::HandleHitsAndMisses(int gem, int slot, float
// ms, bool strum, bool, bool, GemHitFlags): a single note is hit when slot,
// the highest fret held, is its lane. An open note's lane is green's to the
// game, so it's judged with slot 0 when no fret is held and -1 (a strum with
// none, which never matches a lane) when one is.
extern "C" REX_FUNC(GuitarTrackWatcherImpl__HandleHitsAndMisses)
{
    const uint32_t watcher = ctx.r3.u32;
    if (OpenGem(base, watcher, ctx.r4.s32)) {
        ctx.r5.s64 = model::OpenFretMatch(FretsDown(base, watcher)) ? 0 : -1;
    }
    __imp__GuitarTrackWatcherImpl__HandleHitsAndMisses(ctx, base);
}

// void BaseGuitarTrackWatcherImpl::FretButtonUp(int slot): the game tries a
// pull-off only while another fret is held (the controllers'
// NonStrumSwing). Letting go of the last one tries the HOPO onto an open note.
extern "C" REX_FUNC(GuitarTrackWatcherImpl__FretButtonUp)
{
    const uint32_t watcher = ctx.r3.u32;
    __imp__GuitarTrackWatcherImpl__FretButtonUp(ctx, base);
    if (!g_song_marked.load(std::memory_order_relaxed) || !watcher) return;
    if (FretsDown(base, watcher) != 0 || !REX_LOAD_U8(watcher + kWatcher_Enabled)) return;
    const uint32_t parent = REX_LOAD_U32(watcher + kWatcher_Parent);
    if (!parent) return;

    PPCContext call = CallContext(ctx);
    call.r3.u64 = parent;
    CallVirtual(call, base, parent, kVtParent_GetNow);
    const double now = call.f1.f64;

    call = CallContext(ctx);
    call.r3.u64 = watcher;
    call.f1.f64 = now;
    call.r5.u64 = 0;
    CallVirtual(call, base, watcher, kVt_ClosestUnplayedGem);
    const uint32_t gem = WatcherGem(base, watcher, call.r3.s32);
    if (!(Marks(base, gem) & model::kOpen) || (REX_LOAD_U8(gem + kGem_Flags) & kGemPlayed))
        return;

    // NonStrumSwing(slot 0, let go, not a solo's): TryToHopo, which hits it
    // if it's a HOPO in its window (FretMatch: no frets)
    call = CallContext(ctx);
    call.r3.u64 = watcher;
    call.r4.u64 = 0;
    call.r5.u64 = 0;
    call.r6.u64 = 0;
    CallVirtual(call, base, watcher, kVt_NonStrumSwing);
}

// bool BaseGuitarTrackWatcherImpl::CanHopo(int gem) const: a tap can be hit
// without strumming whatever the note before was
extern "C" REX_FUNC(BaseGuitarTrackWatcherImpl__CanHopo)
{
    if (Marks(base, WatcherGem(base, ctx.r3.u32, ctx.r4.s32)) & model::kTap) {
        ctx.r3.u64 = 1;
        return;
    }
    __imp__BaseGuitarTrackWatcherImpl__CanHopo(ctx, base);
}

// Drawing

// void GemManager::Hit(float ms, int gem, int flags): the track's look of a
// hit, its strikeline's smash (NowBar::Hit, a smasher for each lane in the
// song's GameGem). An open note's lanes are green's: they read as none while
// it's drawn as hit, so no smasher fires and its sustain burns none, and the
// kick flash plays. Without a kick flash it's green's smash, as before.
extern "C" REX_FUNC(GemManager__Hit)
{
    const uint32_t manager = ctx.r3.u32;
    const int32_t index = ctx.r5.s32;  // f1 holds ms, which takes r4's place
    uint32_t game_gem = 0;
    if (g_song_marked.load(std::memory_order_relaxed) && manager && index >= 0) {
        const uint32_t begin = REX_LOAD_U32(manager + kGemManager_Gems);
        const uint32_t end = REX_LOAD_U32(manager + kGemManager_Gems + 4);
        if (end > begin && static_cast<uint32_t>(index) < (end - begin) / kTrackGemSize)
            game_gem = REX_LOAD_U32(begin + static_cast<uint32_t>(index) * kTrackGemSize +
                                    kTrackGem_GameGem);
    }
    const uint32_t flash =
        (Marks(base, game_gem) & model::kOpen) ? KickFlash(ctx, base, manager) : 0;
    if (!flash) return __imp__GemManager__Hit(ctx, base);
    PPCContext saved = ctx;
    const uint32_t slots = REX_LOAD_U32(game_gem + kGem_Slots);
    REX_STORE_U32(game_gem + kGem_Slots, 0);
    __imp__GemManager__Hit(ctx, base);
    REX_STORE_U32(game_gem + kGem_Slots, slots);
    band3::RunScriptWithThis(saved, base, flash, kKickFlashHit);
}

// void Gem::AddRep(GemRepTemplate&, RndGroup*, Symbol, const TrackConfig&,
// bool): the gem's widgets and its sustains, one for each of its lanes. An
// open note's go in the middle lane: its lanes are the yellow one's while it's
// made (the sustain's place and colour), then green's again, as the hits and
// releases that come to it name them.
extern "C" REX_FUNC(Gem__AddRep)
{
    const uint32_t gem = ctx.r3.u32;
    const uint32_t game_gem = gem ? REX_LOAD_U32(gem + kTrackGem_GameGem) : 0;
    const uint32_t slots = gem ? REX_LOAD_U32(gem + kTrackGem_Slots) : 0;
    if (!slots || !(Marks(base, game_gem) & model::kOpen))
        return __imp__Gem__AddRep(ctx, base);
    REX_STORE_U32(gem + kTrackGem_Slots, 1u << kMiddleLane);
    __imp__Gem__AddRep(ctx, base);
    REX_STORE_U32(gem + kTrackGem_Slots, slots);
}

// void Gem::AddInstance(Symbol kind, int slot): one widget of the gem's. An
// open note's in the middle lane; a tap as a HOPO. GetWidgetName below picks
// their widgets.
extern "C" REX_FUNC(Gem__AddInstance)
{
    const uint32_t gem = ctx.r3.u32;
    const uint32_t game_gem = gem ? REX_LOAD_U32(gem + kTrackGem_GameGem) : 0;
    const uint8_t marks = Marks(base, game_gem);
    if (!marks) return __imp__Gem__AddInstance(ctx, base);
    const uint8_t hopo = REX_LOAD_U8(gem + kTrackGem_Hopo);
    if (marks & model::kOpen) ctx.r5.u64 = kMiddleLane;
    if (marks & model::kTap) REX_STORE_U8(gem + kTrackGem_Hopo, 1);
    const Drawing saved = g_drawing;
    g_drawing = {marks, REX_LOAD_U32(gem + kTrackGem_Manager)};
    __imp__Gem__AddInstance(ctx, base);
    g_drawing = saved;
    REX_STORE_U8(gem + kTrackGem_Hopo, hopo);
}

// bool GemManager::GetWidgetName(Symbol& name, int slot, Symbol kind): the
// widget for a slot's gems of a kind (normal, star, miss... with _hopo), from
// the track's gem config
extern "C" REX_FUNC(GemManager__GetWidgetName)
{
    ctx.r5.s64 = band3::blitz::RoadSlot(ctx.r5.s32);  // Blitz's, a color a part
    const Drawing drawing = g_drawing;
    if (!drawing.marks) return __imp__GemManager__GetWidgetName(ctx, base);
    const uint32_t name = ctx.r4.u32;
    const int32_t slot = ctx.r5.s32;
    const std::string type = GuestString(base, ctx.r6.u32);
    uint32_t widget = 0;
    if (drawing.marks & model::kOpen)
        widget = OpenWidget(ctx, base, drawing.manager, type);
    else if (drawing.marks & model::kTap)
        widget = TapWidget(ctx, base, drawing.manager, type, slot);
    if (widget && name) {
        // the drums' kick bar is only in their own gems group: drawn here too
        if (drawing.marks & model::kOpen) {
            KickFlash(ctx, base, drawing.manager);  // loaded before the note's hit
            DrawWithGuitarGems(ctx, base, drawing.manager, widget);
            if (widget == SymbolString(ctx, base, "gem_kick.wid") ||
                widget == SymbolString(ctx, base, "star_kick.wid"))
                PurpleKick(ctx, base, drawing.manager);
        }
        REX_STORE_U32(name, widget);
        ctx.r3.u64 = 1;
        return;
    }
    __imp__GemManager__GetWidgetName(ctx, base);
}
