#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/DataArray.h"
#include "src/Game/Script.h"
#include "src/Game/Symbol.h"
#include "src/Game/party_mode.h"
#include "src/Hooks/head_to_head.h"
#include "src/Hooks/quit_button.h"
#include "src/Test/game_state.h"
#include "src/settings.h"

// A Quit button on the main menu, under its bottom button (Play a Show on
// Rock Band 3 Deluxe, Music Store on the game as it shipped), with a screen
// that asks before quitting. Deluxe makes the same button for band3 when its
// scripts see MHX_PC, which band3 defines (config.cpp): recomp_extra_button
// and confirm_exit_game_screen, ui/main/main_hub.dta and
// dx/ui/dx_ui_screens.dta in its repo, since its 2026-03-05 commits. Older
// Deluxe builds and the game as it shipped have neither, so this makes them
// the same way under the same names; where Deluxe has made them, it keeps its
// own. The confirm screen's Quit calls {exit}, which band3 answers by closing
// the game (DTAFunctions.cpp).
//
// The scripts run as RockCentralGateway::ExecuteConfig parses them, without
// the game's DTA macros, so SELECT_MSG, kCopyShallow and the rest are spelled
// out. rb3-xenon, src/band3/meta_band/MainHubPanel.cpp for the panel.
//
// The play menu's Head to Head button rides the same three hooks
// (src/Hooks/head_to_head.cpp), as does party mode (src/Game/party_mode.h),
// which hides the top menu's buttons its list names: disabled, so the menu's
// up and down pass over them and they can't be picked, and hidden.

extern "C" void __imp__MainHubPanel__Enter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MainHubPanel__UpdateStateView(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MainHubPanel__Handle_82622F20(PPCContext& ctx, uint8_t* base);
REX_EXTERN(DataVariable);

namespace {

// MainHubPanel::MainHubState
constexpr uint32_t kMainHubState_Main = 1;
// Hmx::Object::mName
constexpr uint32_t kObject_Name = 0x18;

// the confirm screen, on the welcome hint's panel (its two buttons and text),
// in the main ObjectDir. B goes back (kAction_Cancel is 2).
constexpr const char* kConfirmScreen = R"({if {! {exists confirm_exit_game_screen}}
   {new UIPanel band3_quit_panel
      (file "ui/hints/hint_rb3_welcome.milo")
      (focus "customize.btn")
      (enter
         {$this set_focus customize.btn}
         {description.lbl set edit_text "Are you sure you want to quit Rock Band 3?"}
         {customize.btn set edit_text "Quit"}
         {continue.btn set edit_text "Keep Rockin'"})
      (component_select ($component $user)
         {switch $component
            (customize.btn {exit})
            (continue.btn {ui pop_screen})
            kDataUnhandled})
      (button_down ($user $raw_button $action $pad_num)
         {if_else {== $action 2}
            {do {ui pop_screen} 1}
            kDataUnhandled}))
   {new BandScreen confirm_exit_game_screen
      (panels band3_quit_panel)
      (focus band3_quit_panel)}})";

// the button, a copy of mb_musicstore.btn 43 units below it in a copy of its
// group, as Deluxe's recomp_extra_button makes it; shown on the top menu only
constexpr const char* kButton = R"({with main_hub_panel
   {if {&& {! {exists mb_exit.btn}} {exists mb_musicstore.btn}}
      {new BandButton mb_exit.btn}
      {mb_exit.btn copy mb_musicstore.btn 1}
      {new Group mb_exit.grp}
      {mb_exit.grp copy mb_musicstore.grp 1}
      {mb_exit.grp add_object mb_exit.btn}
      {mb_exit.btn set_trans_parent mb_exit.grp}
      {mb_exit.grp remove_object mb_musicstore.btn}
      {mb_exit.btn set_local_pos_index 2 -43}
      {mb_exit.btn set edit_text "Quit"}
      {mb_musicstore.btn set nav_down mb_exit.btn}
      {menu_buttons.grp add_object mb_exit.grp}}
   {if {exists mb_exit.btn}
      {mb_exit.btn set_showing {== {$this get_state} 1}}}})";

