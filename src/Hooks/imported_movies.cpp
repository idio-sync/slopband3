#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <random>
#include <string>
#include "generated/band3_init.h"
#include "src/Game/Symbol.h"
#include "src/Game/imported_movies_model.h"
#include "src/game_writes.h"
#include "src/settings.h"

// intro_movie / credits_movie: Rock Band 1 or 2's intro or end credits in place
// of the game's, src/Game/imported_movies_model.h. MoviePanel::PlayMovie opens
// videos/<mCurrentMovie>; for the one call, mCurrentMovie is the old game's file.

extern "C" void __imp__MoviePanel__PlayMovie(PPCContext& ctx, uint8_t* base);
REX_EXTERN(rb3_SetFilePointer);

namespace {

// MoviePanel: const char* mCurrentMovie, the file under videos/ (ChooseMovie's pick)
constexpr uint32_t kMoviePanel_CurrentMovie = 0x44;

// Movie::Impl::CheckOpen streams a movie by asking its File for a kernel handle
// (File::GetFileHandle, vtable slot 15) and opening Bink on it (BINKFILEHANDLE):
// an ArkFile gives its ARK part's handle, moved to the file's start. A loose
// file in the game folder is an AsyncFileWin, whose slot is the shared
// return_zero, so loose movies never opened. For that one call, an AsyncFileWin
// gives its own handle, moved to 0.
constexpr uint32_t kCheckOpen_GetFileHandleReturn = 0x827455F8;  // lr after its bctrl
constexpr uint32_t kAsyncFileWin_Vtable = 0x8208DE24;
constexpr uint32_t kAsyncFileWin_File = 0x3C;  // HANDLE, -1 until open

double Roll() {
    static std::mt19937 rng{std::random_device{}()};
    return std::uniform_real_distribution<double>(0.0, 1.0)(rng);
}

}  // namespace

// return_zero (li r3,0; blr), shared by many classes' virtuals; see above
extern "C" REX_FUNC(return_zero) {
    if (ctx.lr == kCheckOpen_GetFileHandleReturn && ctx.r3.u32 && ctx.r4.u32 &&
        REX_LOAD_U32(ctx.r3.u32) == kAsyncFileWin_Vtable) {
        const uint32_t handle = REX_LOAD_U32(ctx.r3.u32 + kAsyncFileWin_File);
        if (handle != 0 && handle != 0xFFFFFFFF) {
            // SetFilePointer(handle, 0, &high, FILE_BEGIN), as CDReadExternal moves an ARK part's
            PPCContext call{};
            call.r1.u64 = ctx.r1.u32 - 0x200;
            call.r13 = ctx.r13;
            const uint32_t high = call.r1.u32 + 0x80;
            REX_STORE_U32(high, 0);
            call.r3.u64 = handle;
            call.r4.u64 = 0;
            call.r5.u64 = high;
            call.r6.u64 = 0;
            rb3_SetFilePointer(call, base);
            REX_STORE_U32(ctx.r4.u32, handle);
            ctx.r3.u64 = 1;
            return;
        }
    }
    ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(MoviePanel__PlayMovie) {
    using namespace band3::imported_movies;
    const uint32_t panel = ctx.r3.u32;
    auto* current = rex::memory::GuestPtr<rex::BE<uint32_t>*>(base, panel + kMoviePanel_CurrentMovie);
    const uint32_t file_addr = *current;
    if (!panel || !file_addr) {
        __imp__MoviePanel__PlayMovie(ctx, base);
        return;
    }
    const std::string file(reinterpret_cast<const char*>(base + file_addr));
    const Slot slot = SlotOf(file);
    std::string pick;
    if (slot != Slot::kNone) {
        const std::string choice =
            slot == Slot::kIntro ? REXCVAR_GET(intro_movie) : REXCVAR_GET(credits_movie);
        pick = Pick(slot, choice,
                    [](std::string_view f) {
                        return band3::GameFileExists("videos/" + std::string(f));
                    },
                    Roll());
    }
    const uint32_t swap = pick.empty() ? 0 : band3::Symbol(ctx, base, pick.c_str()).value(base);
    if (!swap) {
        __imp__MoviePanel__PlayMovie(ctx, base);
        return;
    }
    REXLOG_INFO("Movie: videos/{} in place of videos/{}", pick, file);
    *current = swap;
    __imp__MoviePanel__PlayMovie(ctx, base);
    *current = file_addr;
}
