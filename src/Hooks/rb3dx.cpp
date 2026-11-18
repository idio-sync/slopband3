#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <cstdint>
#include "generated/band3_init.h"

// Rock Band 3 Deluxe. Its code caves are declared in band3_rb3dx.toml; this
// covers what a config row can't.
//
// Deluxe's main calls App::RunWithoutDebugging with `bcl 20,lt` (branch
// always and link) where TU5 has a plain call. The recompiler doesn't
// implement bcl and generates a throw there, so the game ends as soon as
// App's constructor finishes loading. band3 is recompiled from Deluxe's xex,
// so the recompiled main throws whichever xex is loaded. main runs here for
// Deluxe's instruction and for TU5's, a plain call to App::Run, which Deluxe
// skips (both xexes' App::Run and App::RunWithoutDebugging are the same
// bytes); the recompiled main runs only for an instruction that's neither.

extern "C" void __imp__rb3_main(PPCContext& ctx, uint8_t* base);
REX_EXTERN(App___ct);
REX_EXTERN(App__RunWithoutDebugging);
REX_EXTERN(App_dt);

namespace band3 {
void InstallPlainHvKeys(uint8_t* base);  // crypto.cpp
}

namespace {

constexpr uint32_t kMainRunCall = 0x82272E90;
// bcl 20,lt,0x82270080
constexpr uint32_t kDeluxeRunCall = 0x4280D1F1;
// bl 0x822703D0 (App::Run)
constexpr uint32_t kTu5RunCall = 0x4BFFD541;
// main's frame, with the App at r31+80 (r31 is the new r1)
constexpr uint32_t kMainFrame = 112;
constexpr uint32_t kMainApp = 80;

}  // namespace

extern "C" REX_FUNC(rb3_main) {
    const uint32_t run_call = REX_LOAD_U32(kMainRunCall);
    if (run_call != kDeluxeRunCall && run_call != kTu5RunCall) {
        __imp__rb3_main(ctx, base);
        return;
    }
    static bool logged = false;
    if (!logged) {
        logged = true;
        REXLOG_INFO("rb3dx: running main with Deluxe's call to App::RunWithoutDebugging "
                    "(the xex holds {})",
                    run_call == kDeluxeRunCall ? "Deluxe's bcl" : "TU5's call to App::Run");
    }
    if (run_call == kTu5RunCall) band3::InstallPlainHvKeys(base);

    const uint32_t caller_sp = ctx.r1.u32;
    const uint64_t caller_r31 = ctx.r31.u64;
    const uint32_t sp = caller_sp - kMainFrame;
    REX_STORE_U32(sp, caller_sp);  // back chain, as stwu leaves it
    ctx.r1.u64 = sp;
    ctx.r31.u64 = sp;
    const uint32_t app = sp + kMainApp;

    // App app(argc, argv);
    ctx.r5.u64 = ctx.r4.u64;
    ctx.r4.u64 = ctx.r3.u64;
    ctx.r3.u64 = app;
    ctx.lr = 0x82272E8C;
    App___ct(ctx, base);

    // app.RunWithoutDebugging();
    ctx.r3.u64 = app;
    ctx.lr = 0x82272E94;
    App__RunWithoutDebugging(ctx, base);

    // ~App()
    ctx.r3.u64 = app;
    ctx.lr = 0x82272E9C;
    App_dt(ctx, base);

    ctx.r3.u64 = 0;
    ctx.r1.u64 = caller_sp;
    ctx.r31.u64 = caller_r31;
}