void RunInMainDir(PPCContext& ctx, uint8_t* base, const char* script) {
    band3::RunScriptInMainDir(ctx, base, script);
}

const char* GuestString(uint8_t* base, uint32_t addr) {
    return addr ? reinterpret_cast<const char*>(REX_RAW_ADDR(addr)) : nullptr;
}

// the component's name when msg is (component_select <component> <user>),
// else null
const char* SelectedComponent(uint8_t* base, uint32_t msg) {
    auto* array = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(msg));
    if (static_cast<short>(array->mSize) < 3) return nullptr;
    auto* nodes = reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(array->mNodes));
    if (nodes[1].type != band3::kDataSymbol || nodes[2].type != band3::kDataObject) return nullptr;
    const char* type = GuestString(base, nodes[1].value);
    if (!type || std::strcmp(type, "component_select") != 0) return nullptr;
    const uint32_t component = nodes[2].value;
    return component ? GuestString(base, REX_LOAD_U32(component + kObject_Name)) : nullptr;
}

// Rock Band 3 Deluxe, by the variable its dx_ui_init.dta sets to the platform
// as the game starts (a symbol: platform_xbox_rb3e and the like); the game as
// it shipped has none. Asked only with party mode hiding something, after the
// game has started.
bool IsDeluxe(PPCContext& ctx, uint8_t* base) {
    static int deluxe = -1;
    if (deluxe < 0) {
        const band3::Symbol name(ctx, base, "dx_detected_platform");
        PPCContext call{};
        call.r1.u64 = ctx.r1.u32 - 0x100;
        call.r13 = ctx.r13;
        call.r3.u64 = name.value(base);
        DataVariable(call, base);
        const uint32_t node = call.r3.u32;
        deluxe = node && REX_LOAD_U32(node + 4) == band3::kDataSymbol ? 1 : 0;
        REXLOG_INFO("Party mode: the main menu is {}", deluxe ? "Rock Band 3 Deluxe's" : "the game's");
    }
    return deluxe == 1;
}

// party mode's buttons have been hidden, and may need showing again (game thread)
bool g_party_applied = false;

// the top menu's buttons party mode hides now; none while it's off, without
// asking the game anything
std::vector<std::string_view> PartyHiddenButtons(PPCContext& ctx, uint8_t* base) {
    const band3::party::Hidden hidden(REXCVAR_GET(party_mode), REXCVAR_GET(party_hidden_items));
    if (!hidden.Any()) return {};
    return band3::party::HiddenMainButtons(hidden, IsDeluxe(ctx, base));
}

// Hides them, and shows again those it hid that aren't hidden any more; with
// party mode never having hidden one, runs nothing. `top_menu`: the menu is
// on its top level, where showing them again is done.
void ApplyParty(PPCContext& ctx, uint8_t* base, const std::vector<std::string_view>& buttons, bool top_menu) {
    if (buttons.empty() && !g_party_applied) return;
    band3::RunScriptInMainDir(ctx, base, "{with main_hub_panel " + band3::party::MainMenuScript(buttons) + "}");
    if (!buttons.empty() && !g_party_applied) {
        REXLOG_INFO("Party mode: {} main menu button(s) hidden", buttons.size());
    }
    g_party_applied = !buttons.empty() || (g_party_applied && !top_menu);
}

bool Contains(const std::vector<std::string_view>& buttons, std::string_view button) {
    return std::find(buttons.begin(), buttons.end(), button) != buttons.end();
}

// BandUI's current screen, for RunFrame (keyboard_search.cpp has the same)
constexpr uint32_t kTheBandUI = 0x82DFD2B0;       // BandUI object
constexpr uint32_t kBandUI_CurrentScreen = 0x2C;  // UIScreen*
constexpr uint32_t kUIScreen_Name = 0x18;         // Symbol (char*)

bool MainMenuShowing(uint8_t* base) {
    const uint32_t screen = REX_LOAD_U32(kTheBandUI + kBandUI_CurrentScreen);
    const char* name = screen ? GuestString(base, REX_LOAD_U32(screen + kUIScreen_Name)) : nullptr;
    return name && std::strcmp(name, "main_hub_screen") == 0;
}

}  // namespace

