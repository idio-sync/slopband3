#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/runtime.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <future>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "src/Hooks/dynamic_tex.h"
#include "src/settings.h"
#include "src/Video/music_video.h"
#include "src/Video/music_video_icon.h"
#include "src/Video/video_files.h"

// music_video_song_marks: the Music Library shows a video icon at the right of
// each song's row that has a music video, just before where its score goes.
//
// The row's own layout (ui/resource/list/gen/list_song_select_browser.milo)
// has no slot for it, but it has difficulty_bg: a small square mesh behind a
// played song's difficulty, at the row's right. A list row draws each of its
// slots' meshes through its UIListMeshElement (rb3-xenon ui/UIListMesh.cpp),
// filled with the row's material (MusicLibrary::Mat, none for an unplayed
// song) and drawn at the row's transform. For a song with a video, that mesh
// is drawn once more, after the game's own, with the icon's material
// (music_video_icon.h's, loaded through dynamic_tex.h) and moved along the
// row by kIconShift: the same column on every row, played or not.
//
// A title long enough to reach it is cut shorter on those rows: before
// MusicLibrary::Text writes a row's "song" label, the label (each row has its
// own) is narrowed by kTitleRoom, so the game's own fit ends it with "..."
// before the icon.
//
// Which songs have one is read from the videos folders: at first as the list
// is first filled, then off the game's thread, a few seconds apart while it's
// filled, so a video downloaded from the Music Videos screen meanwhile is
// marked from then on.

