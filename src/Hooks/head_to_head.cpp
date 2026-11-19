#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include "generated/band3_init.h"
#include "src/Game/Script.h"
#include "src/Hooks/duplicate_parts.h"
#include "src/Hooks/head_to_head.h"
#include "src/Test/game_state.h"
#include "src/settings.h"

// Head to Head (head_to_head): Rock Band 1's Score Duel and Tug of War, two
// players on one part playing against each other. Design:
// docs/superpowers/specs/2026-11-18-head-to-head-design.md.
//
// Each is a game mode of its own, h2h_duel and h2h_tow, with qp_coop as its
// parent: GameMode::InMode("qp_coop") counts a mode's parents (rb3-xenon's
// src/band3/game/GameMode.cpp), so everything that asks for Quickplay that way
// (shared parts' lobby rules, the song select, Deluxe's scripts) takes them as
// Quickplay, while band3 can tell them apart by name. GameMode::SetMode builds
// a mode from SystemConfig("modes"): the mode's own tags, then each parent's,
// then defaults'. The modes are added to that list at boot.
//
// Getting in: a Head to Head button in the play menu (Play Now's choices,
// under Quickplay and Tour) opens a screen with Score Duel and Tug of War;
// picking one sets the mode and goes to the song select as Quickplay's Choose
// Songs does. Leaving needs nothing: the main menu's enter script sets the mode
// back to init, so every way back to the menus leaves head to head, as it
// leaves Quickplay.

extern "C" void __imp__GameModeInit(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GameMode__SetMode(PPCContext& ctx, uint8_t* base);

namespace {

constexpr uint32_t kTheGameMode = 0x82E02530;  // GameMode*
// GameMode: mMode (Symbol) +28
constexpr uint32_t kGameModeMode = 28;

// MainHubPanel::MainHubState
constexpr uint32_t kMainHubState_PlayNow = 2;

// the locale token for the dialog that turns head to head away online
constexpr std::string_view kOnlineToken = "band3_head_to_head_online";
constexpr const char* kOnlineText =
    "Head to Head is for players at this PC. Play it while the band isn't online.";

uint8_t* GuestBase() { return rex::system::kernel_memory()->virtual_membase(); }

// the current mode's name, or "" before GameModeInit
const char* CurrentModeName(uint8_t* base) {
    const uint32_t mode = REX_LOAD_U32(kTheGameMode);
    if (!mode) return "";
    const uint32_t name = REX_LOAD_U32(mode + kGameModeMode);
    return name ? rex::memory::GuestPtr<const char*>(base, name) : "";
}

// The two modes, after the game's own in config/modes.dta: qp_coop's, with
// nothing saved to leaderboards or career goals (update_leaderboards, as
// Deluxe's audition mode has it, with insta_rank), and no practising or
// training from the song select (library_trainers_allowed), which would leave
// the mode: qp_practice's way back is MusicLibrary::OnEnter setting qp_coop.
// RunScript has no macros, so FALSE is 0.
constexpr const char* kModes = R"({do
   {push_back {find $syscfg modes}
      (h2h_duel
         (parent_mode qp_coop)
         (update_leaderboards 0)
         (insta_rank 0)
         (library_trainers_allowed 0))}
   {push_back {find $syscfg modes}
      (h2h_tow
         (parent_mode qp_coop)
         (update_leaderboards 0)
         (insta_rank 0)
         (library_trainers_allowed 0))}})";

std::atomic<bool> g_modes_added{false};

// The mode screen, on the welcome hint's panel (its text and two buttons), in
// the main ObjectDir, as Quit's confirm screen is (quit_button.cpp). Picking a
// mode does what Quickplay's Choose Songs does once the band is ready
// (main_hub.dta's advance, kNetUI_WaitingChooseSong), with the mode set
// instead of qp_coop, and from a pushed screen: pop_screen with the screen to
// go to, as main_hub.dta's dialogs leave for the character creator. Without
// advance's abstract_wipe, which before pop_screen left the UI in a transition
// that never ended. B goes back (kAction_Cancel is 2).
constexpr const char* kModeScreen = R"({if {! {exists head_to_head_screen}}
   {new UIPanel band3_h2h_panel
      (file "ui/hints/hint_rb3_welcome.milo")
      (focus "customize.btn")
      (enter
         {$this set_focus customize.btn}
         {description.lbl set edit_text "Head to Head: two players on the same part, playing against each other. In a Score Duel both play the whole song. In a Tug of War they take turns."}
         {customize.btn set edit_text "Score Duel"}
         {continue.btn set edit_text "Tug of War"})
      (component_select ($component $user)
         {switch $component
            (customize.btn
               {profile_mgr set_primary_profile_by_user $user}
               {gamemode set_mode h2h_duel}
               {ui pop_screen song_select_enter_screen})
            (continue.btn
               {profile_mgr set_primary_profile_by_user $user}
               {gamemode set_mode h2h_tow}
               {ui pop_screen song_select_enter_screen})
            kDataUnhandled})
      (button_down ($user $raw_button $action $pad_num)
         {if_else {== $action 2}
            {do {ui pop_screen} 1}
            kDataUnhandled}))
   {new BandScreen head_to_head_screen
      (panels band3_h2h_panel)
      (focus band3_h2h_panel)}})";