namespace band3::quit_button {

void RunFrame(PPCContext& ctx, uint8_t* base) {
    // the settings as last seen; the first frame only takes them in, as the
    // menu's Enter applies them when it first shows
    static bool seen = false;
    static bool last_on = false;
    static std::string last_items;
    const bool on = REXCVAR_GET(party_mode);
    const std::string& items = REXCVAR_GET(party_hidden_items);
    if (seen && on == last_on && items == last_items) return;
    const bool first = !seen;
    seen = true;
    last_on = on;
    last_items = items;
    if (first || !MainMenuShowing(base)) return;
    // top_menu false: on a submenu the buttons shown again come back with the
    // panel's next UpdateStateView to its top level (MainMenuScript shows them
    // only there)
    ApplyParty(ctx, base, PartyHiddenButtons(ctx, base), false);
    REXLOG_INFO("Party mode: changed while the main menu shows; its buttons follow");
}

}  // namespace band3::quit_button

// MainHubPanel::Enter(MainHubPanel*)
extern "C" REX_FUNC(MainHubPanel__Enter) {
    __imp__MainHubPanel__Enter(ctx, base);

    static bool made_screen = false;
    if (!made_screen) {
        made_screen = true;
        RunInMainDir(ctx, base, kConfirmScreen);
    }
    RunInMainDir(ctx, base, kButton);
    band3::head_to_head::OnMainHubEnter(ctx, base);
    ApplyParty(ctx, base, PartyHiddenButtons(ctx, base), false);
}

// MainHubPanel::UpdateStateView(this, MainHubState new, MainHubState old,
// MainHubOverride new, MainHubOverride old): Quit shows on the top menu only,
// as Deluxe's poll has it, since the submenus' buttons take its place
extern "C" REX_FUNC(MainHubPanel__UpdateStateView) {
    const uint32_t state = ctx.r4.u32;
    PPCContext after = ctx;
    __imp__MainHubPanel__UpdateStateView(ctx, base);
    // and not while party mode hides it
    const std::vector<std::string_view> party = PartyHiddenButtons(after, base);
    RunInMainDir(after, base,
                 state == kMainHubState_Main && !Contains(party, "mb_exit.btn")
                     ? "{with main_hub_panel {if {exists mb_exit.btn} {mb_exit.btn set_showing 1}}}"
                     : "{with main_hub_panel {if {exists mb_exit.btn} {mb_exit.btn set_showing 0}}}");
    band3::head_to_head::OnMainHubState(after, base, state);
    ApplyParty(after, base, party, state == kMainHubState_Main);
}

// DataNode MainHubPanel::Handle(this, DataArray* msg, bool warn): r3 is the
// DataNode it returns, r4 this, r5 msg. Selecting Quit opens the confirm
// screen, and Head to Head its mode screen (head_to_head.cpp); the panel's
// own scripts don't know the buttons.
extern "C" REX_FUNC(MainHubPanel__Handle_82622F20) {
    const uint32_t ret = ctx.r3.u32;
    const uint32_t msg = ctx.r5.u32;
    const char* component = msg ? SelectedComponent(base, msg) : nullptr;
    if (component && Contains(PartyHiddenButtons(ctx, base), component)) {
        // disabled, so it shouldn't come to this: nothing happens
        REXLOG_INFO("Main menu: {} selected while party mode hides it; ignored", component);
    } else if (component && std::strcmp(component, "mb_exit.btn") == 0) {
        REXLOG_INFO("Main menu: Quit selected; asking to confirm");
        RunInMainDir(ctx, base, "{ui push_screen confirm_exit_game_screen}");
    } else if (!component || !band3::head_to_head::OnMainHubSelect(ctx, base, component)) {
        __imp__MainHubPanel__Handle_82622F20(ctx, base);
        return;
    }

    REX_STORE_U32(ret, 1);
    REX_STORE_U32(ret + 4, band3::kDataInt);
    ctx.r3.u64 = ret;
}
