#include "src/Hooks/blitz_road.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/Script.h"
#include "src/Game/Symbol.h"
#include "src/Hooks/blitz.h"
#include "src/Hooks/song_gems.h"

// Blitz's look (blitz_road). The game has one highway, the player's, showing the
// part being played. This draws that highway once more for each other part, to
// its sides, with the part's own notes on it, and moves the camera some of the
// way over when the player changes parts.
//
// - Drawing (TrackDir::DrawShowing): the highway is a few layers drawn one after
//   another. Each is drawn for each part, with the camera moved sideways and the
//   highway's materials in the part's color. A part's road stays dark until its
//   multiplier can go no higher.
// - The roads are narrower than a highway, by the camera too: its sideways axis
//   is divided by kSqueeze. What the player reads (the streak meter) isn't.
// - The other parts' notes (GemManager::Poll) are widgets on the player's highway,
//   far enough to the side to be on theirs. The game scrolls and drops them.
// - They're longer than a highway too, only while they're drawn: its meshes are
//   stretched, and its fade and the camera's far plane are farther off. Notes and
//   beat lines come up as much earlier (TrackDir::TopSeconds), as fast as ever.
// - Only the played part's road has pads. The others have their part's icon, which
//   the overlay draws where RoadPlane says the road is.
// - The crowd meter isn't drawn (RndDir::DrawShowing): the ladder goes there.
// - Two lanes: two of the five pads on the strikeline are moved apart and
//   widened, and the notes follow them; the other three are put away. The pads
//   are kept from song to song, so they're put back for one that isn't Blitz.
//
// rb3-xenon: src/system/track (TrackDir.cpp, TrackWidget.cpp), src/band3/bandtrack
// (GemManager.cpp, NowBar.cpp, GemSmasher.h, GemRepTemplate.h, Tail.cpp),
// src/system/rndobj (Trans.h, Dir.h, Mesh.h, Mat.h).