// The button: a copy of pn_tour.btn (Tour) a step below it in playnow.grp,
// the step being Quickplay's to Tour's in main_hub.milo (which Deluxe uses
// as shipped): Quickplay is at (75.70, 50.40), Tour at (77.03, 27.13). Tour
// stays where it is: the menu's animations (main_to_playnow.trg and the rest)
// put it back wherever it's moved, so Head to Head goes under it. Those
// animations also fade Play Now's buttons in and out (alpha), and the copy
// would keep Tour's 0 from the top menu, so it's made opaque; it shows and
// hides at once instead of fading. Made hidden; kShow and kHide follow the
// setting and the menu's state.
constexpr const char* kButton = R"({with main_hub_panel
   {if {&& {! {exists pn_h2h.btn}} {exists pn_tour.btn} {exists playnow.grp}}
      {new BandButton pn_h2h.btn}
      {pn_h2h.btn copy pn_tour.btn 1}
      {playnow.grp add_object pn_h2h.btn}
      {pn_h2h.btn set_trans_parent playnow.grp}
      {pn_h2h.btn set_local_pos_index 0 78.3547}
      {pn_h2h.btn set_local_pos_index 2 3.854}
      {pn_h2h.btn set edit_text "Head to Head"}
      {pn_h2h.btn set alpha 1}
      {pn_h2h.btn set_showing 0}}})";

// in the play menu with the setting on: shown, and down from Tour
constexpr const char* kShow = R"({with main_hub_panel
   {if {exists pn_h2h.btn}
      {pn_h2h.btn set_showing 1}
      {pn_tour.btn set nav_down pn_h2h.btn}}})";

// elsewhere, or with the setting off: hidden, and Tour the bottom again
constexpr const char* kHide = R"({with main_hub_panel
   {if {exists pn_h2h.btn}
      {pn_h2h.btn set_showing 0}
      {pn_tour.btn set nav_down ""}}})";

void ShowButton(PPCContext& ctx, uint8_t* base, uint32_t state) {
    const bool show = REXCVAR_GET(head_to_head) && state == kMainHubState_PlayNow;
    band3::RunScriptInMainDir(ctx, base, show ? kShow : kHide);
}

// the state MainHubPanel is in (MainHubPanel::GetState, from script)
uint32_t g_hub_state = 0;

}  // namespace

band3::head_to_head::Kind band3::head_to_head::Mode() {
    return KindOfMode(CurrentModeName(GuestBase()));
}

// GameModeInit(): makes TheGameMode (in mode init) once the system config is
// read; the head-to-head modes go on the end of its modes list then, before
// anything can ask for them
extern "C" REX_FUNC(GameModeInit) {
    __imp__GameModeInit(ctx, base);
    band3::RunScript(ctx, base, kModes);
    g_modes_added = true;
    REXLOG_INFO("Head to Head: added the game modes {} and {}", band3::head_to_head::kDuelMode,
                band3::head_to_head::kTugMode);
}

// GameMode::SetMode(GameMode*, Symbol): the test harness's `mode`, and the log
// says when head to head starts and ends
extern "C" REX_FUNC(GameMode__SetMode) {
    const uint32_t self = ctx.r3.u32;
    const auto before = band3::head_to_head::Mode();
    __imp__GameMode__SetMode(ctx, base);
    const uint32_t name = self ? REX_LOAD_U32(self + kGameModeMode) : 0;
    const std::string mode = name ? rex::memory::GuestPtr<const char*>(base, name) : "";
    band3::test::GameState::Get().SetGameMode(mode);
    const auto after = band3::head_to_head::KindOfMode(mode);
    if (after != before) {
        if (after != band3::head_to_head::Kind::kNone) {
            REXLOG_INFO("Head to Head: game mode {}", mode);
        } else {
            REXLOG_INFO("Head to Head: left for game mode {}", mode);
        }
    }
}

void band3::head_to_head::OnMainHubEnter(PPCContext& ctx, uint8_t* base) {
    static bool made_screen = false;
    if (!made_screen) {
        made_screen = true;
        RunScriptInMainDir(ctx, base, kModeScreen);
    }
    RunScriptInMainDir(ctx, base, kButton);
    ShowButton(ctx, base, g_hub_state);
}

void band3::head_to_head::OnMainHubState(PPCContext& ctx, uint8_t* base, uint32_t state) {
    g_hub_state = state;
    ShowButton(ctx, base, state);
}

bool band3::head_to_head::OnMainHubSelect(PPCContext& ctx, uint8_t* base, const char* component) {
    if (std::strcmp(component, "pn_h2h.btn") != 0) return false;
    if (!REXCVAR_GET(head_to_head) || !g_modes_added) {
        REXLOG_WARN("Head to Head: selected while {}", g_modes_added ? "off" : "its modes are missing");
        return true;
    }
    if (duplicate_parts::BandOnline()) {
        REXLOG_INFO("Head to Head: not while the band is online");
        RunScriptInMainDir(ctx, base, "{push_basic_confirm_dialog " + std::string(kOnlineToken) + "}");
        return true;
    }
    REXLOG_INFO("Head to Head: choosing a mode");
    RunScriptInMainDir(ctx, base, "{ui push_screen head_to_head_screen}");
    return true;
}

const char* band3::head_to_head::FallbackName(std::string_view token) {
    return token == kOnlineToken ? kOnlineText : nullptr;
}