extern "C" void __imp__MusicLibrary__Text(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__UIListMeshElement__Fill(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__UIListMeshElement__Draw(PPCContext& ctx, uint8_t* base);
REX_EXTERN(SongSortMgr__GetSort);
REX_EXTERN(MusicLibrary__GetNodeByIndex);

namespace {

// globals
constexpr uint32_t kTheMusicLibraryPtr = 0x82DFD3A8;  // MusicLibrary*
constexpr uint32_t kTheSongSortMgrPtr = 0x82DFEE5C;   // SongSortMgr*

// struct offsets
constexpr uint32_t kMusicLibrary_SortType = 0xFC;     // SongSortType of the list shown
constexpr uint32_t kUIListSlot_MatchNameBuf = 0x6C;   // String mMatchName's buffer
constexpr uint32_t kSortNode_Record = 0x40;           // a song node's SongRecord*
constexpr uint32_t kSongRecord_Metadata = 0x108;      // SongMetadata*
constexpr uint32_t kSongMetadata_ShortName = 0x2C;    // Symbol
constexpr uint32_t kUILabel_Width = 0x1A0;            // float mWidth, what FitText fits to
constexpr uint32_t kMeshElement_ListMesh = 0x4;       // UIListMesh*
constexpr uint32_t kMeshElement_Mat = 0x8;            // RndMat*, the row's
constexpr uint32_t kTransform_Size = 0x40;            // Matrix3's rows, 16 bytes each, then v
constexpr uint32_t kTransform_V = 0x30;

// SortNode's vtable: GetType() after Hmx::Object's 21 methods
constexpr uint32_t kSortNode_GetType = 21;
constexpr int32_t kNodeSong = 4;

// UIListProvider is MusicLibrary's first base, so a row's provider is the
// library itself
constexpr const char* kTitleSlot = "song";
constexpr const char* kIconSlot = "difficulty_bg";
// how far the icon is from difficulty_bg, along the row, in the list's units:
// just before the score's percentage
constexpr float kIconShift = -62.0f;
// how much narrower a marked row's title is, so it ends before the icon
constexpr float kTitleRoom = 24.0f;
constexpr auto kRescan = std::chrono::seconds(3);
// the moved transform, below the caller's frame, and the stack the game's
// functions are called with, below that
constexpr uint32_t kXfmBelow = 0x500;
constexpr uint32_t kCallBelow = 0x600;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr) = value;
}

float LoadFloat(uint8_t* base, uint32_t addr) {
    const uint32_t bits = Load32(base, addr);
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

void StoreFloat(uint8_t* base, uint32_t addr, float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, sizeof(bits));
    Store32(base, addr, bits);
}

const char* GuestStr(uint8_t* base, uint32_t addr) {
    return addr ? rex::memory::GuestPtr<const char*>(base, addr) : nullptr;
}

// context for calling a guest function from a hook: a stack below the
// caller's frame, with its r13 (as band3::Symbol does)
PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

bool SlotIs(uint8_t* base, uint32_t slot, const char* name) {
    const char* match = slot ? GuestStr(base, Load32(base, slot + kUIListSlot_MatchNameBuf)) : nullptr;
    return match && std::strcmp(match, name) == 0;
}

// the shortnames with a video (VideoNameKey's), and the look that reads them next
std::mutex g_mutex;
std::set<std::string> g_names;
std::future<std::set<std::string>> g_scan;
std::chrono::steady_clock::time_point g_scanned{};

// whether the song has a video, as last read; a new read started when that
// was a while ago
bool Listed(const char* shortname) {
    std::lock_guard lock(g_mutex);
    // the first read waited for, so the first rows filled are marked
    if (g_scanned == std::chrono::steady_clock::time_point{}) {
        g_names = band3::video::VideoNames(band3::video::MusicVideoFolders());
        g_scanned = std::chrono::steady_clock::now();
    }
    if (g_scan.valid() && g_scan.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        g_names = g_scan.get();
    }
    const auto now = std::chrono::steady_clock::now();
    if (!g_scan.valid() && now - g_scanned >= kRescan) {
        g_scanned = now;
        g_scan = std::async(std::launch::async,
                            [] { return band3::video::VideoNames(band3::video::MusicVideoFolders()); });
    }
    return g_names.count(band3::video::VideoNameKey(shortname)) != 0;
}

bool MarksOn() { return REXCVAR_GET(music_video_song_marks) && band3::video::MusicVideosOn(); }

// the shortname of the song in list row idx, or null for a row that isn't a song
const char* RowShortName(PPCContext& ctx, uint8_t* base, uint32_t library, int32_t idx) {
    const uint32_t sort_mgr = Load32(base, kTheSongSortMgrPtr);
    if (!sort_mgr) return nullptr;

    // SongSortMgr::GetSort(SongSortMgr*, SongSortType) -> NodeSort*
    PPCContext call = CallContext(ctx, kCallBelow);
    call.r3.u64 = sort_mgr;
    call.r4.u64 = Load32(base, library + kMusicLibrary_SortType);
    SongSortMgr__GetSort(call, base);
    const uint32_t sort = call.r3.u32;
    if (!sort) return nullptr;

    // NodeSort::GetNode(NodeSort*, int) -> SortNode*
    call = CallContext(ctx, kCallBelow);
    call.r3.u64 = sort;
    call.r4.u64 = static_cast<uint32_t>(idx);
    MusicLibrary__GetNodeByIndex(call, base);
    const uint32_t node = call.r3.u32;
    if (!node) return nullptr;

    // SortNode::GetType(SortNode*), virtual
    const uint32_t get_type = Load32(base, Load32(base, node) + kSortNode_GetType * 4);
    call = CallContext(ctx, kCallBelow);
    call.r3.u64 = node;
    rex::runtime::ResolveIndirectFunction(get_type)(call, base);
    if (call.r3.s32 != kNodeSong) return nullptr;

    const uint32_t record = Load32(base, node + kSortNode_Record);
    const uint32_t metadata = record ? Load32(base, record + kSongRecord_Metadata) : 0;
    if (!metadata) return nullptr;
    return GuestStr(base, Load32(base, metadata + kSongMetadata_ShortName));
}

// whether list row idx is a song with a video
bool RowMarked(PPCContext& ctx, uint8_t* base, uint32_t library, int32_t idx) {
    if (!MarksOn()) return false;
    const char* shortname = RowShortName(ctx, base, library, idx);
    return shortname && *shortname && Listed(shortname);
}

// game's thread only, from here on
// each song label's width as the list made it, so a row can go back to it
std::unordered_map<uint32_t, float> g_title_widths;
// the difficulty_bg elements filled for a song with a video
std::unordered_set<uint32_t> g_marked_elements;
// the icon's DynamicTex, made the first time it's shown and kept; and whether
// it couldn't be
uint32_t g_icon = 0;
bool g_icon_failed = false;

uint32_t IconMat(PPCContext& ctx, uint8_t* base) {
    if (!g_icon && !g_icon_failed) {
        g_icon = band3::LoadDynamicTex(ctx, base, std::string(band3::video::kMusicVideoIconPath),
                                       "music_video_icon");
        g_icon_failed = !g_icon;
        if (g_icon_failed) REXLOG_WARN("Music video marks: the icon didn't load");
    }
    return g_icon ? band3::DynamicTexMat(base, g_icon) : 0;
}

}  // namespace