extern "C" void __imp__BandCrowdMeter__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__RndDir__DrawShowing(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__TrackDir__DrawShowing(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__TrackDir__TopSeconds(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemManager__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemManager__GetWidgetName(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GemRepTemplate__GetSlotMat(PPCContext& ctx, uint8_t* base);
REX_EXTERN(GemManager__GetWidgetByName);
REX_EXTERN(GemManager__UpdateSlotPositions);
REX_EXTERN(ObjectDir__FindObject);
REX_EXTERN(RndCam__SetFrustum);
REX_EXTERN(RndEnvironTracker__ct);
REX_EXTERN(RndEnvironTracker__dt);
REX_EXTERN(RndTransformable__SetDirty_Force);
REX_EXTERN(RndTransformable__SetWorldXfm);
REX_EXTERN(RndTransformable__WorldXfm_Force);
REX_EXTERN(TaskMgr__Seconds);
REX_EXTERN(TrackDir__IsEnabled);
REX_EXTERN(TrackWidget__AddInstance);

namespace {

namespace blitz = band3::blitz;
using namespace band3::song_gems;
using blitz::kParts;

// The game's --------------------------------------------------------------------

constexpr uint32_t kCurrentCam = 0x82CC2928;  // RndCam::sCurrent
constexpr uint32_t kTheTaskMgr = 0x82E051A0;
constexpr uint32_t kRealTime = 1;  // TaskMgr::kRealTime
constexpr uint32_t kDrawable_Showing = 8;
constexpr uint32_t kDrawable_DrawShowing = 20;  // in RndDrawable's vtable
constexpr uint32_t kCam_Select = 4;             // in RndCam's
constexpr uint32_t kGroup_Drawable = 16;
// RndCam: its near and far planes, its field of view (up and down) and z range
constexpr uint32_t kCam_Near = 692;
constexpr uint32_t kCam_Far = 696;
constexpr uint32_t kCam_Fov = 700;
// RndEnviron: how far from the camera things start to fade out, and are gone
constexpr uint32_t kEnviron_FadeStart = 160;
constexpr uint32_t kEnviron_FadeEnd = 164;
// a Transform: three axes and a position, a float each and one spare
constexpr int kXfmWords = 16;
constexpr uint32_t kXfm_Pos = 48;
// RndTransformable: its Transforms, and whether the world one is out of date
constexpr uint32_t kTrans_Local = 0x1c;
constexpr uint32_t kTrans_World = 0x5c;
constexpr uint32_t kTrans_Dirty = 0x9c;
// RndDir (TrackDir is one): its RndDrawable and its RndTransformable
constexpr uint32_t kDir_Drawable = 160;
constexpr uint32_t kDir_Trans = 212;
constexpr uint32_t kDir_Pollable = 392;  // its RndPollable
// TrackDir
constexpr uint32_t kTrack_Cam = kDir_Drawable + 332;
constexpr uint32_t kTrack_YPerSecond = 0x254;
constexpr uint32_t kTrack_TopY = 0x258;
constexpr uint32_t kTrack_BottomY = 0x25c;
constexpr uint32_t kTrack_Slots = 0x260;  // vector<Transform>, a lane each
constexpr uint32_t kTrack_ShowingWhenEnabled = 0x290;
constexpr uint32_t kGroup_Showing = 24;
constexpr uint32_t kTrack_Environ = 0x338;
constexpr uint32_t kTrack_GemEnviron = 0x344;
constexpr uint32_t kTrack_SurfaceMat = 0x578;
constexpr uint32_t kTrack_SmasherPlate = 0x6a4;  // the RndDir the pads are in
// GemManager: its TrackDir* is first; GemRepTemplate +0x38, whose tail materials
// (RndMat*[], a lane each) are +0x38 and the directory with its meshes +0x44; NowBar*
constexpr uint32_t kManager_TailMats = 0x38 + 0x38;
constexpr uint32_t kManager_TailDir = 0x38 + 0x44;
constexpr uint32_t kManager_NowBar = 0xc8;
constexpr uint32_t kSmasher_Dir = 4;
// RndMesh: its RndTransformable, its material, and the mesh whose shape it draws
constexpr uint32_t kMesh_Trans = 0x24;
constexpr uint32_t kMesh_Mat = 0xf8;
constexpr uint32_t kMesh_Shape = 0x110;
constexpr uint32_t kMesh_Bones = 0x114;  // a vector
constexpr uint32_t kMat_Color = 0x2c;
constexpr uint32_t kMat_TexGen = 0x44;  // 1 for by kMat_TexXfm, a Transform
constexpr uint32_t kMat_TexXfm = 0x4c;
constexpr uint32_t kMat_Dirty = 0x188;
// TrackWidget: mMeshes, a list (first node +8) of {RndMesh*, next}; how long they
// are, for one held for a time to be scaled
constexpr uint32_t kWidget_FirstMesh = 0x28 + 8;
constexpr uint32_t kWidget_Length = 0x88;
// its ImmediateWidgetImp, and whether that only moves its meshes to where each is
constexpr uint32_t kWidget_Imp = 0xac;
constexpr uint32_t kImp_OnlyMoves = 12;

// TrackDir::DrawShowing's layers, in its order (a RndGroup* each)
struct Layer {
    uint32_t group;
    bool every_road;  // the other parts have it too; their notes are in the one layer
    bool scrolls;     // the camera goes along the song
    bool gems;        // lit as notes are
    bool own_width;   // isn't squeezed
};
constexpr Layer kLayers[] = {
    {0x29c, true, false, false, false},   // stationary back: the surface
    {0x2b4, true, false, false, false},   // stationary back, after the key shift
    {0x2c0, false, true, false, false},   // moving back: the beat lines
    {0x2e4, true, false, false, false},   // stationary middle: rails, pads
    {0x2f0, false, true, true, false},    // moving front: notes and tails
    {0x314, false, false, false, true},   // stationary front: the streak meter
    {0x320, false, false, false, true},   // always showing
};

// The look ----------------------------------------------------------------------

// from one road's middle to the next's, before the squeeze: a highway's width
constexpr float kPitch = 20;
constexpr float kSqueeze = 0.7f;
// the camera, back and up from the game's, for the roads to fit
constexpr float kCamY = -8, kCamZ = 4;
// how much farther the roads go than a highway
constexpr float kReach = 3;
// the highway's surface and rails, a RndMesh each; the last is the edges' glow
constexpr const char* kLong[] = {"flat_curve.mesh", "peakstate_plane.mesh", "overdrive_plane.mesh",
                                 "track_rails_guitar.mesh", "guitar_rails_style_FX.mesh"};
// the lanes' distance from the middle, and their pads' and notes' widths, times
// the game's
constexpr float kLaneX = 4.8f;
constexpr float kPadWidth = 2.2f;
constexpr float kGemWidth = 1.75f;
// the length of tail02.mesh, which the game makes its tails from
constexpr float kTailLength = 2;
// a pad put away
constexpr float kAway = -500, kIsAway = -400;
// how bright a road is, times its color: at the cap and under it
constexpr float kLit = 4.5f, kDark = 0.6f;
// and its rails
constexpr float kRails = 2.5f;

using Color = std::array<float, 3>;
constexpr std::array<Color, kParts> kColors{
    {{0.15f, 1.0f, 0.2f}, {1.0f, 0.12f, 0.1f}, {1.0f, 0.85f, 0.1f}, {1.0f, 0.5f, 0.05f}}};
// the five lanes' colors as the pads' set_color has them
constexpr const char* kSlotColors[] = {"green", "red", "yellow", "blue", "orange"};
constexpr int kSlots = 5;
// two_lane_model.h's lanes
constexpr std::array<int, 2> kLanes{1, 3};

using Xfm = std::array<uint32_t, kXfmWords>;

// What's found in a song's highway ----------------------------------------------

struct Road {
    uint32_t manager = 0, dir = 0;
    int current = -1;
    // each other part's first note not on the highway yet
    std::array<uint32_t, kParts> next{};
    float last_ms = 0;
    // changing parts: where the camera came from, in roads, and when
    float slide_from = 0;
    std::chrono::steady_clock::time_point slid_at{};
    uint32_t surface = 0, rails = 0, glow = 0;  // RndMat*
    // each part's widgets for notes and for tails, and the tails' shape
    std::array<uint32_t, kParts> gems{}, tails{};
    uint32_t tail_shape = 0;
    std::array<uint32_t, std::size(kLong)> longer{};  // kLong's
};
Road g_road;
uint32_t g_meter = 0;  // the crowd meter's RndDrawable
blitz::RoadPlane g_plane;
std::chrono::steady_clock::time_point g_plane_at{};

// One of a pad's meshes: the shape it has of its own and the ones in the five
// colors
struct PadMesh {
    uint32_t mesh = 0, own = 0;
    std::array<uint32_t, kSlots> shapes{};
};
struct Pads {
    uint32_t bar = 0;  // the NowBar they were last placed for
    std::array<uint32_t, kSlots> trans{};
    std::array<Xfm, kSlots> were{};
    // the two lanes' pads, for a right-handed player and a left-handed one
    std::array<std::array<PadMesh, 2>, 2> meshes{};
    // each part's widget for tails, whose length is changed, and what it was
    std::array<uint32_t, kParts> tails{};
    std::array<float, kParts> lengths{};
};
Pads g_pads;

float LoadF(uint8_t* base, uint32_t at) { return std::bit_cast<float>(REX_LOAD_U32(at)); }
void StoreF(uint8_t* base, uint32_t at, float f) { REX_STORE_U32(at, std::bit_cast<uint32_t>(f)); }
Xfm LoadXfm(uint8_t* base, uint32_t at) {
    Xfm xfm;
    for (int i = 0; i < kXfmWords; i++) xfm[i] = REX_LOAD_U32(at + i * 4);
    return xfm;
}
void StoreXfm(uint8_t* base, uint32_t at, const Xfm& xfm) {
    for (int i = 0; i < kXfmWords; i++) REX_STORE_U32(at + i * 4, xfm[i]);
}

// a named object in a directory, as its Hmx::Object; 0 without one
uint32_t Find(const PPCContext& ctx, uint8_t* base, uint32_t dir, const char* name) {
    PPCContext call = CallContext(ctx);
    const uint32_t symbol = band3::Symbol(call, base, name).value(base);
    call = CallContext(ctx);
    call.r3.u64 = dir;
    call.r4.u64 = symbol;
    call.r5.u64 = 0;
    ObjectDir__FindObject(call, base);
    return call.r3.u32;
}
// how far into a RndMesh its Hmx::Object is, by one that draws its own shape
uint32_t MeshInto(uint8_t* base, uint32_t object) {
    for (uint32_t d = 0; object && d < 0x400; d += 4) {
        if (REX_LOAD_U32(object - d + kMesh_Shape) == object - d) return d;
    }
    return 0;
}
// an ObjectDir's Hmx::Object, a virtual base
uint32_t ObjectOf(uint8_t* base, uint32_t dir) { return dir + REX_LOAD_U32(REX_LOAD_U32(dir + 4) + 4) + 4; }

void CallVirtual(const PPCContext& from, uint8_t* base, uint32_t object, uint32_t offset) {
    PPCContext ctx = CallContext(from);
    ctx.r3.u64 = object;
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(object) + offset));
}

// The pads ----------------------------------------------------------------------

uint32_t PadDir(int lane) { return g_pads.trans[kLanes[lane]] - kDir_Trans; }

void FindPadMeshes(const PPCContext& ctx, uint8_t* base) {
    static constexpr const char* kMeshes[] = {"gem_smasher_guitar_righty.mesh", "gem_smasher_guitar_lefty.mesh"};
    g_pads.meshes = {};
    uint32_t into = 0;
    for (int lane = 0; lane < 2; lane++) {
        const uint32_t dir = PadDir(lane);
        for (int hand = 0; hand < 2; hand++) {
            PadMesh pad;
            for (int c = 0; c < kSlots; c++) {
                const std::string shape = "_gem_smasher_guitar_" + std::to_string(c);
                uint32_t object = hand ? Find(ctx, base, dir, (shape + "_L.mesh").c_str()) : 0;
                // the middle one is the same in either hand
                if (!object) object = Find(ctx, base, dir, (shape + ".mesh").c_str());
                if (!object) return;
                if (!into) into = MeshInto(base, object);
                if (!into) return;
                pad.shapes[c] = object - into;
            }
            const uint32_t object = Find(ctx, base, dir, kMeshes[hand]);
            if (!object) continue;
            pad.mesh = object - into;
            pad.own = REX_LOAD_U32(pad.mesh + kMesh_Shape);
            g_pads.meshes[lane][hand] = pad;
        }
    }
}

// the pads in a part's color while its road is drawn; -1 for their own
void ColorPads(uint8_t* base, int part) {
    for (const auto& hands : g_pads.meshes) {
        for (const PadMesh& pad : hands) {
            if (!pad.mesh || !pad.own) continue;
            REX_STORE_U32(pad.mesh + kMesh_Shape, part < 0 ? pad.own : pad.shapes[blitz::kPartSlots[part]]);
        }
    }
}

// and the sparks a hit makes
void ColorSparks(const PPCContext& ctx, uint8_t* base, int part) {
    if (!g_pads.bar) return;
    for (int lane = 0; lane < 2; lane++) {
        const int slot = part < 0 ? kLanes[lane] : blitz::kPartSlots[part];
        PPCContext call = CallContext(ctx);
        band3::RunScriptWithThis(call, base, ObjectOf(base, PadDir(lane)),
                                 std::string("{$this set_color ") + kSlotColors[slot] + "}");
    }
}

// The other roads without pads, for as long as this is around
class NoPads {
public:
    NoPads(uint8_t* base, uint32_t dir) : base_(base) {
        const uint32_t plate = REX_LOAD_U32(dir + kTrack_SmasherPlate);
        if (!plate || !REX_LOAD_U8(plate + kDir_Drawable + kDrawable_Showing)) return;
        hidden_ = plate + kDir_Drawable + kDrawable_Showing;
        REX_STORE_U8(hidden_, 0);
    }
    ~NoPads() {
        uint8_t* base = base_;
        if (hidden_) REX_STORE_U8(hidden_, 1);
    }
    NoPads(const NoPads&) = delete;
    NoPads& operator=(const NoPads&) = delete;

private:
    uint8_t* base_;
    uint32_t hidden_ = 0;
};

// Sets the pads' places and what goes by them: the notes' lanes, the streak
// meter's size
void SetPads(const PPCContext& ctx, uint8_t* base, uint32_t manager, bool ours) {
    for (int i = 0; i < kSlots; i++) {
        const uint32_t trans = g_pads.trans[i], local = trans + kTrans_Local;
        StoreXfm(base, local, g_pads.were[i]);
        if (ours && (i == kLanes[0] || i == kLanes[1])) {
            StoreF(base, local, kPadWidth);
            StoreF(base, local + 4, 0);
            StoreF(base, local + 8, 0);
            StoreF(base, local + kXfm_Pos, i == kLanes[0] ? -kLaneX : kLaneX);
        } else if (ours) {
            StoreF(base, local + kXfm_Pos + 8, kAway);
        }
        if (!REX_LOAD_U8(trans + kTrans_Dirty)) {
            PPCContext call = CallContext(ctx);
            call.r3.u64 = trans;
            RndTransformable__SetDirty_Force(call, base);
        }
    }
    PPCContext call = CallContext(ctx);
    call.r3.u64 = manager;
    GemManager__UpdateSlotPositions(call, base);
    const uint32_t dir = REX_LOAD_U32(manager);
    if (ours) {
        for (const int i : kLanes) StoreF(base, REX_LOAD_U32(dir + kTrack_Slots) + i * kXfmWords * 4, kGemWidth);
    }
    const std::string size = ours ? std::to_string(kSqueeze) : "1";
    call = CallContext(ctx);
    band3::RunScriptWithThis(call, base, ObjectOf(base, dir),
                             "{if {exists streak.grp} {streak.grp set_local_scale " + size + " " + size + " " +
                                 size + "}}");
}

// Rock Band 3 Deluxe's label with the player's name is under the streak meter,
// which is lower here, so it would be cut off by the screen's edge: hidden, then
// as it was
void ShowName(const PPCContext& ctx, uint8_t* base, uint32_t dir, bool ours) {
    std::string script = "{do";
    for (int slot = 0; slot < 4; slot++) {
        const std::string label = "dx_track_label_username" + std::to_string(slot) + ".lbl";
        const std::string was = "$band3_blitz_name" + std::to_string(slot);
        script += " {if {exists " + label + "} ";
        script += ours ? "{set " + was + " {" + label + " get showing}} {" + label + " set_showing 0}}"
                       : "{" + label + " set_showing " + was + "}}";
    }
    PPCContext call = CallContext(ctx);
    band3::RunScriptWithThis(call, base, ObjectOf(base, dir), script + "}");
}

// The other parts' widgets for rolls are for their tails, whose shape is longer
// than a roll's; the played one's is for its rolls. -1 as they all were.
void SetTailLengths(uint8_t* base, int current) {
    for (int p = 0; p < kParts; p++) {
        if (!g_pads.tails[p]) continue;
        StoreF(base, g_pads.tails[p] + kWidget_Length,
               current < 0 || p == current ? g_pads.lengths[p] : kTailLength);
    }
}

// Every frame, as the game lays its pads out again after a song has started
// (GemManager::UpdateLeftyFlip)
void PlacePads(const PPCContext& ctx, uint8_t* base, uint32_t manager, int part) {
    const uint32_t bar = REX_LOAD_U32(manager + kManager_NowBar);
    if (!bar || (part < 0 && !g_pads.bar)) return;
    const uint32_t begin = REX_LOAD_U32(bar), end = REX_LOAD_U32(bar + 4);
    if (end - begin < kSlots * 4) return;
    std::array<uint32_t, kSlots> trans;
    for (int i = 0; i < kSlots; i++) {
        const uint32_t dir = REX_LOAD_U32(REX_LOAD_U32(begin + i * 4) + kSmasher_Dir);
        if (!dir) return;
        trans[i] = dir + kDir_Trans;
    }
    if (part < 0) {
        // another song, or player: only the pads that were moved go back
        if (trans != g_pads.trans) return;
        SetPads(ctx, base, manager, false);
        ColorSparks(ctx, base, -1);
        SetTailLengths(base, -1);
        ShowName(ctx, base, REX_LOAD_U32(manager), false);
        g_pads = {};
        return;
    }
    const uint32_t lane = trans[kLanes[0]] + kTrans_Local;
    const uint32_t slots = REX_LOAD_U32(REX_LOAD_U32(manager) + kTrack_Slots);
    const auto is = [&](uint32_t at, float value) { return std::abs(LoadF(base, at) - value) < 0.01f; };
    const bool away = LoadF(base, trans[0] + kTrans_Local + kXfm_Pos + 8) < kIsAway;
    if (g_pads.bar == bar && trans == g_pads.trans && away && is(lane, kPadWidth) &&
        is(lane + kXfm_Pos, -kLaneX) && is(slots + kLanes[0] * kXfmWords * 4, kGemWidth)) {
        return;
    }
    if (trans != g_pads.trans || (g_pads.bar != bar && !away)) {
        // not moved yet: how to put them back
        g_pads = {.trans = trans};
        for (int i = 0; i < kSlots; i++) g_pads.were[i] = LoadXfm(base, trans[i] + kTrans_Local);
        FindPadMeshes(ctx, base);
        ShowName(ctx, base, REX_LOAD_U32(manager), true);
    }
    g_pads.bar = bar;
    SetPads(ctx, base, manager, true);
    ColorSparks(ctx, base, part);
}

// The other parts' notes -----------------------------------------------------------

// the widget the game draws a lane's notes of a kind with
uint32_t WidgetFor(const PPCContext& ctx, uint8_t* base, uint32_t manager, int slot, const char* kind) {
    PPCContext call = CallContext(ctx);
    const uint32_t symbol = band3::Symbol(call, base, kind).value(base);
    const uint32_t name = ctx.r1.u32 - 0x100;  // above the call's own stack
    call = CallContext(ctx);
    call.r3.u64 = manager;
    call.r4.u64 = name;
    call.r5.s64 = slot;
    call.r6.u64 = symbol;
    __imp__GemManager__GetWidgetName(call, base);
    if (!(call.r3.u32 & 0xff)) return 0;
    const uint32_t found = REX_LOAD_U32(name);
    call = CallContext(ctx);
    call.r3.u64 = manager;
    call.r4.u64 = found;
    GemManager__GetWidgetByName(call, base);
    return call.r3.u32;
}

// TrackWidget::AddInstance(Transform, float seconds) in the lane `slot` of the
// road `x` to the side
void AddInstance(const PPCContext& ctx, uint8_t* base, uint32_t widget, uint32_t dir, int slot, float x, float y,
                 float seconds = 0) {
    Xfm xfm = LoadXfm(base, REX_LOAD_U32(dir + kTrack_Slots) + slot * kXfmWords * 4);
    xfm[12] = std::bit_cast<uint32_t>(std::bit_cast<float>(xfm[12]) + x);
    xfm[13] = std::bit_cast<uint32_t>(y);
    // the Transform by value: r4 to r10, then the stack
    PPCContext call = CallContext(ctx);
    const auto pair = [&](int i) { return static_cast<uint64_t>(xfm[i]) << 32 | xfm[i + 1]; };
    call.r3.u64 = widget;
    call.r4.u64 = pair(0);
    call.r5.u64 = pair(2);
    call.r6.u64 = pair(4);
    call.r7.u64 = pair(6);
    call.r8.u64 = pair(8);
    call.r9.u64 = pair(10);
    call.r10.u64 = pair(12);
    REX_STORE_U32(call.r1.u32 + 88, xfm[14]);
    REX_STORE_U32(call.r1.u32 + 92, xfm[15]);
    call.f1.f64 = seconds;
    TrackWidget__AddInstance(call, base);
}

float OffsetOf(const blitz::Run& run, int part, int current) {
    return static_cast<float>(run.Place(part) - run.Place(current)) * kPitch;
}

// puts the other parts' notes on as they come up the highway
void AddNotes(const PPCContext& ctx, uint8_t* base, const blitz::RoadSong& song, float ms) {
    Road& road = g_road;
    const float per_second = LoadF(base, road.dir + kTrack_YPerSecond);
    if (per_second <= 0) return;
    const float top = ms + LoadF(base, road.dir + kTrack_TopY) * kReach / per_second * 1000;
    const float bottom = ms + LoadF(base, road.dir + kTrack_BottomY) / per_second * 1000;
    const std::vector<uint32_t> lists = TrackLists(base, song.song_data, song.track);
    for (int p = 0; p < kParts; p++) {
        if (p == song.current || !song.run.Has(p) || !road.gems[p] || song.at[p] >= lists.size()) continue;
        const Gems gems = GemsOf(base, lists[song.at[p]]);
        const float x = OffsetOf(song.run, p, song.current);
        for (uint32_t& i = road.next[p]; i < gems.count; i++) {
            const uint32_t gem = gems.At(i);
            const float at = LoadF(base, gem + kGem_Ms);
            if (at >= top) break;
            const float held = REX_LOAD_U8(gem + kGem_Flags) & kGemNoSustain
                                   ? 0.0f
                                   : static_cast<float>(REX_LOAD_U16(gem + kGem_DurationMs));
            if (at + held < bottom || REX_LOAD_U8(gem + kGem_Players) == kGemPlayersCoda) continue;
            const uint32_t slots = REX_LOAD_U32(gem + kGem_Slots);
            const float y = at / 1000 * per_second;
            for (const int slot : kLanes) {
                if (!(slots >> slot & 1)) continue;
                if (held > 0 && road.tails[p]) {
                    AddInstance(ctx, base, road.tails[p], road.dir, slot, x, y, held / 1000);
                }
                if (at >= bottom) AddInstance(ctx, base, road.gems[p], road.dir, slot, x, y);
            }
        }
    }
}

// GemManager::Poll has run, at `ms`
void Poll(const PPCContext& ctx, uint8_t* base, uint32_t manager, float ms) {
    if (!blitz::RoadOn()) {
        PlacePads(ctx, base, manager, -1);
        return;
    }
    const blitz::RoadSong song = blitz::RoadSongNow();
    Road& road = g_road;
    if (road.manager != manager) {
        const uint32_t dir = REX_LOAD_U32(manager);
        if (!dir) return;
        road = {.manager = manager, .dir = dir, .current = song.current};
        // the surface's material is the highway's own; the rails' is by name,
        // its RndMat as far from its Hmx::Object as the surface's is
        road.surface = REX_LOAD_U32(dir + kTrack_SurfaceMat);
        const uint32_t surface = Find(ctx, base, dir, "surface.mat");
        const uint32_t rails = Find(ctx, base, dir, "rails.mat");
        if (road.surface && surface && rails) road.rails = rails + road.surface - surface;
        const uint32_t tail = Find(ctx, base, REX_LOAD_U32(manager + kManager_TailDir), "tail02.mesh");
        const uint32_t into = tail ? MeshInto(base, tail) : 0;
        road.tail_shape = into ? tail - into : 0;
        // the others draw another's shape, so by where this one's object is
        for (size_t i = 0; into && i < std::size(kLong); i++) {
            const uint32_t mesh = Find(ctx, base, dir, kLong[i]);
            if (!mesh) continue;
            road.longer[i] = mesh - into;
            if (i + 1 == std::size(kLong)) road.glow = REX_LOAD_U32(mesh - into + kMesh_Mat);
        }
        for (int p = 0; p < kParts; p++) {
            if (!song.run.Has(p)) continue;
            road.gems[p] = WidgetFor(ctx, base, manager, blitz::kPartSlots[p], "normal");
            // a held note's tail is in what the game draws a roll's lane with
            if (road.tail_shape) road.tails[p] = WidgetFor(ctx, base, manager, blitz::kPartSlots[p], "mash");
        }
        REXLOG_DEBUG("Blitz: road on highway {:08X}, surface {:08X}, rails {:08X}", dir, road.surface, road.rails);
    }
    PlacePads(ctx, base, manager, song.current);
    if (g_pads.tails != road.tails) {
        g_pads.tails = road.tails;
        for (int p = 0; p < kParts; p++) {
            if (road.tails[p]) g_pads.lengths[p] = LoadF(base, road.tails[p] + kWidget_Length);
        }
        SetTailLengths(base, song.current);
    }
    if (road.current != song.current) {
        // from wherever the last change had got to
        road.slide_from = blitz::SlideLeft(road.slide_from, std::chrono::duration<float, std::milli>(
                                                                std::chrono::steady_clock::now() - road.slid_at)
                                                                .count()) +
                          static_cast<float>(song.run.Place(road.current) - song.run.Place(song.current));
        road.slid_at = std::chrono::steady_clock::now();
        road.current = song.current;
        road.next = {};  // the change took every note off
        ColorSparks(ctx, base, song.current);
    }
    if (ms < road.last_ms - 500) road.next = {};  // the song started over
    road.last_ms = ms;
    AddNotes(ctx, base, song, ms);
}

// Drawing -----------------------------------------------------------------------

void SetCam(const PPCContext& ctx, uint8_t* base, uint32_t cam, Xfm xfm, float x, float y, float z, float squeeze) {
    const auto change = [&](int i, auto by) { xfm[i] = std::bit_cast<uint32_t>(by(std::bit_cast<float>(xfm[i]))); };
    for (int i = 0; i < 3; i++) change(i, [&](float f) { return f / squeeze; });
    change(12, [&](float f) { return f + x; });
    change(13, [&](float f) { return f + y; });
    change(14, [&](float f) { return f + z; });
    const uint32_t at = (ctx.r1.u32 - 0x200) & ~15u;  // above the call's own stack
    StoreXfm(base, at, xfm);
    PPCContext call = CallContext(ctx);
    call.r3.u64 = cam;
    call.r4.u64 = at;
    RndTransformable__SetWorldXfm(call, base);
    CallVirtual(ctx, base, cam, kCam_Select);
}

void SetColor(uint8_t* base, uint32_t mat, const Color& color, float times = 1) {
    if (!mat) return;
    for (int i = 0; i < 3; i++) StoreF(base, mat + kMat_Color + i * 4, color[i] * times);
    REX_STORE_U32(mat + kMat_Dirty, REX_LOAD_U32(mat + kMat_Dirty) | 1);
}
Color ColorOf(uint8_t* base, uint32_t mat) {
    Color color{1, 1, 1};
    for (int i = 0; mat && i < 3; i++) color[i] = LoadF(base, mat + kMat_Color + i * 4);
    return color;
}

// The other parts' tails with the shape and material the game gives a tail of
// that color, rather than a roll's, for as long as this is around. A roll's
// has bones, which the game makes it longer by; without any, and not only moved,
// it's scaled.
class TailMats {
public:
    TailMats(uint8_t* base, const blitz::RoadSong& song) : base_(base) {
        const uint32_t mats = REX_LOAD_U32(g_road.manager + kManager_TailMats);
        for (int p = 0; mats && p < kParts; p++) {
            if (p == song.current || !g_road.tails[p]) continue;
            const uint32_t mat = REX_LOAD_U32(mats + blitz::kPartSlots[p] * 4);
            const uint32_t node = REX_LOAD_U32(g_road.tails[p] + kWidget_FirstMesh);
            const uint32_t mesh = node ? REX_LOAD_U32(node) : 0;
            const uint32_t imp = REX_LOAD_U32(g_road.tails[p] + kWidget_Imp);
            if (!mat || !mesh || !imp) continue;
            was_[p] = {mesh, REX_LOAD_U32(mesh + kMesh_Mat), REX_LOAD_U32(mesh + kMesh_Shape),
                       REX_LOAD_U32(mesh + kMesh_Bones + 4), imp, REX_LOAD_U8(imp + kImp_OnlyMoves)};
            REX_STORE_U8(imp + kImp_OnlyMoves, 0);
            REX_STORE_U32(mesh + kMesh_Mat, mat);
            REX_STORE_U32(mesh + kMesh_Shape, g_road.tail_shape);
            REX_STORE_U32(mesh + kMesh_Bones + 4, REX_LOAD_U32(mesh + kMesh_Bones));
        }
    }
    ~TailMats() {
        uint8_t* base = base_;
        for (const Was& was : was_) {
            if (!was.mesh) continue;
            REX_STORE_U32(was.mesh + kMesh_Mat, was.mat);
            REX_STORE_U32(was.mesh + kMesh_Shape, was.shape);
            REX_STORE_U32(was.mesh + kMesh_Bones + 4, was.bones_end);
            REX_STORE_U8(was.imp + kImp_OnlyMoves, was.only_moves);
        }
    }
    TailMats(const TailMats&) = delete;
    TailMats& operator=(const TailMats&) = delete;

private:
    struct Was {
        uint32_t mesh = 0, mat = 0, shape = 0, bones_end = 0, imp = 0;
        uint8_t only_moves = 0;
    };
    uint8_t* base_;
    std::array<Was, kParts> was_{};
};

// an RndEnvironTracker: the RndEnviron* at `lights`, until it goes
class Lights {
public:
    Lights(const PPCContext& ctx, uint8_t* base, uint32_t lights, uint32_t tracker)
        : ctx_(ctx), base_(base), tracker_(tracker) {
        const uint32_t origin = ctx.r1.u32 - 0x280;
        for (int i = 0; i < 4; i++) REX_STORE_U32(origin + i * 4, 0);
        PPCContext call = CallContext(ctx);
        call.r3.u64 = tracker;
        call.r4.u64 = REX_LOAD_U32(lights);
        call.r5.u64 = origin;
        RndEnvironTracker__ct(call, base);
    }
    ~Lights() {
        PPCContext call = CallContext(ctx_);
        call.r3.u64 = tracker_;
        RndEnvironTracker__dt(call, base_);
    }
    Lights(const Lights&) = delete;
    Lights& operator=(const Lights&) = delete;

private:
    const PPCContext& ctx_;
    uint8_t* base_;
    uint32_t tracker_;
};

// The highway going kReach times as far from its strikeline, for as long as this
// is around: what it's made of, how far the camera sees, and where it all fades
class Longer {
public:
    Longer(const PPCContext& ctx, uint8_t* base, uint32_t dir, uint32_t cam, float cam_y)
        : ctx_(ctx), base_(base), cam_(cam), far_(LoadF(base, cam + kCam_Far)) {
        // the fades are from the camera, and so is what's before the strikeline
        const float before = -cam_y;
        const auto stretch = [&](float f) { return before + (f - before) * kReach - kCamY; };
        for (const uint32_t lights : {kTrack_Environ, kTrack_GemEnviron}) {
            const uint32_t at = REX_LOAD_U32(dir + lights);
            if (!at || (!fades_.empty() && fades_[0].first == at + kEnviron_FadeStart)) continue;
            for (const uint32_t fade : {kEnviron_FadeStart, kEnviron_FadeEnd}) {
                fades_.emplace_back(at + fade, LoadF(base, at + fade));
                StoreF(base, at + fade, stretch(LoadF(base, at + fade)));
            }
        }
        SetFar(stretch(far_));
        for (size_t i = 0; i < g_road.longer.size(); i++) Scale(g_road.longer[i], true, i);
        // its pattern goes on, rather than being stretched
        if (const uint32_t mat = g_road.surface) {
            tex_gen_ = REX_LOAD_U32(mat + kMat_TexGen);
            tex_ = LoadXfm(base, mat + kMat_TexXfm);
            Xfm tex = tex_;
            for (int i = 4; i < 7; i++) tex[i] = std::bit_cast<uint32_t>(std::bit_cast<float>(tex[i]) * kReach);
            SetTex(tex, 1);
        }
    }
    ~Longer() {
        for (const auto& [at, was] : fades_) StoreF(base_, at, was);
        if (g_road.surface) SetTex(tex_, tex_gen_);
        SetFar(far_);
        for (size_t i = 0; i < g_road.longer.size(); i++) Scale(g_road.longer[i], false, i);
    }
    Longer(const Longer&) = delete;
    Longer& operator=(const Longer&) = delete;

private:
    void SetFar(float far_plane) {
        PPCContext call = CallContext(ctx_);
        call.r3.u64 = cam_;
        call.f1.f64 = LoadF(base_, cam_ + kCam_Near);
        call.f2.f64 = far_plane;
        call.f3.f64 = LoadF(base_, cam_ + kCam_Fov);
        call.f4.f64 = LoadF(base_, cam_ + kCam_Fov + 4);
        RndCam__SetFrustum(call, base_);
    }
    void SetTex(const Xfm& xfm, uint32_t gen) {
        uint8_t* base = base_;
        REX_STORE_U32(g_road.surface + kMat_TexGen, gen);
        StoreXfm(base, g_road.surface + kMat_TexXfm, xfm);
        REX_STORE_U32(g_road.surface + kMat_Dirty, REX_LOAD_U32(g_road.surface + kMat_Dirty) | 3);
    }
    // along the highway: a mesh's y axis
    void Scale(uint32_t mesh, bool longer, size_t i) {
        uint8_t* base = base_;
        if (!mesh) return;
        const uint32_t trans = mesh + kMesh_Trans, local = trans + kTrans_Local;
        if (longer) were_[i] = LoadXfm(base, local);
        Xfm xfm = were_[i];
        for (int axis = 4; longer && axis < 7; axis++) {
            xfm[axis] = std::bit_cast<uint32_t>(std::bit_cast<float>(xfm[axis]) * kReach);
        }
        StoreXfm(base, local, xfm);
        if (REX_LOAD_U8(trans + kTrans_Dirty)) return;
        PPCContext call = CallContext(ctx_);
        call.r3.u64 = trans;
        RndTransformable__SetDirty_Force(call, base);
    }

    const PPCContext& ctx_;
    uint8_t* base_;
    uint32_t cam_;
    float far_;
    std::vector<std::pair<uint32_t, float>> fades_;
    std::array<Xfm, std::size(kLong)> were_{};
    Xfm tex_{};
    uint32_t tex_gen_ = 0;
};

// Where the road is in the picture, by the camera at `xfm` moved to `x`
void SetPlane(uint8_t* base, uint32_t cam, const Xfm& xfm, float x, const blitz::RoadSong& song) {
    const auto f = [&](int i) { return std::bit_cast<float>(xfm[i]); };
    const float pos[] = {f(12) + x, f(13) + kCamY, f(14) + kCamZ};
    const float zoom = 360 / std::tan(LoadF(base, cam + kCam_Fov) / 2);
    // how far right, forward and up of the camera a point on the road is
    const auto row = [&](int axis, float times) {
        const float at = -(pos[0] * f(axis) + pos[1] * f(axis + 1) + pos[2] * f(axis + 2));
        return std::array<float, 3>{f(axis) * times, f(axis + 1) * times, at * times};
    };
    const auto right = row(0, kSqueeze * zoom), forward = row(4, 1), up = row(8, zoom);
    g_plane.on = true;
    g_plane.across = 1 / kSqueeze;
    for (int i = 0; i < 3; i++) {
        g_plane.to_picture[i] = right[i] + 640 * forward[i];
        g_plane.to_picture[3 + i] = 360 * forward[i] - up[i];
        g_plane.to_picture[6 + i] = forward[i];
    }
    for (int p = 0; p < kParts; p++) g_plane.middle[p] = OffsetOf(song.run, p, song.current);
    g_plane_at = std::chrono::steady_clock::now();
}

// The highway `dir` is the one the road is on, and is showing
bool Drawn(const PPCContext& ctx, uint8_t* base, uint32_t dir) {
    if (!blitz::RoadOn() || !dir || dir != g_road.dir || !REX_LOAD_U32(dir + kTrack_Cam)) return false;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = dir;
    TrackDir__IsEnabled(call, base);
    const uint32_t group = REX_LOAD_U32(dir + kTrack_ShowingWhenEnabled);
    return (call.r3.u32 & 0xff) && group && REX_LOAD_U8(group + kGroup_Showing);
}

// TrackDir::DrawShowing, for every road
void Draw(const PPCContext& ctx, uint8_t* base, uint32_t dir) {
    const blitz::RoadSong song = blitz::RoadSongNow();
    const uint32_t cam = REX_LOAD_U32(dir + kTrack_Cam);
    const uint32_t cam_before = REX_LOAD_U32(kCurrentCam);
    if (REX_LOAD_U8(cam + kTrans_Dirty)) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = cam;
        RndTransformable__WorldXfm_Force(call, base);
    }
    const Xfm xfm = LoadXfm(base, cam + kTrans_World);
    PPCContext call = CallContext(ctx);
    call.r3.u64 = kTheTaskMgr;
    call.r4.u64 = kRealTime;
    TaskMgr__Seconds(call, base);
    const float along = static_cast<float>(call.f1.f64) * LoadF(base, dir + kTrack_YPerSecond);
    const float slid = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - g_road.slid_at).count();
    const float x = blitz::CameraAt(blitz::SlideLeft(g_road.slide_from, slid), song.run.Middle(song.current)) * kPitch;

    SetPlane(base, cam, xfm, x, song);

    const Color surface = ColorOf(base, g_road.surface), rails = ColorOf(base, g_road.rails),
                glow = ColorOf(base, g_road.glow);
    const auto draw = [&](const Layer& layer, uint32_t group, int part) {
        const float squeeze = layer.own_width ? 1 : kSqueeze;
        // sideways is in the squeezed road's units
        const float off = (x - OffsetOf(song.run, part, song.current)) * (layer.own_width ? kSqueeze : 1);
        SetCam(ctx, base, cam, xfm, off, kCamY + (layer.scrolls ? along : 0), kCamZ, squeeze);
        SetColor(base, g_road.rails, kColors[part], kRails);
        SetColor(base, g_road.glow, kColors[part], std::max({glow[0], glow[1], glow[2]}));
        SetColor(base, g_road.surface, kColors[part], song.run.AtCap(part) ? kLit : kDark);
        ColorPads(base, part);
        CallVirtual(ctx, base, group + kGroup_Drawable, kDrawable_DrawShowing);
    };
    {
        const Longer longer(ctx, base, dir, cam, std::bit_cast<float>(xfm[13]));
        const Lights lights(ctx, base, dir + kTrack_Environ, ctx.r1.u32 - 0x300);
        const TailMats tails(base, song);
        for (const Layer& layer : kLayers) {
            const uint32_t group = REX_LOAD_U32(dir + layer.group);
            if (!group) continue;
            if (layer.every_road) {
                const NoPads none(base, dir);
                for (int p = 0; p < kParts; p++) {
                    if (p != song.current && song.run.Has(p)) draw(layer, group, p);
                }
            }
            // the player's road last, over its neighbors' edges
            if (layer.gems) {
                const Lights gem_lights(ctx, base, dir + kTrack_GemEnviron, ctx.r1.u32 - 0x2c0);
                draw(layer, group, song.current);
            } else {
                draw(layer, group, song.current);
            }
        }
    }
    ColorPads(base, -1);
    SetColor(base, g_road.surface, surface);
    SetColor(base, g_road.rails, rails);
    SetColor(base, g_road.glow, glow);
    SetCam(ctx, base, cam, xfm, 0, 0, 0, 1);
    // the HUD is drawn next, by whichever camera this was
    if (cam_before) CallVirtual(ctx, base, cam_before, kCam_Select);
}

}  // namespace

