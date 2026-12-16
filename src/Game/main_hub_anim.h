#pragma once
#include <string>
#include <string_view>

// Transition animations for buttons band3 adds to the main menu
// (ui/main/main_hub.milo): mb_exit.btn (Quit, src/Hooks/quit_button.cpp) and
// pn_h2h.btn (Head to Head, src/Hooks/head_to_head.cpp).
//
// The game's own main menu buttons never toggle `showing` between menu levels:
// each state change in ui/main/main_hub.dta triggers a UITrigger that plays a
// baked PropAnim (01_*.anim, 80 frames at k30_fps_ui) keying every BandButton
// individually by name:
// - appearing: tilted -90 deg around X and faded out, then swinging downward
//   with a damped pendulum bounce while fading alpha to 1, staggered by 5-6
//   frames per row down the menu
// - leaving: alpha fades 1 -> 0 over frames 0..5 with flat rotation
// - inactive states: alpha held at 0
//
// RndPropAnim exposes has_keys, add_keys, and set_key_val to DTA scripts, so
// each added button gets matching alpha (kPropFloat = 0) and rotation
// (kPropQuat = 4) tracks injected into all 15 01_*.anim objects at runtime
// before MainHubPanel::UpdateStateView fires the state's trigger. Position is
// deliberately left unkeyed so buttons stay where they were placed and party
// mode's group Z-offsets (src/Game/party_mode.h) still work.

namespace band3::main_hub_anim {

// DTA script (run inside `{with main_hub_panel ...}` or self-contained with
// `{with main_hub_panel ...}`) that attaches mb_exit.btn's alpha and rotation
// tracks to all 15 01_*.anim PropAnims. Idempotent: checks has_keys first so
// re-running on the same loaded panel is a no-op, while a freshly reloaded
// main_hub.milo gets the tracks again.
std::string ExitButtonScript();

// Same for pn_h2h.btn (Play Now's Head to Head button), its swing in `delay`
// frames later than one row under Tour (5 more under Deluxe's Brutal Mode).
std::string HeadToHeadScript(float delay = 0.0f);

}  // namespace band3::main_hub_anim
