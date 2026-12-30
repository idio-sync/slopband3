// The song list RB3 sends to Rock Central (GoCentral), made in one go.
//
// RockCentral::SyncAvailableSongs, called by BandSongMgr::ContentDone after every
// content refresh while the game is logged in, sends the IDs of the ranked songs
// that aren't on the disc ("sids"), and of those with a pro upgrade ("usids"),
// each as one string. It adds each ID to the string with String +=, which finds
// the string's end, takes a new block one ID longer and copies everything over,
// so the time grows with the square of the library: with 6,000 songs, 1 to 3 s
// of the freeze at every refresh.
//
// Here the function gets empty lists, so it adds nothing, and its two strings
// are filled as it hands each to make_pair, sids then usids. What's sent is the
// same: GoCentral's matchmaking compares players' usids.

#include <rex/ppc/hook.h>
#include <rex/types.h>

#include <cstring>
#include <string>
#include <vector>

#include "src/Game/song_id_list.h"
#include "src/sdk_compat/kernel.h"

extern "C" void __imp__RockCentral__SyncAvailableSongs(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__stlpmtx_std__make_pair_Symbol_String(PPCContext& ctx, uint8_t* base);
REX_EXTERN(RockCentral__GetIsDiskSong);
REX_EXTERN(String__reserve);

namespace {

// a std::vector<int>: its first element, the end of its last, the end of its room
constexpr uint32_t kVector_Begin = 0x0, kVector_End = 0x4, kVectorSize = 0xC;
// String: its characters
constexpr uint32_t kString_Str = 0x8;
// the stack SyncAvailableSongs is called with below its caller's: the linkage
// area, then the empty vector
constexpr uint32_t kEmptyFrame = 0x80, kEmptyVector = 0x60;

// SyncAvailableSongs' lists while it runs on this thread
struct Sync {
    uint32_t rock_central;
    uint32_t lists[2];  // the game's vectors: sids, usids
    int next = 0;       // the one make_pair is given next
};
thread_local Sync* t_sync = nullptr;

uint32_t Load32(uint8_t* base, uint32_t addr) {
    return *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr);
}

void Store32(uint8_t* base, uint32_t addr, uint32_t value) {
    *rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, addr) = value;
}

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

std::string SongIds(const PPCContext& ctx, uint8_t* base, uint32_t rock_central, uint32_t vector) {
    const uint32_t end = Load32(base, vector + kVector_End);
    std::vector<int32_t> ids;
    for (uint32_t at = Load32(base, vector + kVector_Begin); at != end; at += 4) {
        const uint32_t id = Load32(base, at);
        PPCContext call = CallContext(ctx, 0x100);
        call.r3.u64 = rock_central;
        call.r4.u64 = id;
        RockCentral__GetIsDiskSong(call, base);
        if (!(call.r3.u32 & 0xFF)) ids.push_back(int32_t(id));
    }
    return band3::JoinSongIds(ids);
}

}  // namespace

// RockCentral::SyncAvailableSongs(RockCentral*, const std::vector<LocalBandUser*>&
// users, const std::vector<int>& songs, const std::vector<int>& upgraded, Hmx::Object*)
extern "C" REX_FUNC(RockCentral__SyncAvailableSongs)
{
    Sync sync{ctx.r3.u32, {ctx.r5.u32, ctx.r6.u32}};
    const uint32_t sp = ctx.r1.u32;
    ctx.r1.u64 = sp - kEmptyFrame;
    Store32(base, ctx.r1.u32, sp);
    const uint32_t empty = ctx.r1.u32 + kEmptyVector;
    for (uint32_t at = 0; at < kVectorSize; at += 4) Store32(base, empty + at, 0);
    ctx.r5.u64 = empty;
    ctx.r6.u64 = empty;
    t_sync = &sync;
    __imp__RockCentral__SyncAvailableSongs(ctx, base);
    t_sync = nullptr;
    ctx.r1.u64 = sp;
}

// std::make_pair(std::pair<Symbol, String>* out, Symbol, String): the String is
// a copy of its own, which it destroys
extern "C" REX_FUNC(stlpmtx_std__make_pair_Symbol_String)
{
    if (t_sync && t_sync->next < 2) {
        const std::string ids =
            SongIds(ctx, base, t_sync->rock_central, t_sync->lists[t_sync->next++]);
        if (!ids.empty()) {
            const uint32_t string = ctx.r5.u32;
            PPCContext call = CallContext(ctx, 0x100);
            call.r3.u64 = string;
            call.r4.u64 = uint32_t(ids.size());
            String__reserve(call, base);  // room for a terminator too
            std::memcpy(rex::memory::GuestPtr<char*>(base, Load32(base, string + kString_Str)),
                        ids.c_str(), ids.size() + 1);
        }
    }
    __imp__stlpmtx_std__make_pair_Symbol_String(ctx, base);
}
