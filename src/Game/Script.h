#pragma once
#include <cstdint>
#include <string>

struct PPCContext;

namespace band3 {

// Runs DTA through RockCentralGateway::ExecuteConfig, as RB3Enhanced does
// (its ExecuteDTA), e.g. "{do {push_back {find $syscfg modifiers modifiers} (mod_x)}}".
// Calls the game, so it runs on the game thread only, from a hook.
void RunScript(PPCContext& ctx, uint8_t* base, const std::string& script);

// RunScript with no $this, so names are found in the main ObjectDir (where
// main_hub_panel and the screens are), then puts $this back
void RunScriptInMainDir(PPCContext& ctx, uint8_t* base, const std::string& script);

// RunScript with $this the Hmx::Object at `object` (names are found in its
// directory, as in its own handlers), then puts $this back
void RunScriptWithThis(PPCContext& ctx, uint8_t* base, uint32_t object, const std::string& script);

}