namespace band3::blitz {

// the pads are kept from song to song, so what was moved is still to put back
void ForgetRoad() {
    g_road = {};
    g_plane = {};
}

RoadPlane PlaneNow() {
    const bool old = std::chrono::steady_clock::now() - g_plane_at > std::chrono::milliseconds(250);
    return old ? RoadPlane{} : g_plane;
}

int RoadSlot(int slot) {
    if (!RoadOn() || slot < 0 || slot >= kSlots) return slot;
    return kPartSlots[RoadSongNow().current];
}

}  // namespace band3::blitz

// void TrackDir::DrawShowing()
extern "C" REX_FUNC(TrackDir__DrawShowing)
{
    const uint32_t dir = ctx.r3.u32 - kDir_Drawable;
    if (!Drawn(ctx, base, dir)) return __imp__TrackDir__DrawShowing(ctx, base);
    Draw(ctx, base, dir);
}

// void BandCrowdMeter::Poll()
extern "C" REX_FUNC(BandCrowdMeter__Poll)
{
    g_meter = ctx.r3.u32 - kDir_Pollable + kDir_Drawable;
    __imp__BandCrowdMeter__Poll(ctx, base);
}

// void RndDir::DrawShowing(): not the crowd meter's, as nobody can fail in Blitz
// and the ladder is where it goes
extern "C" REX_FUNC(RndDir__DrawShowing)
{
    if (ctx.r3.u32 == g_meter && blitz::RoadOn()) return;
    __imp__RndDir__DrawShowing(ctx, base);
}

// void GemManager::Poll(float ms, ...)
extern "C" REX_FUNC(GemManager__Poll)
{
    const PPCContext saved = ctx;
    // before the game puts the played part's rolls on
    if (blitz::RoadOn() && g_road.manager == saved.r3.u32) SetTailLengths(base, blitz::RoadSongNow().current);
    __imp__GemManager__Poll(ctx, base);
    Poll(saved, base, saved.r3.u32, static_cast<float>(saved.f1.f64));
}

// float TrackDir::TopSeconds(): how long before it's played a note comes up
extern "C" REX_FUNC(TrackDir__TopSeconds)
{
    const uint32_t dir = ctx.r3.u32;
    __imp__TrackDir__TopSeconds(ctx, base);
    if (blitz::RoadOn() && dir == g_road.dir) ctx.f1.f64 *= kReach;
}

// RndMat* GemRepTemplate::GetSlotMat(int, int slot): a held note's tail
extern "C" REX_FUNC(GemRepTemplate__GetSlotMat)
{
    ctx.r5.s64 = band3::blitz::RoadSlot(ctx.r5.s32);
    __imp__GemRepTemplate__GetSlotMat(ctx, base);
}
