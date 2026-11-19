#include "deluxe_own_player.h"
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <atomic>
#include <mutex>
#include <set>
#include <string_view>
#include "src/Game/DataArray.h"
#include "src/Game/Symbol.h"
#include "src/Game/deluxe_own_player.h"

// A game that joined another's band crashed a few seconds after the host's
// game closed mid-song. That was Rock Band 3 Deluxe's script, not online play:
//
// - Deluxe's color_me_milo_lite (dx_track_texture_funcs.dta) runs
//   {set $player {$user get_player}} for each player as a song starts, which
//   leaves the global $player on the last one: in a game joined online, often
//   the host's.
// - Its note callbacks (dx_create_instrument_callback, dx_track_callbacks.dta)
//   read {{$player get_user} get_difficulty_sym} in their hit handler, and
//   {$player get_user} in its perfects task, where they mean their own
//   [player]. So each hit of a local player read the host's player.
// - A variable holding an object is a bare pointer. When the host goes, Quazal
//   ends the session and the game removes the host's players
//   (Band::RemoveUser), freeing them, on its own thread as it should. The local
//   player's next hit then ran {$player get_user} on the freed player: an
//   access violation in Hmx::Object::Release, or wherever the freed memory
//   led. A real console with RB3Enhanced crashes the same way.
//
// Deluxe fixed it on 2026-11-18 (8ff6040, "#1216 - judgments fixes"): those
// handlers read [player]. For a Deluxe from before that, this makes the same
// change in the parsed script, before the first callback is made: in the hit
// handler of a {new Object ...} from dx_track_callbacks.dta, $player becomes
// [player] (src/Game/deluxe_own_player.*). That one parsed command makes every
// callback, so it's changed once a run. A newer Deluxe has no $player there,
// and is left as it is.

REX_EXTERN(DataVariable);

namespace {

namespace own = band3::deluxe_own_player;

PPCContext CallContext(const PPCContext& ctx, uint32_t reserve) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - reserve;
    call.r13 = ctx.r13;
    return call;
}

// made the first time a command starting with a symbol runs; under g_mutex
// until g_ready, then only read
std::mutex g_mutex;
std::atomic<bool> g_ready{false};
uint32_t g_new_symbol = 0;
own::Names g_names;
// the {new Object ...} commands looked at: each once
std::set<uint32_t> g_seen;

void Prepare(PPCContext& ctx, uint8_t* base) {
    g_new_symbol = band3::Symbol(ctx, base, "new").value(base);
    g_names.hit = band3::Symbol(ctx, base, "hit").value(base);
    g_names.player = band3::Symbol(ctx, base, "player").value(base);
    PPCContext call = CallContext(ctx, 0x400);
    call.r3.u64 = g_names.player;
    DataVariable(call, base);
    g_names.player_var = call.r3.u32;
    g_ready = true;
}

std::string_view File(uint8_t* base, uint32_t command) {
    const auto* array = reinterpret_cast<const band3::DataArray*>(base + command);
    const uint32_t file = array->mFile;
    return file ? std::string_view(rex::memory::GuestPtr<const char*>(base, file)) : std::string_view();
}

}  // namespace

namespace band3::deluxe_own_player {

void BeforeCommand(PPCContext& ctx, uint8_t* base, uint32_t first_symbol, uint32_t command) {
    // every command starting with a symbol comes here: the symbol first
    if (g_ready && first_symbol != g_new_symbol) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_ready) Prepare(ctx, base);
    if (first_symbol != g_new_symbol || !g_names.player_var) return;
    const std::string_view file = File(base, command);
    if (!IsCallbackFile(file) || !g_seen.insert(command).second) return;

    const Result result = UseOwnPlayer(base, command, g_names);
    const auto* array = reinterpret_cast<const band3::DataArray*>(base + command);
    const int line = static_cast<short>(array->mLine);
    if (result.replaced) {
        REXLOG_INFO("Deluxe fix: {}:{}: the note callback's hit handler reads its own [player] "
                    "instead of the global $player ({} places), as Deluxe since 2026-11-18 does",
                    file, line, result.replaced);
    } else if (result.global_player && !result.own_player) {
        REXLOG_WARN("Deluxe fix: {}:{}: a hit handler reads the global $player but has no "
                    "[player] to read instead, so it's left as it is",
                    file, line);
    }
}

}  // namespace band3::deluxe_own_player
