#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include "generated/band3_init.h"
#include "src/Game/DataArray.h"
#include "src/Game/DataNode.h"
#include "src/Game/Symbol.h"
#include "src/Game/song_id.h"

// A custom song may give song_id as text. RB3 reads the node as an int and
// gets the text's address, so every such song gets a meaningless ID. RB3Enhanced
// turns the text into a number (crc32 of it); so does band3, to agree with it.
// SongMetadata's constructor is corrected in DataNode__Int (src/Game/DataNode.cpp);
// GetSongID, which looks song_id up in a song's data array, is corrected here.

extern "C" void __imp__GetSongID(PPCContext& ctx, uint8_t* base);

namespace band3 {

void LogSongIdCorrection(std::string_view text, int32_t id) {
    static std::mutex mutex;
    static std::set<std::string, std::less<>> seen;
    {
        std::lock_guard lock(mutex);
        if (!seen.emplace(text).second)
            return;
    }
    REXLOG_INFO("song_id: text song ID \"{}\" is {}", text, id);
}

}  // namespace band3

namespace {

// the node's text if it's a symbol or a string, else null
const char* NodeText(uint8_t* base, const band3::DataNode* n) {
    if (n->type == band3::kDataSymbol)
        return reinterpret_cast<const char*>(REX_RAW_ADDR(n->value));
    if (n->type == band3::kDataString) {
        auto* arr = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(n->value));
        return reinterpret_cast<const char*>(REX_RAW_ADDR(arr->mNodes));
    }
    return nullptr;
}

// the value node of the (song_id ...) child in an array, or null
const band3::DataNode* FindSongId(uint8_t* base, uint32_t array_addr, uint32_t sym) {
    auto* arr = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(array_addr));
    auto* nodes = reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(arr->mNodes));
    const int size = static_cast<short>(arr->mSize);
    for (int i = 0; i < size; ++i) {
        if (nodes[i].type != band3::kDataArray)
            continue;
        auto* child = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(nodes[i].value));
        if (static_cast<short>(child->mSize) < 2)
            continue;
        auto* cn = reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(child->mNodes));
        if (cn[0].type == band3::kDataSymbol && cn[0].value == sym)
            return &cn[1];
    }
    return nullptr;
}

}  // namespace

// int GetSongID(const DataArray* song, const DataArray* missing_data)
extern "C" REX_FUNC(GetSongID) {
    const uint32_t song = ctx.r3.u32;
    const uint32_t missing = ctx.r4.u32;
    __imp__GetSongID(ctx, base);

    static const uint32_t sym = band3::Symbol(ctx, base, "song_id").value(base);
    if (!sym)
        return;

    // same order as the original: song, then missing_data if song had none
    const band3::DataNode* found = FindSongId(base, song, sym);
    if (!found && missing)
        found = FindSongId(base, missing, sym);
    if (!found)
        return;
    const char* text = NodeText(base, found);
    if (!text)
        return;
    const int32_t id = band3::CorrectedSongId(text);
    band3::LogSongIdCorrection(text, id);
    ctx.r3.u64 = static_cast<uint64_t>(static_cast<int64_t>(id));
}

// A song with an entry in missing_song_data (songs/gen/missing_song_data.dtb,
// the game's corrections for exported and DLC songs, by shortname) can get two
// IDs. BandSongMgr::AddSongData files it under GetSongID(song, missing), which
// reads the song's own song_id first, but builds its metadata as
// BandSongMetadata(missing, song), whose constructor reads missing_song_data's
// first. When both give one and they differ (Rock Band 2 disc songs from band3's
// importer, which carry IDs of their own while missing_song_data gives their
// exports', or a custom reusing an exported song's shortname), the metadata's
// ID is one the song manager doesn't have: the Music Library's SongRecord asks
// BandSongMgr::Data for it, gets null, and crashes reading its rating. The song
// cache keeps both IDs, so a cached song carries the mismatch too. Every other
// part of the song manager (SongMgr::ContentLoaded, the cache) goes by the ID
// it's filed under, so the metadata is given that one.

namespace {

// SongMetadata: mShortName Symbol +0x2C, mID +0x30
constexpr uint32_t kSongMetadata_ShortName = 0x2C;
constexpr uint32_t kSongMetadata_Id = 0x30;
// ReadCachedMetadataFromStream's frame: the cached song's ID at 84(r31)
constexpr uint32_t kCachedIdInFrame = 84;

uint8_t* GuestBase() { return rex::system::kernel_memory()->virtual_membase(); }

void FileSongIdAs(uint32_t metadata, int32_t filed_id) {
    if (!metadata)
        return;
    uint8_t* base = GuestBase();
    const int32_t own = static_cast<int32_t>(REX_LOAD_U32(metadata + kSongMetadata_Id));
    if (own == filed_id)
        return;
    REX_STORE_U32(metadata + kSongMetadata_Id, static_cast<uint32_t>(filed_id));

    std::string name = "?";
    if (const uint32_t sym = REX_LOAD_U32(metadata + kSongMetadata_ShortName))
        name = reinterpret_cast<const char*>(REX_RAW_ADDR(sym));
    static std::mutex mutex;
    static std::set<std::string, std::less<>> seen;
    {
        std::lock_guard lock(mutex);
        if (!seen.insert(name).second)
            return;
    }
    REXLOG_INFO("song_id: {} has song ID {} but missing_song_data gives {}; using {}", name,
                filed_id, own, filed_id);
}

}  // namespace

void SongIdFiledHook(PPCRegister& r27, PPCRegister& r30) {
    FileSongIdAs(r30.u32, r27.s32);
}

void SongIdCachedHook(PPCRegister& r29, PPCRegister& r31) {
    uint8_t* base = GuestBase();
    FileSongIdAs(r29.u32, static_cast<int32_t>(REX_LOAD_U32(r31.u32 + kCachedIdInFrame)));
}