// MusicLibrary::Text(MusicLibrary*, int, int idx, UIListLabel* slot, UILabel*
// label), the text of a list row's label slot: a song's title narrowed first
// on a marked row
extern "C" REX_FUNC(MusicLibrary__Text) {
    const uint32_t library = ctx.r3.u32;
    const int32_t idx = ctx.r5.s32;
    const uint32_t slot = ctx.r6.u32;
    const uint32_t label = ctx.r7.u32;
    if (library && label && SlotIs(base, slot, kTitleSlot)) {
        const float width = g_title_widths.try_emplace(label, LoadFloat(base, label + kUILabel_Width))
                                .first->second;
        StoreFloat(base, label + kUILabel_Width,
                   RowMarked(ctx, base, library, idx) ? width - kTitleRoom : width);
    }
    __imp__MusicLibrary__Text(ctx, base);
}

// UIListMeshElement::Fill(UIListMeshElement*, const UIListProvider&, int, int
// idx): a row's mesh slot given its material
extern "C" REX_FUNC(UIListMeshElement__Fill) {
    const uint32_t element = ctx.r3.u32;
    const uint32_t provider = ctx.r4.u32;
    const int32_t idx = ctx.r6.s32;
    PPCContext entry = ctx;
    __imp__UIListMeshElement__Fill(ctx, base);

    const uint32_t list_mesh = Load32(base, element + kMeshElement_ListMesh);
    if (provider && provider == Load32(base, kTheMusicLibraryPtr) && SlotIs(base, list_mesh, kIconSlot) &&
        RowMarked(entry, base, provider, idx) && IconMat(entry, base)) {
        g_marked_elements.insert(element);
    } else {
        g_marked_elements.erase(element);
    }
}

// UIListMeshElement::Draw(UIListMeshElement*, const Transform&, float alpha,
// UIColor*, Box* box): the row's mesh drawn at the row's transform, or with a
// box, measured into it. A marked one is drawn again as the icon.
extern "C" REX_FUNC(UIListMeshElement__Draw) {
    const uint32_t element = ctx.r3.u32;
    const uint32_t xfm = ctx.r4.u32;
    const uint32_t box = ctx.r6.u32;
    PPCContext entry = ctx;
    __imp__UIListMeshElement__Draw(ctx, base);

    if (box || !g_marked_elements.count(element) || !g_icon || !MarksOn()) return;
    // the transform moved along its own x
    const uint32_t moved = entry.r1.u32 - kXfmBelow;
    std::memcpy(base + moved, base + xfm, kTransform_Size);
    for (uint32_t axis = 0; axis < 3; axis++) {
        const float along = LoadFloat(base, xfm + axis * 4);
        StoreFloat(base, moved + kTransform_V + axis * 4,
                   LoadFloat(base, xfm + kTransform_V + axis * 4) + along * kIconShift);
    }
    // drawn with the icon's material and no colour of the row's
    const uint32_t row_mat = Load32(base, element + kMeshElement_Mat);
    Store32(base, element + kMeshElement_Mat, band3::DynamicTexMat(base, g_icon));
    PPCContext call = CallContext(entry, kCallBelow);
    call.r3.u64 = element;
    call.r4.u64 = moved;
    call.f1 = entry.f1;
    call.r5.u64 = 0;
    call.r6.u64 = 0;
    __imp__UIListMeshElement__Draw(call, base);
    Store32(base, element + kMeshElement_Mat, row_mat);
}
