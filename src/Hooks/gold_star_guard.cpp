#include "gold_star_guard.h"
#include <rex/logging/logger.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <cstring>
#include "src/Game/DataArray.h"
#include "src/Game/DataNode.h"
#include "src/Game/Symbol.h"
#include "src/settings.h"

// Rock Band 3 Deluxe makes the gold star flash again every song: the first
// time a song reaches five stars, dx_init_gold_flash (dx/game/dx_game_funcs.dta)
// runs {new Object gold_star_handler}, {new Group gold_star_flash.grp}, two
// Mats, a PropAnim and, for each star, two Meshes (one a generated quad), and
// adds them to the star display's groups; dx_game_reset_funcs.dta sets
// $dx_gold_flash_spawned, the flag that guards it, back to FALSE at every
// song. The star display is in the track panel, which stays loaded from song
// to song, so a new object of a name that's taken doesn't free the old one:
// the groups still hold it, and it stays for good. In a 40-song soak that was
// about 10 blocks of the main heap a song that never went away, splitting its
// free space (and pool nodes for their names and properties).
//
// So with fix_gold_star_leak on, a {dx_init_gold_flash} while the star
// display still has its gold_star_flash.grp does nothing but set the flag, as
// the first one left it. The handler's methods find the objects by name,
// which are the ones already there. A track panel loaded afresh has none, and
// the script makes them as it always has.

REX_EXTERN(DataReadString);
REX_EXTERN(DataNode__Evaluate);
REX_EXTERN(DataVariable);

namespace {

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

// made the first time a symbol is compared, on the game's thread
uint32_t g_init_symbol = 0;      // dx_init_gold_flash's string
uint32_t g_spawned_symbol = 0;   // dx_gold_flash_spawned's
// the star display's gold_star_flash.grp, or no object (Prepare's kCheck),
// read once: the array holding it
uint32_t g_check = 0;
bool g_ready = false;
bool g_logged = false;

void Prepare(PPCContext& ctx, uint8_t* base) {
    g_ready = true;
    g_init_symbol = band3::Symbol(ctx, base, "dx_init_gold_flash").value(base);
    g_spawned_symbol = band3::Symbol(ctx, base, "dx_gold_flash_spawned").value(base);
    // the script's own path to the star display (coop_track_panel is a panel,
    // not a dir, so find_obj can't walk it), and find's FALSE: no object
    // rather than a failure when it isn't there
    static constexpr char kCheck[] =
        "{{{coop_track_panel find scoreboard} find star_display} find gold_star_flash.grp FALSE}";
    const uint32_t text =
        rex::system::kernel_memory()->SystemHeapAlloc(sizeof(kCheck), 4);
    if (!text) return;
    std::memcpy(base + text, kCheck, sizeof(kCheck));
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = text;
    DataReadString(call, base);
    g_check = call.r3.u32;
    if (!g_check) REXLOG_WARN("fix_gold_star_leak: couldn't read its check, so it does nothing");
}

// whether the star display already has its gold star flash
bool FlashExists(PPCContext& ctx, uint8_t* base) {
    auto* array = reinterpret_cast<const band3::DataArray*>(base + g_check);
    if (static_cast<short>(array->mSize) < 1) return false;
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = array->mNodes;
    DataNode__Evaluate(call, base);
    auto* node = reinterpret_cast<const band3::DataNode*>(base + call.r3.u32);
    return node->type == band3::kDataObject && node->value != 0;
}

}  // namespace

namespace band3::gold_star_guard {

bool Skip(PPCContext& ctx, uint8_t* base, uint32_t first_symbol) {
    if (!REXCVAR_GET(fix_gold_star_leak)) return false;
    if (!g_ready) Prepare(ctx, base);
    if (first_symbol != g_init_symbol || !g_check) return false;
    if (!FlashExists(ctx, base)) return false;

    // $dx_gold_flash_spawned TRUE, as the script's last line sets it
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = g_spawned_symbol;
    DataVariable(call, base);
    if (const uint32_t var = call.r3.u32) {
        Store32(base, var, 1);
        Store32(base, var + 4, band3::kDataInt);
    }
    // the command's value, as a func's: an int 0
    Store32(base, ctx.r3.u32, 0);
    Store32(base, ctx.r3.u32 + 4, band3::kDataInt);
    if (!g_logged) {
        g_logged = true;
        REXLOG_INFO("fix_gold_star_leak: the star display has its gold star flash already, so "
                    "Deluxe's dx_init_gold_flash isn't run again (said once)");
    }
    return true;
}

}  // namespace band3::gold_star_guard
