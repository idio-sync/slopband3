#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/DataNode.h"
#include "src/Game/Script.h"
#include "src/Game/Symbol.h"
#include "src/Game/guest_layout.h"
#include "src/Game/main_hub_anim.h"
#include "src/Game/party_mode.h"
#include "src/Hooks/blitz.h"
#include "src/Hooks/duplicate_parts.h"
#include "src/Hooks/harmony_fallback.h"
#include "src/Hooks/head_to_head.h"
#include "src/Hooks/head_to_head_gauge.h"
#include "src/Hooks/head_to_head_tug.h"
#include "src/Hooks/song_pause.h"
#include "src/Hooks/two_lanes.h"
#include "src/Party/party_band.h"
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

namespace tug = band3::head_to_head::tug;

extern "C" void __imp__GameModeInit(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__GameMode__SetMode(PPCContext& ctx, uint8_t* base);

namespace {

constexpr uint32_t kTheGameMode = 0x82E02530;  // GameMode*
// GameMode: mMode (Symbol) +28
constexpr uint32_t kGameModeMode = 28;

// MainHubPanel::MainHubState
constexpr uint32_t kMainHubState_PlayNow = 2;

// the locale token whose text is its one argument, for labels band3 writes
// (Locale::Localize's fallback, FallbackName)
constexpr std::string_view kTextToken = "band3_h2h_text";
constexpr const char* kTextFormat = "%s";
// and one whose text is its two arguments on two lines
constexpr std::string_view kLinesToken = "band3_h2h_lines";
constexpr const char* kLinesFormat = "%s\n%s";

// the locale token for the dialog that turns head to head away online
constexpr std::string_view kOnlineToken = "band3_head_to_head_online";
constexpr const char* kOnlineText =
    "Head to Head is for players at this PC. Play it while the band isn't online.";

uint8_t* GuestBase() { return band3::sdk::Membase(); }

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
// Two players (max_players and min_players: the game's code doesn't hold a
// band to them, the lobby hooks below do, but lose.dta's quit dialog reads
// min_players). No band meter: the track panel doesn't show the crowd meter
// (TrackPanelDir::ConfigureCrowdMeter) or update it, as in practice mode.
// RunScript has no macros, so FALSE is 0.
constexpr const char* kModes = R"({do
   {push_back {find $syscfg modes}
      (h2h_duel
         (parent_mode qp_coop)
         (update_leaderboards 0)
         (insta_rank 0)
         (library_trainers_allowed 0)
         (max_players 2)
         (min_players 2)
         (show_crowd_meter 0)
         (update_crowd_meter 0))}
   {push_back {find $syscfg modes}
      (h2h_tow
         (parent_mode qp_coop)
         (update_leaderboards 0)
         (insta_rank 0)
         (library_trainers_allowed 0)
         (max_players 2)
         (min_players 2)
         (show_crowd_meter 0)
         (update_crowd_meter 0))}})";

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

// The button: a copy of pn_tour.btn (Tour) a step below the last of Play
// Now's buttons in playnow.grp, the step being Quickplay's to Tour's in the
// game's main_hub.milo: Quickplay is at (75.70, 50.40), Tour at (77.03,
// 27.13). Tour stays where it is: the menu's animations (main_to_playnow.trg
// and the rest) put it back wherever it's moved, so Head to Head goes under
// it. Rock Band 3 Deluxe r1799 on ships its own main_hub.milo with Brutal Mode
// (pn_brutalmode.btn, never moved) at (77.03, 3.854), a step below Tour, so
// there Head to Head goes a step below Brutal Mode, which is then the button
// above it ($band3_h2h_above). Made only once the setting is on (with it off
// the menu is the game's own), starting at alpha 0 and showing 1 so the
// PropAnim tracks injected by main_hub_anim::HeadToHeadScript() swing it in
// and fade it out alongside the others. kEnable / kHide toggle `showing` and
// the button above's nav_down only when the setting or party mode turns the
// button on or off. $band3_h2h_tour_down says that nav_down points at the
// button, its own (a button below, or none) kept in $band3_h2h_tour_down_was;
// a fresh button is in a fresh menu, so neither.
constexpr const char* kButton = R"({with main_hub_panel
   {if {&& {! {exists pn_h2h.btn}} {exists pn_tour.btn} {exists playnow.grp}}
      {new BandButton pn_h2h.btn}
      {pn_h2h.btn copy pn_tour.btn 1}
      {playnow.grp add_object pn_h2h.btn}
      {pn_h2h.btn set_trans_parent playnow.grp}
      {if_else {exists pn_brutalmode.btn}
         {do
            {pn_h2h.btn set_local_pos_index 0 77.029}
            {pn_h2h.btn set_local_pos_index 2 -19.416}}
         {do
            {pn_h2h.btn set_local_pos_index 0 78.3547}
            {pn_h2h.btn set_local_pos_index 2 3.854}}}
      {pn_h2h.btn set edit_text "Head to Head"}
      {pn_h2h.btn set alpha 0}
      {pn_h2h.btn set_showing 1}
      {set $band3_h2h_tour_down 0}}})";

// with the setting on (and not hidden by party mode): showing stays 1 so the
// menu's PropAnims drive alpha and rotation, and the button above's nav_down
// reaches it
constexpr const char* kEnable = R"({with main_hub_panel
   {if {exists pn_h2h.btn}
      {pn_h2h.btn set_showing 1}
      {if {! $band3_h2h_tour_down}
         {set $band3_h2h_above {if_else {exists pn_brutalmode.btn} pn_brutalmode.btn pn_tour.btn}}
         {set $band3_h2h_tour_down_was {$band3_h2h_above get nav_down}}
         {pn_h2h.btn set nav_down $band3_h2h_tour_down_was}
         {pn_h2h.btn set nav_up $band3_h2h_above}
         {$band3_h2h_above set nav_down pn_h2h.btn}
         {set $band3_h2h_tour_down 1}}}})";

// with the setting off or party mode hiding it: hidden, and the button
// above's nav_down its own again
constexpr const char* kHide = R"({with main_hub_panel
   {if {exists pn_h2h.btn}
      {pn_h2h.btn set_showing 0}
      {if $band3_h2h_tour_down
         {$band3_h2h_above set nav_down $band3_h2h_tour_down_was}
         {set $band3_h2h_tour_down 0}}}})";

// the swing's delay under Brutal Mode: a row later than under Tour
constexpr float kBelowBrutalDelay = 5.0f;

// the button has been made (in some main menu), and the mode screen; game thread
bool g_button_made = false;
bool g_screen_made = false;

// party mode hides it (src/Game/party_mode.h)
bool PartyHides() {
    return band3::party::Hidden(REXCVAR_GET(party_mode), REXCVAR_GET(party_hidden_items))("head_to_head");
}

// MainHubPanel::MainHubState
constexpr uint32_t kMainHubState_None = 0;

void PrepareButton(PPCContext& ctx, uint8_t* base, uint32_t state, uint32_t old_state) {
    if (REXCVAR_GET(head_to_head) && !PartyHides()) {
        if (!g_screen_made) {
            g_screen_made = true;
            band3::RunScriptInMainDir(ctx, base, kModeScreen);
        }
        g_button_made = true;
        std::string script = "{do ";
        script += kButton;
        script += ' ';
        script += "{with main_hub_panel {if_else {exists pn_brutalmode.btn} ";
        script += band3::main_hub_anim::HeadToHeadScript(kBelowBrutalDelay);
        script += ' ';
        script += band3::main_hub_anim::HeadToHeadScript();
        script += "}} ";
        script += kEnable;
        // Entering directly into Play Now with no state-change animation
        // (old_state == None or same-state override refresh): ensure alpha
        // matches the state so the button isn't left invisible.
        if (state == kMainHubState_PlayNow && (old_state == kMainHubState_None || old_state == state)) {
            script += " {with main_hub_panel {if {exists pn_h2h.btn} {pn_h2h.btn set alpha 1}}}";
        }
        script += '}';
        band3::RunScriptInMainDir(ctx, base, script);
    } else if (g_button_made) {
        band3::RunScriptInMainDir(ctx, base, kHide);
    }
}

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
    // the gauge's lettering read now, in the menus, not as the song comes up
    if (after != band3::head_to_head::Kind::kNone) band3::head_to_head::gauge::WantLettering();
    if (after != before) {
        if (after != band3::head_to_head::Kind::kNone) {
            REXLOG_INFO("Head to Head: game mode {}", mode);
        } else {
            REXLOG_INFO("Head to Head: left for game mode {}", mode);
        }
    }
}

void band3::head_to_head::OnMainHubBeforeState(PPCContext& ctx, uint8_t* base, uint32_t state, uint32_t old_state) {
    PrepareButton(ctx, base, state, old_state);
}

bool band3::head_to_head::OnMainHubSelect(PPCContext& ctx, uint8_t* base, const char* component) {
    if (std::strcmp(component, "pn_h2h.btn") != 0) return false;
    if (PartyHides()) {
        REXLOG_INFO("Head to Head: selected while party mode hides it; ignored");
        return true;
    }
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
    if (token == kTextToken) return kTextFormat;
    if (token == kLinesToken) return kLinesFormat;
    return token == kOnlineToken ? kOnlineText : nullptr;
}

// The lobby ------------------------------------------------------------------
//
// Two players on the same exact part, whatever the duplicate_parts setting
// says (duplicate_parts.cpp takes head to head as on: a part someone has stays
// on the list, the second player gets a cloned track and their own
// difficulty). On top of that: a third player can't join, the second can only
// pick the first's part (vocals neither), and the song doesn't start until
// there are two of them on one part.
//
// The overshell's part list doesn't ask its provider whether a row is active
// when it's moved through or picked (UIList: only IsActive of the highlighted
// row, on a refresh), so the rule is kept where a pick lands,
// OvershellSlot::SelectPartImpl. What the list shows differs by game. The
// shipped game's list is OvershellPartSelectProvider's: a row the player can't
// pick keeps the list's no-part mark (the 'N' RB3 puts by a part the song
// hasn't). Rock Band 3 Deluxe gives the list its own rows instead
// (DX_PART_SELECT_HANDLERS' `set_data`), a DataProvider, which dims a row by
// its token (UIList's dim_data).

extern "C" void __imp__OvershellPartSelectProvider__IsActive(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__OvershellPartSelectProvider__Text(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__OvershellSlot__SelectPartImpl(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__OvershellPanel__ResolveReadyToPlayStates(PPCContext& ctx, uint8_t* base);
REX_EXTERN(OvershellSlot__GetUser);
REX_EXTERN(OvershellSlotState__IsPartUnresolved);
REX_EXTERN(BandUserMgr__GetUserFromSlot);
REX_EXTERN(UILabel__SetIcon);
REX_EXTERN(DataVariable);

namespace {

namespace guest = band3::guest;

constexpr uint32_t kTheBandUserMgr = 0x82E023B8;  // BandUserMgr*
constexpr int kSlots = 4;

using guest::kBandUserTrackType;
using guest::kTrackNone;
using guest::kTrackVocals;
// BandUser: mPreferredScoreType +28 (SelectPartImpl sets it: real_drum for Pro
// Drums, drum for Drums)
constexpr uint32_t kBandUserPreferredScoreType = 28;
// TrackType
constexpr uint32_t kTrackDrum = 0;
// ScoreType
constexpr uint32_t kScoreRealDrum = 6;

// OvershellPartSelectProvider: mPartSelections (vector of 12-byte
// PartSelectEntry: the part's token +0, its TrackType +4) +48 begin; mUser
// (BandUser*) +60; mOvershell (OvershellPanel*) +64
constexpr uint32_t kProviderParts = 48;
constexpr uint32_t kProviderUser = 60;
constexpr uint32_t kProviderOvershell = 64;
constexpr uint32_t kPartEntrySize = 12;
constexpr uint32_t kPartEntryType = 4;
constexpr std::string_view kPartProDrums = "overshell_drums_pro";
// OvershellPanel: mSlots (vector<OvershellSlot*>) +116 begin, +120 end
constexpr uint32_t kOvershellSlots = 116;
// OvershellSlot: mState (OvershellSlotState*) +44, mOvershell (OvershellPanel*) +52
constexpr uint32_t kSlotState = 44;
constexpr uint32_t kSlotOvershell = 52;
// UIListSlot: its name (UIListSlot::Matches compares it) +108; the part
// list's slot for the no-part mark, and the mark's icon
constexpr uint32_t kListSlotName = 108;
constexpr std::string_view kNoPartSlot = "no_part_icon";
constexpr uint32_t kNoPartIcon = 'N';

// a context for calling the game from a hook: a stack below the hooked frame
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x400;
    call.r13 = ctx.r13;
    return call;
}

// the band's players (BandUser*) by slot, 0 where a slot is empty
std::array<uint32_t, kSlots> BandUsers(const PPCContext& ctx, uint8_t* base) {
    std::array<uint32_t, kSlots> users{};
    const uint32_t mgr = REX_LOAD_U32(kTheBandUserMgr);
    if (!mgr) return users;
    for (int slot = 0; slot < kSlots; slot++) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = mgr;
        call.r4.u64 = static_cast<uint32_t>(slot);
        BandUserMgr__GetUserFromSlot(call, base);
        users[slot] = call.r3.u32;
    }
    return users;
}

// a part as head to head compares them: the track type, and for drums whether
// it's Pro Drums (the same track as Drums)
struct Part {
    uint32_t type = kTrackNone;
    bool pro_drums = false;
    bool operator==(const Part&) const = default;
};

// the part a player picked; type none or pending while they haven't
Part PickedPart(uint8_t* base, uint32_t user) {
    Part part;
    part.type = REX_LOAD_U32(user + kBandUserTrackType);
    if (part.type == kTrackDrum) {
        part.pro_drums = REX_LOAD_U32(user + kBandUserPreferredScoreType) == kScoreRealDrum;
    }
    return part;
}

// the part on row `data` of a part list
Part ListedPart(uint8_t* base, uint32_t provider, int32_t data) {
    const uint32_t entry = REX_LOAD_U32(provider + kProviderParts) + data * kPartEntrySize;
    Part part;
    part.type = REX_LOAD_U32(entry + kPartEntryType);
    if (part.type == kTrackDrum) {
        const uint32_t token = REX_LOAD_U32(entry);
        part.pro_drums = token && kPartProDrums == rex::memory::GuestPtr<const char*>(base, token);
    }
    return part;
}

// the overshell's other players as a player's part pick sees them: how many,
// and the parts of those who've settled on one (their slot isn't in a
// part-unresolved state, as OvershellPartSelectProvider::IsActive asks)
struct OtherPlayers {
    int count = 0;
    std::vector<Part> settled;
};

OtherPlayers OthersOf(const PPCContext& ctx, uint8_t* base, uint32_t overshell, uint32_t user) {
    OtherPlayers others;
    if (!overshell) return others;
    const uint32_t end = REX_LOAD_U32(overshell + kOvershellSlots + 4);
    for (uint32_t s = REX_LOAD_U32(overshell + kOvershellSlots); s < end; s += 4) {
        const uint32_t slot = REX_LOAD_U32(s);
        PPCContext call = CallContext(ctx);
        call.r3.u64 = slot;
        OvershellSlot__GetUser(call, base);
        const uint32_t other = call.r3.u32;
        if (!other || other == user) continue;
        others.count++;
        const uint32_t state = REX_LOAD_U32(slot + kSlotState);
        if (!state) continue;
        call = CallContext(ctx);
        call.r3.u64 = state;
        OvershellSlotState__IsPartUnresolved(call, base);
        if (call.r3.u32 & 0xFF) continue;
        const Part theirs = PickedPart(base, other);
        if (theirs.type < kTrackNone) others.settled.push_back(theirs);
    }
    return others;
}

// a player may pick `part` in head to head: not vocals, not as a third player
// (the band was bigger before head to head was picked), and once the other
// player has settled on a part, only theirs
bool PartAllowed(const OtherPlayers& others, const Part& part) {
    if (part.type == kTrackVocals || others.count >= 2) return false;
    for (const Part& theirs : others.settled) {
        if (!(theirs == part)) return false;
    }
    return true;
}

bool PartAllowed(const PPCContext& ctx, uint8_t* base, uint32_t overshell, uint32_t user,
                 const Part& part) {
    if (part.type == kTrackVocals) return false;
    return PartAllowed(OthersOf(ctx, base, overshell, user), part);
}

bool ListedPartAllowed(const PPCContext& ctx, uint8_t* base, uint32_t provider, int32_t data) {
    return PartAllowed(ctx, base, REX_LOAD_U32(provider + kProviderOvershell),
                       REX_LOAD_U32(provider + kProviderUser), ListedPart(base, provider, data));
}

// the band is two players on one part
bool BandReady(const PPCContext& ctx, uint8_t* base) {
    std::vector<Part> parts;
    for (const uint32_t user : BandUsers(ctx, base)) {
        if (user) parts.push_back(PickedPart(base, user));
    }
    return parts.size() == 2 && parts[0] == parts[1] && parts[0].type < kTrackNone;
}

}  // namespace

bool band3::head_to_head::SlotClosed(PPCContext& ctx, uint8_t* base, uint32_t slot) {
    if (!Active() || !slot) return false;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = slot;
    OvershellSlot__GetUser(call, base);
    if (call.r3.u32) return false;  // one of the band's own
    int players = 0;
    for (const uint32_t user : BandUsers(ctx, base)) players += user ? 1 : 0;
    return players >= 2;
}

// OvershellPartSelectProvider::IsActive(int): whether a row of a player's part
// list is active; the list starts its highlight on an active one
extern "C" REX_FUNC(OvershellPartSelectProvider__IsActive) {
    const uint32_t provider = ctx.r3.u32;
    const int32_t data = ctx.r4.s32;
    const PPCContext saved = ctx;
    __imp__OvershellPartSelectProvider__IsActive(ctx, base);
    if (!(ctx.r3.u32 & 0xFF) || !band3::head_to_head::Active()) return;
    if (!ListedPartAllowed(saved, base, provider, data)) ctx.r3.u64 = 0;
}

// OvershellPartSelectProvider::Text(display, data, UIListLabel* slot, UILabel*):
// fills one of a row's labels; its no_part_icon slot gets the no-part mark
// ('N', cleared when the song has the part). In head to head a row the player
// can't pick keeps the mark.
extern "C" REX_FUNC(OvershellPartSelectProvider__Text) {
    const uint32_t provider = ctx.r3.u32;
    const int32_t data = ctx.r5.s32;
    const uint32_t slot = ctx.r6.u32;
    const uint32_t label = ctx.r7.u32;
    const PPCContext saved = ctx;
    __imp__OvershellPartSelectProvider__Text(ctx, base);
    if (!band3::head_to_head::Active() || !slot || !label) return;
    const uint32_t name = REX_LOAD_U32(slot + kListSlotName);
    if (!name || kNoPartSlot != rex::memory::GuestPtr<const char*>(base, name)) return;
    if (ListedPartAllowed(saved, base, provider, data)) return;
    PPCContext call = CallContext(saved);
    call.r3.u64 = label;
    call.r4.u64 = kNoPartIcon;
    UILabel__SetIcon(call, base);
}

namespace {

// OvershellSlotState: its OvershellSlotStateID +40
constexpr uint32_t kStateId = 40;
constexpr uint32_t kState_ChoosePart = 10;

// the part list's tokens (slot_states.dta's kState_ChoosePart SELECT_MSG) and
// the parts they pick
struct PartToken {
    const char* token;
    Part part;
};
constexpr PartToken kPartTokens[] = {
    {"overshell_drums", {0, false}},          {"overshell_drums_pro", {0, true}},
    {"overshell_guitar", {1}},                {"overshell_bass", {2}},
    {"overshell_vocal_solo", {3}},            {"overshell_vocal_harmony", {3}},
    {"overshell_keys", {4}},                  {"overshell_real_keys", {5}},
    {"overshell_real_guitar", {6}},           {"overshell_real_guitar_22", {7}},
    {"overshell_real_bass", {8}},             {"overshell_real_bass_22", {9}},
};

}  // namespace

namespace {

// Deluxe's part lists (its function dx_track_label exists), asked once:
// -1 not yet, then 0 or 1
int g_deluxe_lists = -1;

}  // namespace

// a script sets a variable, read back (DataVariable: the variable's DataNode,
// value +0)
bool band3::head_to_head::DeluxeLists(PPCContext& ctx, uint8_t* base) {
    if (g_deluxe_lists < 0) {
        band3::RunScript(ctx, base, "{set $band3_h2h_dx_lists {exists dx_track_label}}");
        PPCContext call = CallContext(ctx);
        const uint32_t name = band3::Symbol(call, base, "band3_h2h_dx_lists").value(base);
        call = CallContext(ctx);
        call.r3.u64 = name;
        DataVariable(call, base);
        const uint32_t node = call.r3.u32;
        g_deluxe_lists = node && REX_LOAD_U32(node) != 0 ? 1 : 0;
        REXLOG_INFO("Head to Head: part lists are {}", g_deluxe_lists ? "Deluxe's" : "the game's");
    }
    return g_deluxe_lists == 1;
}

// A player's part list on Deluxe (a script's rows, which Deluxe's functions
// tell it by, such as dx_track_label) gets the parts they can't pick dimmed,
// the rest not. Its DataProvider keeps what's dimmed through its next rows
// (set_data), so once out of head to head a list dimmed in it is undimmed. The
// script runs only when a slot's dimmed parts change; a slot leaving the part
// list (another state) is dimmed afresh when it's back.
void band3::head_to_head::OnSlotUpdateView(PPCContext& ctx, uint8_t* base, uint32_t slot) {
    // what each slot's list was last given (a bit per kPartTokens); game thread
    static std::map<uint32_t, uint32_t> dimmed;
    const auto last = dimmed.find(slot);
    const bool active = Active();
    if (!active && last == dimmed.end()) return;
    const uint32_t state = REX_LOAD_U32(slot + kSlotState);
    if (!state || REX_LOAD_U32(state + kStateId) != kState_ChoosePart) {
        // given again (or undimmed, out of head to head) when it's back
        if (last != dimmed.end()) last->second = UINT32_MAX;
        return;
    }
    if (!DeluxeLists(ctx, base)) return;
    uint32_t dims = 0;
    if (active) {
        PPCContext call = CallContext(ctx);
        call.r3.u64 = slot;
        OvershellSlot__GetUser(call, base);
        const OtherPlayers others =
            OthersOf(ctx, base, REX_LOAD_U32(slot + kSlotOvershell), call.r3.u32);
        for (size_t i = 0; i < std::size(kPartTokens); i++) {
            if (!PartAllowed(others, kPartTokens[i].part)) dims |= 1u << i;
        }
        if (last != dimmed.end() && last->second == dims) return;
    }
    std::string script;
    for (size_t i = 0; i < std::size(kPartTokens); i++) {
        script += dims & (1u << i) ? " {choose_part.lst dim_data " : " {choose_part.lst undim_data ";
        script += kPartTokens[i].token;
        script += '}';
    }
    band3::RunScriptWithThis(ctx, base, slot, "{do" + script + " {choose_part.lst refresh}}");
    if (active) {
        dimmed[slot] = dims;
    } else {
        dimmed.erase(slot);
    }
}

// OvershellSlot::SelectPartImpl(TrackType, bool harmony, bool pro_drums): the
// part list's pick (SelectPart, SelectDrumPart, SelectVocalPart). A part the
// player can't have in head to head isn't taken: the list stays up. A harmony
// pick for a song without harmonies is lead vocals (harmony_fallback.cpp).
extern "C" REX_FUNC(OvershellSlot__SelectPartImpl) {
    if (band3::head_to_head::Active()) {
        const uint32_t slot = ctx.r3.u32;
        const Part part{ctx.r4.u32, ctx.r4.u32 == kTrackDrum && (ctx.r6.u32 & 0xFF) != 0};
        PPCContext call = CallContext(ctx);
        call.r3.u64 = slot;
        OvershellSlot__GetUser(call, base);
        if (!PartAllowed(ctx, base, REX_LOAD_U32(slot + kSlotOvershell), call.r3.u32, part)) {
            REXLOG_INFO("Head to Head: part {} refused (not the other player's, or vocals)",
                        part.type);
            return;
        }
    }
    // a harmony pick for a song without harmonies (harmony_fallback.cpp)
    const band3::harmony_fallback::PickScope harmony(ctx, base);
    __imp__OvershellSlot__SelectPartImpl(ctx, base);
}

// OvershellPanel::ResolveReadyToPlayStates (from UpdateAll): once every
// player's slot is ready (kState_ReadyToPlay, 14), moves them all to
// kState_ReadyToPlayWait (15) and ends the song settings flow, which starts the
// song. In head to head a player alone, or two on different parts (picked at
// the same moment, before either was held to the other's), stays at Ready.
extern "C" REX_FUNC(OvershellPanel__ResolveReadyToPlayStates) {
    if (band3::head_to_head::Active() && !BandReady(ctx, base)) return;
    __imp__OvershellPanel__ResolveReadyToPlayStates(ctx, base);
}

// Score Duel -------------------------------------------------------------------
//
// Head to head has no band: in either mode nobody fails (as with No Fail, so a
// duel always reaches the end), the band meter is gone (the modes'
// show_crowd_meter and update_crowd_meter), a player's overdrive multiplies
// their own score only, and the band score and its multiplier don't show. In a
// Score Duel each player's accuracy (notes hit so far) and score show by their
// highway instead, and the results screen says who won: the higher accuracy,
// then the higher score.

extern "C" void __imp__MetaPerformer__IsNoFailActive(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__Player__GetMultiplier(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__TrackPanelDir__SetMultiplier(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__NextSongPanel__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__NextSongPanel__Exit(PPCContext& ctx, uint8_t* base);
REX_EXTERN(Player__GetSlot);
REX_EXTERN(Performer__GetScore);
REX_EXTERN(Player__GetSongMs);

namespace {

using guest::kPlayerUser;
// Player: mQuarantined (dropped out mid-song) +0x230, mEnabledState +0x280
// (kPlayerEnabled 0; Player::CheckCrowdFailure)
constexpr uint32_t kPlayerQuarantined = 0x230;
constexpr uint32_t kPlayerEnabledState = 0x280;
// GemPlayer: mGemStatus +776; GemStatus: notes hit +12, missed +16 (what
// GemPlayer::GetNotesHitFraction divides)
constexpr uint32_t kGemPlayerGemStatus = 776;
constexpr uint32_t kGemStatusHits = 12;
constexpr uint32_t kGemStatusMisses = 16;

// the readouts are written every this many frames
constexpr uint32_t kReadoutFrames = 10;
// The label each player's gem track (the track panel's track_<slot>) gets, in
// its meters.grp, as Deluxe adds its track labels. A track's labels lie in a
// plane facing the camera, x across and z up, about 23 pixels a unit at
// 1600x900 with the strikeline near z 0. The readout sits level with the
// strikeline outside the highway's outer edge (the left track's left, the
// right track's right): below the strikeline Deluxe has its own labels
// (streak, overdrive, player name), and above the highway the game's popups
// (Overdrive Ready, Unison Bonus).
constexpr const char* kReadoutLabel = "band3_h2h.lbl";
constexpr const char* kReadoutLeft = "-12.5 0 -1.5";
constexpr const char* kReadoutRight = "12.5 0 -1.5";
// RndText::Alignment: kMiddleRight, kMiddleLeft
constexpr int kAlignMiddleRight = 0x24;
constexpr int kAlignMiddleLeft = 0x21;
// the gem tracks a readout may be on
constexpr int kGemTracks = 4;
std::atomic<bool> g_in_song{false};
// readouts were made this song, to hide as it ends: the track panel and its
// labels stay for the next song, which may not be a Score Duel
bool g_readouts_made = false;
// the results screen has had its winner line; on two lines, its label sized
bool g_results_shown = false;
bool g_results_sized = false;
// the song is over: its results screen has come up. What it showed (the
// standings, Tug of War's turns) stays as it was until the song is restarted
// or another starts, though the Game lives on behind the results.
bool g_song_over = false;

using band3::head_to_head::Result;
using band3::head_to_head::Standing;

// Tug of War's (below): whose turns a Player plays (0, 1, or -1); the players
// share one track (with whole charts); following the song through its turns
// and the harness's view of them; where the meter is (with `pending`, counting
// the turn being played as it stands); the HUD's script (the readouts and the
// meter); the results' line on the meter, script making text; forgetting the
// last song's, and the turns played when the song starts over
int TurnsOf(uint8_t* base, uint32_t player);
bool TugShared();
void FollowTurns(const PPCContext& ctx, uint8_t* base, const std::vector<Standing>& standings,
                 bool song_over);
void PublishTug(const std::vector<Standing>& standings);
double MeterNow(const std::vector<Standing>& standings, bool pending);
double ShownLeftToRight(const std::vector<Standing>& standings, double position);
std::string TugHudScript(const std::vector<Standing>& standings);
std::string MeterResultScript(const std::vector<Standing>& standings);
void ForgetTug();
void ForgetTurnsPlayed();

// The gauge's (below): the script making the label that marks the rope's
// place and noting where the gauge's labels are; the snapshot for the UI
// thread, filled each frame (with `standings` every kReadoutFrames) or hidden;
// a new song for it (its motion starts afresh); the labels it watches
// forgotten (the song's over)
std::string GaugeScript(const std::vector<Standing>& standings);
void GaugeFrame(PPCContext& ctx, uint8_t* base, band3::head_to_head::Kind kind,
                const std::vector<Standing>* standings);
void HideGauge(const char* why);
void NewGaugeSong(bool restart);
void ForgetGaugeLabels();

// a ranks above b: the higher accuracy, compared exactly (hits over notes),
// then the higher score; 0 when level on both
int Compare(const Standing& a, const Standing& b) {
    const int64_t left = static_cast<int64_t>(a.hits) * std::max(b.notes, 1);
    const int64_t right = static_cast<int64_t>(b.hits) * std::max(a.notes, 1);
    if (left != right) return left > right ? 1 : -1;
    if (a.score != b.score) return a.score > b.score ? 1 : -1;
    return 0;
}

// 41200 as "41,200"
std::string Thousands(int value) {
    std::string digits = std::to_string(value < 0 ? -value : value);
    for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(i, ",");
    return value < 0 ? "-" + digits : digits;
}

// "93.4%"
std::string AccuracyText(const Standing& s) {
    char accuracy[16];
    std::snprintf(accuracy, sizeof accuracy, "%.1f%%", s.Accuracy());
    return accuracy;
}

// the harness's view of the standings
void Publish(const std::vector<Standing>& standings) {
    std::vector<band3::test::H2HStanding> out;
    for (const Standing& s : standings) {
        out.push_back({s.slot + 1, s.Accuracy(), s.score,
                       band3::head_to_head::ResultName(s.result), s.failed});
    }
    band3::test::GameState::Get().SetH2H(std::move(out));
}

// a label `l` in a gem track's meters.grp, made the first time with the
// readouts' look; the script runs in the track's directory
std::string TrackLabelScript(const std::string& l, const char* width, const char* text_size) {
    return "{if {! {exists " + l + "}} {new BandLabel " + l + "} {" + l +
           " set resource_name \"pentatonic_outline\"} {" + l + " set width " + width + "} {" + l +
           " set height 120} {" + l + " set text_size " + text_size + "} {" + l +
           " set_local_rot 0 0 0} {" + l + " set_local_scale 1 1 1} {meters.grp add_object " + l +
           "}}";
}

// "93.4%" over "41,200"
std::string ReadoutText(const Standing& s) { return AccuracyText(s) + "\n" + Thousands(s.score); }

// one player's readout (`text`, accuracy over score): made in their gem track
// the first time, then placed (a track can be either side from one song to the
// next) and written
std::string ReadoutScript(const Standing& s, bool left, const std::string& text) {
    const std::string l = kReadoutLabel;
    return " {with {find_obj $d track_" + std::to_string(s.slot) + "} " +
           TrackLabelScript(l, "300", "1.6") + " {" + l + " set alignment " +
           std::to_string(left ? kAlignMiddleRight : kAlignMiddleLeft) + "} {" + l +
           " set_local_pos " + (left ? kReadoutLeft : kReadoutRight) + "} {" + l +
           " set_showing 1} {" + l + " set_token_fmt " + std::string(kTextToken) + " \"" + text +
           "\"}}";
}

// The band layer hidden: the band score (the track panel's scoreboard) and the
// band meter (its crowd_meter, which Deluxe shows by its own setting whatever
// the mode says). Then `more` (each player's readout, the first player's track
// being the left one). Scripts find the track panel's directory through its
// panel (track_panel.dta's get_track_panel), as $d.
std::string HudScript(const std::string& more) {
    return "{do ($d {{get_track_panel} loaded_dir}) {if $d {with $d {scoreboard.grp set_showing 0} "
           "{if {exists crowd_meter} {crowd_meter set_showing 0}}}" +
           more + "}}";
}

// Score Duel's readouts
std::string DuelReadoutsScript(const std::vector<Standing>& standings) {
    std::string script;
    for (size_t i = 0; i < standings.size(); i++) {
        script += ReadoutScript(standings[i], i == 0, ReadoutText(standings[i]));
    }
    return script;
}

// Tug of War's labels (below): the names of those it makes in a gem track
const std::vector<std::string>& TugLabels();

// the label marking where the gauge goes (the rope's place), in the left
// player's track in either mode: no text, so it draws nothing, but its draw
// says where on the picture the game put it (GaugeWatches)
constexpr const char* kAnchorLabel = "band3_h2h_anchor.lbl";

// the readouts (and Tug of War's labels, the gauge's mark) hidden as their
// song ends
std::string HideReadoutsScript() {
    std::string script = "{do ($d {{get_track_panel} loaded_dir}) {if $d";
    std::vector<std::string> labels = TugLabels();
    labels.push_back(kReadoutLabel);
    labels.push_back(kAnchorLabel);
    for (int t = 0; t < kGemTracks; t++) {
        script += std::string(" {with {find_obj $d track_") + std::to_string(t) + "}";
        for (const std::string& l : labels) {
            script += " {if {exists " + l + "} {" + l + " set_showing 0}}";
        }
        script += "}";
    }
    return script + "}}";
}

// the name a result line gives the player in band slot `slot`: their
// profile's, or Player 1 / Player 2 by their place in the band
std::string NameScript(int slot, int place) {
    const std::string user = "{user_mgr get_user_from_slot " + std::to_string(slot) + "}";
    return "{if_else {profile_mgr get_profile " + user + "} {" + user + " get_user_name} \"Player " +
           std::to_string(place) + "\"}";
}

// the results screen (endgame_helpers.dta's set_results has filled it): the
// band's score, stars and best-score lines go, the line where a failed song's
// percentage goes says who won (and below it `more`, script making a line of
// text, or ""), and each player's notes-hit figure gets their accuracy to a
// tenth (the game's floors it to a whole percent, which can show a tie the
// accuracy breaks). Each player's score is already there, in their song review
// (Solo Score).
std::string ResultsScript(const std::vector<Standing>& standings, const std::string& more) {
    std::string line = "\"Draw\"";
    for (size_t i = 0; i < standings.size(); i++) {
        if (standings[i].result == Result::kWon) {
            line = "{sprint " + NameScript(standings[i].slot, static_cast<int>(i) + 1) + " \" wins\"}";
        }
    }
    // two lines need the label a size (it has none, and keeps to one line) and
    // room for more characters than its fixed_length, 30 (the text is cut
    // there; more room costs nothing the label's other uses notice)
    const std::string size = more.empty() ? ""
                                          : " {failed_pct.lbl set width 900} {failed_pct.lbl set "
                                            "height 90} {failed_pct.lbl set fixed_length 100}";
    const std::string token(more.empty() ? kTextToken : kLinesToken);
    if (!more.empty()) line += " " + more;
    std::string script =
        "{with coop_endgame_panel {score.scr set_showing 0} {stars.sd set_showing 0} {$this "
        "clear_highscore_info} {failed_pct.lbl set_showing 1}" + size +
        " {failed_pct.lbl set_token_fmt " + token + " " + line + "}";
    for (const Standing& s : standings) {
        script += " {with {players.set get (objects " + std::to_string(s.slot) +
                  ")} {noteshit_details.lbl set_token_fmt " + std::string(kTextToken) + " \"" +
                  AccuracyText(s) + "\"}}";
    }
    return script + "}";
}

}  // namespace

const char* band3::head_to_head::ModeName(Kind kind) {
    switch (kind) {
    case Kind::kDuel: return "score_duel";
    case Kind::kTug: return "tug_of_war";
    case Kind::kNone: break;
    }
    return "";
}

const char* band3::head_to_head::ResultName(Result result) {
    switch (result) {
    case Result::kWon: return "won";
    case Result::kLost: return "lost";
    case Result::kDraw: break;
    }
    return "draw";
}

namespace {

// each player's result: in a Tug of War whoever the meter leans toward (the
// turn being played counted as it stands), in a Score Duel by Compare
void Rank(std::vector<Standing>& standings, band3::head_to_head::Kind kind) {
    if (standings.empty()) return;
    if (kind == band3::head_to_head::Kind::kTug) {
        const int leader = tug::MeterLeader(MeterNow(standings, true));
        for (Standing& s : standings) {
            s.result = leader < 0 ? Result::kDraw : s.turns_of == leader ? Result::kWon : Result::kLost;
        }
        return;
    }
    Standing leader = standings[0];
    for (const Standing& s : standings) {
        if (Compare(s, leader) > 0) leader = s;
    }
    int level = 0;
    for (const Standing& s : standings) level += Compare(s, leader) == 0 ? 1 : 0;
    for (Standing& s : standings) {
        s.result = Compare(s, leader) != 0 ? Result::kLost : level > 1 ? Result::kDraw : Result::kWon;
    }
}

// the song's players other than singers, in slot order, without results
// (Standings' first half); into `standings`, emptied first
void Collect(PPCContext& ctx, uint8_t* base, band3::head_to_head::Kind kind,
             std::vector<Standing>& standings) {
    using band3::head_to_head::Kind;
    standings.clear();
    guest::ForEachBandPlayer(base, [&](uint32_t player) {
        if (REX_LOAD_U8(player + kPlayerQuarantined)) return;
        const uint32_t user = REX_LOAD_U32(player + kPlayerUser);
        if (!user || REX_LOAD_U32(user + kBandUserTrackType) == kTrackVocals) return;
        Standing s;
        s.player = player;
        if (const uint32_t status = REX_LOAD_U32(player + kGemPlayerGemStatus)) {
            s.hits = static_cast<int32_t>(REX_LOAD_U32(status + kGemStatusHits));
            s.notes = s.hits + static_cast<int32_t>(REX_LOAD_U32(status + kGemStatusMisses));
        }
        PPCContext call = CallContext(ctx);
        call.r3.u64 = player;
        Performer__GetScore(call, base);
        s.score = call.r3.s32;
        call = CallContext(ctx);
        call.r3.u64 = player;
        Player__GetSlot(call, base);
        s.slot = call.r3.s32;
        s.failed = REX_LOAD_U32(player + kPlayerEnabledState) != 0;
        if (kind == Kind::kTug) s.turns_of = TurnsOf(base, player);
        standings.push_back(s);
    });
    std::sort(standings.begin(), standings.end(),
              [](const Standing& a, const Standing& b) { return a.slot < b.slot; });
    // on a shared track the two players' tracks can't tell them apart: the
    // first in slot order plays the first turn
    if (kind == Kind::kTug && standings.size() == 2 && TugShared()) {
        standings[0].turns_of = 0;
        standings[1].turns_of = 1;
    }
}

}  // namespace

std::vector<Standing> band3::head_to_head::Standings(PPCContext& ctx, uint8_t* base) {
    std::vector<Standing> standings;
    const Kind kind = Mode();
    Collect(ctx, base, kind, standings);
    Rank(standings, kind);
    return standings;
}

bool band3::head_to_head::BandNoFail(PPCContext& ctx, uint8_t* base, uint32_t meta_performer) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = meta_performer;
    __imp__MetaPerformer__IsNoFailActive(call, base);
    return call.r3.u32 & 0xFF;
}

void band3::head_to_head::OnSongStart() {
    g_in_song = true;
    g_results_shown = false;
    g_song_over = false;
    ForgetTug();
    NewGaugeSong(false);
}

void band3::head_to_head::OnSongEnd(PPCContext& ctx, uint8_t* base) {
    g_in_song = false;
    ForgetGaugeLabels();
    if (!g_readouts_made) return;
    g_readouts_made = false;
    RunScriptInMainDir(ctx, base, HideReadoutsScript());
}

// Every frame of a song, until its results: a Tug of War's turns are followed
// each frame (a turn's hits are counted from the frame its player's notes
// before it are all judged), the readouts written every kReadoutFrames. The
// gauge's snapshot is handed over each frame, its figures every
// kReadoutFrames with the readouts'.
void band3::head_to_head::RunFrame(PPCContext& ctx, uint8_t* base) {
    static uint32_t frame = 0;
    if (!g_in_song) return HideGauge("no_song");
    if (g_song_over) return HideGauge("song_over");
    const Kind kind = Mode();
    if (kind == Kind::kNone) return HideGauge("no_song");
    const bool hud = frame++ % kReadoutFrames == 0;
    if (!hud && kind != Kind::kTug) return GaugeFrame(ctx, base, kind, nullptr);
    static std::vector<Standing> standings;  // kept for its room; game thread
    Collect(ctx, base, kind, standings);
    if (standings.empty()) return GaugeFrame(ctx, base, kind, &standings);  // hidden: no_players
    if (kind == Kind::kTug) FollowTurns(ctx, base, standings, false);
    if (!hud) return GaugeFrame(ctx, base, kind, nullptr);
    Rank(standings, kind);
    Publish(standings);
    g_readouts_made = true;
    if (kind == Kind::kTug) {
        PublishTug(standings);
        RunScriptInMainDir(ctx, base, HudScript(TugHudScript(standings) + GaugeScript(standings)));
    } else {
        RunScriptInMainDir(ctx, base,
                           HudScript(DuelReadoutsScript(standings) + GaugeScript(standings)));
    }
    GaugeFrame(ctx, base, kind, &standings);
}

// Game::Restart: the song starts (the game runs it as each song begins) or
// starts over in the same Game (the pause menu's Restart, the results' too),
// so its turns are played afresh and the results come again
extern "C" void __imp__Game__Restart(PPCContext& ctx, uint8_t* base);
extern "C" REX_FUNC(Game__Restart) {
    __imp__Game__Restart(ctx, base);
    band3::blitz::OnRestart();
    if (!band3::head_to_head::Active()) return;
    REXLOG_INFO("Head to Head: the song (re)starts, its turns from the first");
    g_song_over = false;
    g_results_shown = false;
    ForgetTurnsPlayed();
    NewGaugeSong(true);
}

// MetaPerformer::IsNoFailActive: the band's No Fail (in a mode that allows
// it), which keeps a player who'd fail playing (Player::CheckCrowdFailure)
// and the band from losing (BandPerformer::SetCrowdMeter). Always in head to
// head, in Blitz, and when the party queue's host has it on.
extern "C" REX_FUNC(MetaPerformer__IsNoFailActive) {
    if (band3::head_to_head::Active() || band3::blitz::Playing(base) ||
        band3::party_queue::NoFail()) {
        ctx.r3.u64 = 1;
        return;
    }
    __imp__MetaPerformer__IsNoFailActive(ctx, base);
}

// Player::GetMultiplier(bool, int& streak, int& band, int& own): the score
// multiplier, streak x band x own, the band's being Band::EnergyMultiplier
// (more for each player deploying) over the player's own overdrive's 2. In
// head to head the other player's overdrive doesn't count: the band's is 1.
extern "C" REX_FUNC(Player__GetMultiplier) {
    const uint32_t streak = ctx.r5.u32;
    const uint32_t band = ctx.r6.u32;
    const uint32_t own = ctx.r7.u32;
    __imp__Player__GetMultiplier(ctx, base);
    if (!band3::head_to_head::Active() || !streak || !band || !own) return;
    REX_STORE_U32(band, 1);
    ctx.r3.u64 = static_cast<uint32_t>(static_cast<int32_t>(REX_LOAD_U32(streak)) *
                                       static_cast<int32_t>(REX_LOAD_U32(own)));
}

// TrackPanelDir::SetMultiplier(int, bool): shows the band's overdrive
// multiplier by the scoreboard (star_meter_multiplier) and hands it to each
// track's streak meter; none in head to head
extern "C" REX_FUNC(TrackPanelDir__SetMultiplier) {
    if (band3::head_to_head::Active()) ctx.r4.u64 = 1;
    __imp__TrackPanelDir__SetMultiplier(ctx, base);
}

// NextSongPanel::Poll: the results screen (coop_endgame_panel), each frame. A
// head-to-head song's first gets the winner line and the players' figures,
// while its players are still the Game's; a Tug of War's every turn played is
// over then, and the meter's last place goes under the winner. From then on
// the song is over: RunFrame leaves the turns and the HUD as they are.
extern "C" REX_FUNC(NextSongPanel__Poll) {
    __imp__NextSongPanel__Poll(ctx, base);
    const auto kind = band3::head_to_head::Mode();
    if (g_results_shown || kind == band3::head_to_head::Kind::kNone) return;
    auto standings = band3::head_to_head::Standings(ctx, base);
    if (standings.empty()) return;
    g_results_shown = true;
    std::string more;
    if (kind == band3::head_to_head::Kind::kTug && !g_song_over) {
        FollowTurns(ctx, base, standings, true);
        Rank(standings, kind);  // with every turn over
        PublishTug(standings);
    }
    g_song_over = true;
    if (kind == band3::head_to_head::Kind::kTug) more = MeterResultScript(standings);
    Publish(standings);
    for (const Standing& s : standings) {
        REXLOG_INFO("Head to Head: {}, slot {}: {:.1f}% ({} of {}), {} points, {}{}",
                    band3::head_to_head::ModeName(kind), s.slot, s.Accuracy(), s.hits, s.notes,
                    s.score, band3::head_to_head::ResultName(s.result), s.failed ? " (failed)" : "");
    }
    band3::RunScriptInMainDir(ctx, base, ResultsScript(standings, more));
    g_results_sized = !more.empty();
}

// NextSongPanel::Exit: leaving the results (Restart too, which shows them
// again after the song). A two-line winner line's label goes back to its own
// size, for the next song's results.
extern "C" REX_FUNC(NextSongPanel__Exit) {
    g_results_shown = false;
    if (g_results_sized) {
        g_results_sized = false;
        band3::RunScriptInMainDir(
            ctx, base,
            "{with coop_endgame_panel {failed_pct.lbl set width 0} {failed_pct.lbl set height 0}}");
    }
    __imp__NextSongPanel__Exit(ctx, base);
}

// Tug of War: turns ------------------------------------------------------------
//
// The players take turns through the song (head_to_head_tug.h): each player's
// chart keeps only the notes of their own turns, so the highway is empty while
// the other plays, and scoring, streaks, star thresholds and accuracy follow
// from the charts with gaps. Shared parts (duplicate_parts.cpp) has given the
// second player a clone of the part's track at SongData::PostLoad; the notes
// come out of both tracks once the song's practice sections are known, in
// SongDB::PostLoad, before it builds what it keeps per note (overdrive and solo
// phrases by note index, MultiplayerAnalyzer's base scores and star thresholds).
//
// A song with too many tracks to clone one (duplicate_parts.cpp: overdrive
// keeps a phrase's tracks in 16 bits) has both players on the part's own
// track, the second on a copy of its chart. Its notes can't come out for one
// player and not the other, and a copy cut on its own would leave the
// player's note numbers off from everything SongDB keeps by note index (the
// highway's gems, overdrive phrases), so both charts stay whole: the turns
// still alternate and the meter still judges each turn by its player's hits
// in it, but both highways show the whole chart (the other player may play
// along, which counts for their score and accuracy, not the meter), and
// overdrive, stars and the part's audio follow the whole chart, as on a shared
// part outside head to head. Logged as the song loads.
//
// Where turns come from: RB-format MIDIs mark player 1's and player 2's
// sections with notes 105 and 106 on an instrument track (Rock Band 1 and 2's
// head to head). RB3's reader doesn't keep them for instrument tracks: its gem
// parser (SongParser::OnMidiMessageGemOn) knows overdrive (116), solos (103),
// fills, HOPO, rolls and trills, and takes anything else as a note, which 105
// and 106 aren't on a 5-lane track (no such lane: PitchToSlot gives -1), and the
// per-note players mask a marker would set (GameGem +17, which
// TrackWatcherImpl::Playable reads through GameGem::PlayableBy) is never set;
// the phrase types for them (kPlayerOneFocusPhrase, kPlayerTwoFocusPhrase)
// are never added. So band3 reads them as the parser goes past
// (OnMidiMessageGemOn's note-ons), and a song that marks both players' sections
// on the part's track takes its turns from them; any other song alternates its
// practice sections ([section] and [prc_] events, SongDB::SetupPracticeSections),
// and one without those, every kTimeTurnMs of song.

extern "C" void __imp__SongParser__OnMidiMessageGemOn(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongDB__PostLoad(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongDB__NextPhraseIndexAfter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongData__RestoreTrackFromBackup(PPCContext& ctx, uint8_t* base);
REX_EXTERN(SongDB__ParseEvents);
REX_EXTERN(SongDB__SetupPracticeSections);
REX_EXTERN(SongDB__SetupPhrases);
REX_EXTERN(SongDB__DisableCodaGems);
REX_EXTERN(SongDB__RunMultiplayerAnalyzer);
REX_EXTERN(TickToMs);
REX_EXTERN(MsToTick);

namespace {

using guest::kPlayerTrack;
// SongParser: mSink (the SongData it reads into) +68, mTrack +88
constexpr uint32_t kParserSink = 68;
constexpr uint32_t kParserTrack = 88;
// the head-to-head markers: player 1's sections, player 2's
constexpr uint32_t kPlayer1Marker = 105;
constexpr uint32_t kPlayer2Marker = 106;
// SongDB: mSongData +4, mPracticeSections +32 (36 bytes each, as
// SetupPracticeSections steps through them: name +0, start tick +4, end tick
// +8, then two floats, a bool and three ints)
constexpr uint32_t kSongDBSongData = 4;
constexpr uint32_t kSongDBPracticeSections = 32;
constexpr uint32_t kPracticeSectionSize = 36;
constexpr uint32_t kPracticeSectionStart = 4;
// SongData: mTrackDifficulties (vector<int>) +80, mGemDBs (a GameGemDB* per
// track) +176, its PhraseAnalyzer* +200
constexpr uint32_t kSongDataTrackDifficulties = 80;
constexpr uint32_t kSongDataGemDBs = 176;
constexpr uint32_t kSongDataPhraseAnalyzer = 200;
// GameGemDB: vector<GameGemList*> +0, one per difficulty; GameGemList: mGems
// (vector<GameGem>) +4 begin, +8 end; GameGem, 68 bytes: mMs (float) +0, mTick +4,
// the players who may play it (0 everyone; GemPlayableBy) +17
constexpr uint32_t kGemListGems = 4;
constexpr uint32_t kGemSize = 68;
constexpr uint32_t kGemTick = 4;
constexpr uint32_t kGemPlayers = 17;
// the players mask SongDB::DisableCodaGems gives a Big Rock Ending's notes
constexpr uint8_t kGemPlayersCoda = 0x80;
// PhraseAnalyzer: its phrases (PhraseData, 8 bytes each: tracks mask +2,
// track types mask +4, mUnison +6) +8 begin, +12 end; its raw phrases (24 bytes
// each: track +0, start tick +8) +20 begin, +24 end
constexpr uint32_t kAnalyzerPhrases = 8;
constexpr uint32_t kPhraseDataSize = 8;
constexpr uint32_t kPhraseDataUnison = 6;
constexpr uint32_t kAnalyzerRawPhrases = 20;
constexpr uint32_t kRawPhraseSize = 24;
constexpr uint32_t kRawPhraseStart = 8;
// a song with neither markers nor practice sections takes turns this often
constexpr float kTimeTurnMs = 30000.0f;
// a turn is over once its owner's notes are all judged, or this long into the
// next turn
constexpr float kTurnOverMs = 1500.0f;

// A Tug of War song's turns. Players 0 and 1: 0 the player handed the part's
// own track, 1 its clone's (in the order the game hands out tracks,
// PlayerTrackConfigList::Process); on a shared track, the first and second in
// band slot order.
struct TugSong {
    uint32_t song_data = 0;
    std::array<int32_t, 2> tracks{-1, -1};  // the same when they share one
    const char* source = "";                // markers, sections or time
    std::vector<tug::Turn> turns;
    std::vector<float> start_ms;             // each turn's start (the first: none)
    std::array<std::vector<int>, 2> notes;   // each player's notes in each turn
    // each player's notes before each turn (all of theirs judged: the turn's
    // hits count from there)
    std::array<std::vector<int>, 2> notes_before;
    std::array<int32_t, 2> last_tick{INT_MIN, INT_MIN};  // each track's last note
    bool Shared() const { return tracks[0] == tracks[1]; }
};
std::mutex g_tug_mutex;
TugSong g_tug;
// the markers read so far, by SongData and track
std::map<std::pair<uint32_t, int32_t>, std::vector<tug::Boundary>> g_markers;

// `list`'s notes ticks, in order
std::vector<int> NoteTicks(uint8_t* base, uint32_t list) {
    std::vector<int> ticks;
    const uint32_t end = REX_LOAD_U32(list + kGemListGems + 4);
    for (uint32_t g = REX_LOAD_U32(list + kGemListGems); g < end; g += kGemSize) {
        ticks.push_back(static_cast<int32_t>(REX_LOAD_U32(g + kGemTick)));
    }
    return ticks;
}

// Keeps the notes of `list` in `owner`'s turns, in order, moved down over the
// ones that go (a GameGem is plain data); its vector ends after the last kept.
// Returns how many went.
int KeepTurns(uint8_t* base, uint32_t list, const std::vector<tug::Turn>& turns, int owner) {
    const uint32_t begin = REX_LOAD_U32(list + kGemListGems);
    const uint32_t end = REX_LOAD_U32(list + kGemListGems + 4);
    uint32_t out = begin;
    for (uint32_t g = begin; g < end; g += kGemSize) {
        if (tug::OwnerAt(turns, static_cast<int32_t>(REX_LOAD_U32(g + kGemTick))) != owner) continue;
        if (out != g) std::memmove(base + out, base + g, kGemSize);
        out += kGemSize;
    }
    REX_STORE_U32(list + kGemListGems + 4, out);
    return static_cast<int>((end - out) / kGemSize);
}

// a track's GameGemList for each difficulty
std::vector<uint32_t> TrackLists(uint8_t* base, uint32_t song_data, int32_t track) {
    std::vector<uint32_t> lists;
    const uint32_t db = REX_LOAD_U32(REX_LOAD_U32(song_data + kSongDataGemDBs) + track * 4);
    if (!db) return lists;
    const uint32_t end = REX_LOAD_U32(db + 4);
    for (uint32_t l = REX_LOAD_U32(db); l < end; l += 4) lists.push_back(REX_LOAD_U32(l));
    return lists;
}

// the GameGemList a track plays: its difficulty's
uint32_t PlayedList(uint8_t* base, uint32_t song_data, int32_t track) {
    const auto lists = TrackLists(base, song_data, track);
    const uint32_t diffs = REX_LOAD_U32(song_data + kSongDataTrackDifficulties);
    const uint32_t diff = diffs ? REX_LOAD_U32(diffs + track * 4) : 0;
    return diff < lists.size() ? lists[diff] : 0;
}

float CallTickToMs(const PPCContext& ctx, uint8_t* base, int tick) {
    PPCContext call = CallContext(ctx);
    call.f1.f64 = static_cast<double>(tick);
    TickToMs(call, base);
    return static_cast<float>(call.f1.f64);
}

int CallMsToTick(const PPCContext& ctx, uint8_t* base, float ms) {
    PPCContext call = CallContext(ctx);
    call.f1.f64 = static_cast<double>(ms);
    MsToTick(call, base);
    return static_cast<int>(call.f1.f64);
}

// a player's notes in each turn, and before each, from their played chart's
// ticks
void CountTurnNotes(TugSong& song, int player, const std::vector<int>& ticks) {
    auto& notes = song.notes[player];
    auto& before = song.notes_before[player];
    notes.assign(song.turns.size(), 0);
    before.assign(song.turns.size(), 0);
    for (size_t t = 0; t < song.turns.size(); t++) {
        notes[t] = tug::NotesIn(ticks, song.turns[t].start, song.turns[t].end);
        before[t] = t ? before[t - 1] + notes[t - 1] : 0;
    }
}

// The song's two players' tracks, by the configs the game handed them out to
// (in order): -1 unless there are exactly two players on instruments
std::array<int32_t, 2> PlayerTracks(uint8_t* base) {
    std::array<int32_t, 2> tracks{-1, -1};
    const uint32_t list = guest::TrackConfigs(base);
    if (!list) return tracks;
    int found = 0;
    const uint32_t end = REX_LOAD_U32(list + guest::kTrackConfigsEnd);
    for (uint32_t c = REX_LOAD_U32(list + guest::kTrackConfigsBegin); c < end;
         c += guest::kTrackConfigSize) {
        const uint32_t type = REX_LOAD_U32(c + guest::kTrackConfigType);
        if (type >= kTrackNone || type == kTrackVocals) continue;
        if (found < 2) {
            tracks[found] = static_cast<int32_t>(REX_LOAD_U32(c + guest::kTrackConfigTrack));
        }
        found++;
    }
    if (found != 2) tracks = {-1, -1};
    return tracks;
}

// Plans the song's turns and takes each player's off-turn notes out of their
// track (every difficulty), between SongDB::SetupPracticeSections and the
// rest of SongDB::PostLoad
void PlanTug(PPCContext& ctx, uint8_t* base, uint32_t song_db) {
    const uint32_t song_data = REX_LOAD_U32(song_db + kSongDBSongData);
    TugSong song;
    song.song_data = song_data;
    song.tracks = PlayerTracks(base);
    std::vector<tug::Boundary> markers;
    {
        std::lock_guard lock(g_tug_mutex);
        if (const auto it = g_markers.find({song_data, song.tracks[0]}); it != g_markers.end()) {
            markers = it->second;
        }
        g_markers.clear();
    }
    if (song.tracks[0] < 0) {
        REXLOG_WARN("Tug of War: the song hasn't two players on instruments, so there are no turns");
        std::lock_guard lock(g_tug_mutex);
        g_tug = {};
        return;
    }

    // each player's notes before any go, and whether the reader set any note's
    // players mask (the markers' place in RB2's chart format)
    std::array<std::vector<int>, 2> ticks;
    int masked = 0;
    for (int p = 0; p < 2; p++) {
        const uint32_t list = PlayedList(base, song_data, song.tracks[p]);
        if (!list) continue;
        ticks[p] = NoteTicks(base, list);
        const uint32_t end = REX_LOAD_U32(list + kGemListGems + 4);
        for (uint32_t g = REX_LOAD_U32(list + kGemListGems); g < end; g += kGemSize) {
            const uint8_t players = REX_LOAD_U8(g + kGemPlayers);
            masked += players != 0 && players != kGemPlayersCoda ? 1 : 0;
        }
    }

    std::vector<tug::Boundary> sections;
    const uint32_t sections_end = REX_LOAD_U32(song_db + kSongDBPracticeSections + 4);
    for (uint32_t s = REX_LOAD_U32(song_db + kSongDBPracticeSections); s < sections_end;
         s += kPracticeSectionSize) {
        sections.push_back({static_cast<int32_t>(REX_LOAD_U32(s + kPracticeSectionStart)), -1});
    }
    song.turns = tug::PlanTurns(markers, sections, ticks);
    bool has_markers[2] = {false, false};
    for (const tug::Boundary& b : markers) has_markers[b.owner] = true;
    song.source = has_markers[0] && has_markers[1] ? "markers" : "sections";
    if (song.turns.empty()) {
        // every kTimeTurnMs up to the last note
        int last = INT_MIN;
        for (const auto& t : ticks) last = t.empty() ? last : std::max(last, t.back());
        std::vector<tug::Boundary> times{{0, -1}};
        for (float ms = kTimeTurnMs;; ms += kTimeTurnMs) {
            const int tick = CallMsToTick(ctx, base, ms);
            if (tick >= last || tick <= times.back().tick) break;
            times.push_back({tick, -1});
        }
        song.turns = tug::PlanTurns({}, times, ticks);
        song.source = "time";
    }
    if (song.turns.empty()) {
        REXLOG_WARN("Tug of War: the song is too short to take turns");
        std::lock_guard lock(g_tug_mutex);
        g_tug = {};
        return;
    }
    for (const tug::Turn& t : song.turns) {
        song.start_ms.push_back(t.start == INT_MIN ? -1e9f : CallTickToMs(ctx, base, t.start));
    }

    const bool shared = song.Shared();
    for (int p = 0; p < 2; p++) {
        if (shared) {
            // the whole chart, the same for both (the track's one difficulty)
            CountTurnNotes(song, p, ticks[p]);
            song.last_tick[p] = ticks[p].empty() ? INT_MIN : ticks[p].back();
            continue;
        }
        int removed = 0;
        for (const uint32_t list : TrackLists(base, song_data, song.tracks[p])) {
            removed += KeepTurns(base, list, song.turns, p);
        }
        const auto own = NoteTicks(base, PlayedList(base, song_data, song.tracks[p]));
        CountTurnNotes(song, p, own);
        song.last_tick[p] = own.empty() ? INT_MIN : own.back();
        REXLOG_INFO("Tug of War: player {} (track {}) keeps {} of {} notes ({} gone over every "
                    "difficulty)",
                    p + 1, song.tracks[p], own.size(), ticks[p].size(), removed);
    }
    if (shared) {
        REXLOG_WARN("Tug of War: the players share track {} (the song has too many tracks to clone "
                    "it), so both play its whole chart: the turns alternate and the meter counts "
                    "each player's hits in their own turns, but both highways show every note, "
                    "and overdrive, stars and the part's audio follow the whole chart",
                    song.tracks[0]);
    }
    std::string plan;
    for (size_t t = 0; t < song.turns.size(); t++) {
        plan += (t ? ", " : "") + std::to_string(song.turns[t].owner + 1) + "@" +
                std::to_string(static_cast<int>(std::max(song.start_ms[t], 0.0f) / 1000.0f)) + "s(" +
                std::to_string(song.notes[song.turns[t].owner][t]) + ")";
    }
    REXLOG_INFO("Tug of War: {} turns from {} ({} head-to-head markers; {} notes with a players "
                "mask): {}",
                song.turns.size(), song.source, markers.size(), masked, plan);
    std::lock_guard lock(g_tug_mutex);
    g_tug = std::move(song);
}

// Makes every overdrive phrase of the song an ordinary one. RB3 calls a phrase
// a unison when it spans two instrument groups among all the song's tracks
// (PhraseAnalyzer::PhraseData's constructor sets mUnison from its track types,
// whoever plays them), and shows "Unison Bonus" once two players' tracks are on
// it (CommonPhraseCapturer::HandlePhraseNote: SongDB::IsUnisonPhrase and
// IsMultiplayerPhrase). In a Tug of War only the turn's player has notes, so the
// bonus could never be won and the other player's icon showed it failed. As an
// ordinary phrase each player who plays their part of it gets its overdrive
// (CommonPhraseCapturer::OneTrackCompletedPhrase), as on a part's own phrase.
void ClearUnisons(uint8_t* base, uint32_t song_data) {
    const uint32_t analyzer = REX_LOAD_U32(song_data + kSongDataPhraseAnalyzer);
    if (!analyzer) return;
    int cleared = 0;
    const uint32_t end = REX_LOAD_U32(analyzer + kAnalyzerPhrases + 4);
    for (uint32_t p = REX_LOAD_U32(analyzer + kAnalyzerPhrases); p < end; p += kPhraseDataSize) {
        if (!REX_LOAD_U8(p + kPhraseDataUnison)) continue;
        REX_STORE_U8(p + kPhraseDataUnison, 0);
        cleared++;
    }
    REXLOG_INFO("Tug of War: {} unison phrases made ordinary overdrive phrases", cleared);
}

// the player (0 or 1) whose turns a Player plays by its track, or -1 (on a
// shared track too: Standings goes by slot order there)
int TurnsOf(uint8_t* base, uint32_t player) {
    std::lock_guard lock(g_tug_mutex);
    if (g_tug.turns.empty() || g_tug.Shared()) return -1;
    const int32_t track = static_cast<int32_t>(REX_LOAD_U32(player + kPlayerTrack));
    if (track == g_tug.tracks[0]) return 0;
    if (track == g_tug.tracks[1]) return 1;
    return -1;
}

bool TugShared() {
    std::lock_guard lock(g_tug_mutex);
    return !g_tug.turns.empty() && g_tug.Shared();
}

// where the song is, as a player's note tracking has it (Player::GetSongMs:
// the song stream's time, 0 while it loads)
float SongMs(const PPCContext& ctx, uint8_t* base, uint32_t player) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = player;
    Player__GetSongMs(call, base);
    return static_cast<float>(call.f1.f64);
}

// A turn as it's played. Its owner's hits in it count from the moment all
// their notes before it are judged (`counted`, `hits_before`: their hits
// then), whether they had none in between (their chart cut to their turns)
// or played along with the other's (a shared track's whole chart); once it's
// over, `hits` holds them. Game thread.
struct TurnPlay {
    bool started = false;
    bool counted = false;
    int hits_before = 0;
    bool over = false;
    int hits = -1;
};
std::vector<TurnPlay> g_turn_play;
// the turn the song is in: it only goes forward within a play-through (RB3
// rewinds the song a little on resuming from its pause menu, and its clock
// reads 0 while the stream seeks), back to -1 when the song starts over
int g_turn = -1;
// Game::Restart has just started the song over: the turns aren't followed
// until the song's clock is back before the second turn, in case it still
// reads the old place for a frame or two (logged, with how many readings
// that took)
bool g_turns_restarted = false;
int g_restart_readings = 0;

// the hits in turn t of its owner, standing at `s` now, kept to the turn's
// notes (a judgement or two past it may have landed by the time it's read)
int HitsInTurn(const TurnPlay& play, const Standing& s, int notes) {
    if (!play.counted) return 0;
    return std::clamp(s.hits - play.hits_before, 0, notes);
}

// Follows the song through its turns: a turn starts when the song reaches it
// and is over once its owner's notes in it are all judged, or kTurnOverMs into
// the next (late judgements of a turn's last notes land after the next starts).
// With `song_over`, every turn started is over. The song going back (a resume
// from the pause menu rewinds it) changes nothing: turns over stay over, and
// the song stays in the turn it reached. Only a new set of turns (a new song)
// or ForgetTurnsPlayed (Game::Restart) starts them afresh.
void FollowTurns(const PPCContext& ctx, uint8_t* base, const std::vector<Standing>& standings,
                 bool song_over) {
    const Standing* owner[2] = {nullptr, nullptr};
    for (const Standing& s : standings) {
        if (s.turns_of == 0 || s.turns_of == 1) owner[s.turns_of] = &s;
    }
    if (!owner[0] || !owner[1]) return;
    const float now = SongMs(ctx, base, owner[0]->player);
    std::lock_guard lock(g_tug_mutex);
    const TugSong& song = g_tug;
    if (song.turns.empty()) return;
    const size_t count = song.turns.size();
    if (g_turn_play.size() != count) {
        // a new song, or the song started over (ForgetTurnsPlayed)
        g_turn_play.assign(count, {});
        g_turn = -1;
    }
    if (g_turns_restarted && !song_over) {
        g_restart_readings++;
        if (count > 1 && now >= song.start_ms[1]) {
            if (g_restart_readings == 1) {
                REXLOG_INFO("Tug of War: the song's clock reads {:.0f} ms after the (re)start; "
                            "waiting for it to go back",
                            now);
            }
            return;
        }
        REXLOG_INFO("Tug of War: following the turns from {:.0f} ms, reading {} after the "
                    "(re)start",
                    now, g_restart_readings);
        g_turns_restarted = false;
    }

    int current = 0;
    for (size_t t = 1; t < count; t++) {
        if (song.start_ms[t] <= now) current = static_cast<int>(t);
    }
    current = std::max(current, g_turn);  // never back (a rewind, a seek's 0)
    for (int t = 0; t <= current; t++) g_turn_play[t].started = true;
    for (size_t t = 0; t < count; t++) {
        TurnPlay& play = g_turn_play[t];
        if (play.over) continue;
        const int who = song.turns[t].owner;
        const Standing& s = *owner[who];
        const int before = song.notes_before[who][t];
        const int notes = song.notes[who][t];
        if (!play.counted && s.notes >= before) {
            play.counted = true;
            play.hits_before = s.hits;
        }
        if (!play.started) continue;
        const bool next_started = t + 1 < count && g_turn_play[t + 1].started;
        const bool judged = s.notes >= before + notes;
        if (song_over || (next_started && (judged || now >= song.start_ms[t + 1] + kTurnOverMs))) {
            play.over = true;
            play.hits = HitsInTurn(play, s, notes);
            REXLOG_INFO("Tug of War: turn {} (player {}, slot {}) over: {} of {} notes", t + 1,
                        who + 1, s.slot, play.hits, notes);
        }
    }
    g_turn = current;
}

// the turns, as followed, for the harness (state's tug)
void PublishTug(const std::vector<Standing>& standings) {
    const Standing* owner[2] = {nullptr, nullptr};
    for (const Standing& s : standings) {
        if (s.turns_of == 0 || s.turns_of == 1) owner[s.turns_of] = &s;
    }
    if (!owner[0] || !owner[1]) return;
    band3::test::TugState out;
    {
        std::lock_guard lock(g_tug_mutex);
        const TugSong& song = g_tug;
        if (song.turns.empty() || g_turn_play.size() != song.turns.size()) return;
        out.source = song.source;
        out.turn = g_turn;
        for (size_t t = 0; t < song.turns.size(); t++) {
            const int who = song.turns[t].owner;
            band3::test::TugTurn turn;
            turn.slot = owner[who]->slot + 1;
            turn.start_ms = static_cast<int>(std::max(song.start_ms[t], 0.0f));
            turn.notes = song.notes[who][t];
            turn.other_notes = song.notes[1 - who].empty() ? 0 : song.notes[1 - who][t];
            turn.hits = g_turn_play[t].over ? g_turn_play[t].hits : -1;
            out.turns.push_back(turn);
        }
    }
    const double position = MeterNow(standings, false);
    out.meter = ShownLeftToRight(standings, position);
    const int leader = tug::MeterLeader(position);
    out.meter_slot = leader < 0 ? 0 : owner[leader]->slot + 1;
    band3::test::GameState::Get().SetTug(std::move(out));
}

// the turns played, forgotten: the song starts over (Game::Restart), and its
// clock may read the old place for a moment
void ForgetTurnsPlayed() {
    std::lock_guard lock(g_tug_mutex);
    g_turn_play.clear();
    g_turn = -1;
    g_turns_restarted = true;
    g_restart_readings = 0;
}

void ForgetTug() {
    std::lock_guard lock(g_tug_mutex);
    g_tug = {};
    g_markers.clear();
    g_turn_play.clear();
    g_turn = -1;
    g_turns_restarted = false;
    g_restart_readings = 0;
}

}  // namespace

// Tug of War: the meter ---------------------------------------------------------
//
// After each turn the meter moves toward whoever did better, this turn's
// player or the other in their turn before it, by the shares of their turns'
// notes they hit (head_to_head_tug.h has the rule). It's drawn between the two
// highways, above their strikelines where the gap between them is widest
// before the game's popups: TUG OF WAR over a rope of kRopeLength bars with a
// ring on the bar nearest the meter, in the track panel's font. The left
// highway's track holds it (its labels sit in a plane facing the camera, about
// 23 pixels a unit at 1600x900, x across and z up, the highway's middle at x
// 0), centred kMeterX to its right. The track panel's own left-right meter,
// Battle of the Bands' applause_meter.grp (TrackPanelDir::SetupApplauseMeter),
// was the first choice, but shown it draws only the two bands' icons (black
// squares here): RB3's trackpanel.milo has no meter in its applause_meter.
// Whoever's turn it is has YOUR TURN over their readout. Since the gauge
// (below), the rope shows only on the CRT stream and in VR (RopeDrawn).

namespace {

// the meter's labels, in the left player's track's meters.grp: its title and
// the rope; and over each player's readout, in their own track, YOUR TURN
constexpr const char* kTitleLabel = "band3_tug_title.lbl";
constexpr const char* kRopeLabel = "band3_tug_rope.lbl";
constexpr const char* kTurnLabel = "band3_tug_turn.lbl";
// where the rope sits from the left track's middle, across and up, and the
// title over it; in the labels' units
constexpr float kMeterX = 15.6f;
constexpr float kMeterZ = 7.0f;
constexpr float kTitleZ = 8.4f;
constexpr int kRopeLength = 25;  // bars, an odd number, so one is the centre
// YOUR TURN, over the readout (kReadoutLeft and kReadoutRight)
constexpr float kTurnX = 12.5f;
constexpr float kTurnZ = 1.0f;
// RndText::Alignment: kMiddleCenter
constexpr int kAlignMiddleCenter = 0x22;

// The text rope and its title are drawn only where band3's gauge (an ImGui
// overlay on the window, head_to_head_gauge.h) can't be seen: the MiSTer
// stream (crt_output) sends the native renderer's picture, and VR (vr) places
// pieces of the game's own HUD in the headset, the rope among them
bool RopeDrawn() { return REXCVAR_GET(crt_output) || REXCVAR_GET(vr); }

// the results of the turns played so far: those over, and with `pending` the
// one being played as it stands (its owner's hits in it so far)
std::vector<tug::TurnResult> TurnResults(const std::vector<Standing>& standings, bool pending) {
    std::vector<tug::TurnResult> results;
    std::lock_guard lock(g_tug_mutex);
    const TugSong& song = g_tug;
    if (g_turn_play.size() != song.turns.size()) return results;
    for (size_t t = 0; t < song.turns.size(); t++) {
        const TurnPlay& play = g_turn_play[t];
        const int who = song.turns[t].owner;
        const int notes = song.notes[who][t];
        if (play.over) {
            results.push_back({who, play.hits, notes});
            continue;
        }
        if (!pending || !play.started) continue;
        for (const Standing& s : standings) {
            if (s.turns_of == who) results.push_back({who, HitsInTurn(play, s, notes), notes});
        }
    }
    return results;
}

// the player on the left (the first in slot order) and right
std::pair<const Standing*, const Standing*> Sides(const std::vector<Standing>& standings) {
    if (standings.size() != 2) return {nullptr, nullptr};
    return {&standings[0], &standings[1]};
}

// the meter as drawn, -1 at the left player's end to 1 at the right's
double ShownLeftToRight(const std::vector<Standing>& standings, double position) {
    const auto [left, right] = Sides(standings);
    const double shown = tug::MeterShown(position);  // toward player 1 is positive
    return left && left->turns_of == 1 ? -shown : shown;
}

std::string Fixed(float value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", value);
    return text;
}

// a label of the meter: made, aligned, placed, written
std::string MeterLabelScript(const char* label, int align, float x, float z, const char* size,
                             const std::string& text) {
    const std::string l = label;
    return TrackLabelScript(l, "600", size) + " {" + l + " set alignment " + std::to_string(align) +
           "} {" + l + " set_local_pos " + Fixed(x) + " 0 " + Fixed(z) + "} {" + l +
           " set_showing 1} {" + l + " set_token_fmt " + std::string(kTextToken) + " " + text + "}";
}

const std::vector<std::string>& TugLabels() {
    static const std::vector<std::string> labels = {kTitleLabel, kRopeLabel, kTurnLabel};
    return labels;
}

double MeterNow(const std::vector<Standing>& standings, bool pending) {
    return tug::MeterAfter(TurnResults(standings, pending));
}

std::string TugHudScript(const std::vector<Standing>& standings) {
    const auto [left, right] = Sides(standings);
    if (!left) return "";
    int turn_slot = -1;
    {
        std::lock_guard lock(g_tug_mutex);
        if (g_turn >= 0 && static_cast<size_t>(g_turn) < g_tug.turns.size()) {
            const int who = g_tug.turns[g_turn].owner;
            for (const Standing& s : standings) {
                if (s.turns_of == who) turn_slot = s.slot;
            }
        }
    }
    std::string script;
    for (const Standing* s : {left, right}) {
        script += ReadoutScript(*s, s == left, ReadoutText(*s));
        const std::string l = kTurnLabel;
        script += " {with {find_obj $d track_" + std::to_string(s->slot) + "} " +
                  MeterLabelScript(kTurnLabel, s == left ? kAlignMiddleRight : kAlignMiddleLeft,
                                   s == left ? -kTurnX : kTurnX, kTurnZ, "1.0", "\"YOUR TURN\"") +
                  " {" + l + " set_showing " + (s->slot == turn_slot ? "1" : "0") + "}}";
    }
    // The rope: a bar for each step, the ring on the step nearest the meter.
    // Only where band3's gauge (drawn over the window by the UI thread) can't
    // be seen: the CRT stream and VR take the game's own picture and HUD, and
    // the rope is a label in it. Elsewhere it's hidden (it may be left from
    // an earlier song, or the settings changed).
    const std::string track = " {with {find_obj $d track_" + std::to_string(left->slot) + "} ";
    if (!RopeDrawn()) {
        script += track + "{if {exists " + std::string(kTitleLabel) + "} {" + kTitleLabel +
                  " set_showing 0}} {if {exists " + kRopeLabel + "} {" + kRopeLabel +
                  " set_showing 0}}}";
        return script;
    }
    const double shown = ShownLeftToRight(standings, MeterNow(standings, false));
    const int half = kRopeLength / 2;
    std::string rope(kRopeLength, '|');
    rope[static_cast<size_t>(half + std::lround(shown * half))] = 'O';
    script += track +
              MeterLabelScript(kTitleLabel, kAlignMiddleCenter, kMeterX, kTitleZ, "0.9",
                               "\"TUG OF WAR\"") +
              " " +
              MeterLabelScript(kRopeLabel, kAlignMiddleCenter, kMeterX, kMeterZ, "1.6",
                               "\"" + rope + "\"") +
              "}";
    return script;
}

std::string MeterResultScript(const std::vector<Standing>& standings) {
    const auto [left, right] = Sides(standings);
    if (!left) return "";
    const double position = MeterNow(standings, true);
    if (tug::MeterLeader(position) < 0) return "\"The meter ended dead centre\"";
    const double shown = ShownLeftToRight(standings, position);
    const int percent = std::max(1, static_cast<int>(std::lround(std::fabs(shown) * 100.0)));
    const Standing* toward = shown < 0 ? left : right;
    return "{sprint \"The meter ended toward \" " + NameScript(toward->slot, toward == left ? 1 : 2) +
           " \": " + std::to_string(percent) + "%\"}";
}

// The gauge --------------------------------------------------------------------
//
// band3's gauge between the highways (head_to_head_gauge.h), drawn by the UI
// thread over the window, takes a snapshot from here each frame. Where it goes
// comes from the game: a label with no text (kAnchorLabel) in the left
// player's track, at the rope's place in either mode, whose draw
// (UILabel::DrawShowing, mouse_hover.cpp) says where on the picture the
// track's camera put it, in whatever layout the window has; the readouts'
// draws do the same for the gems beside them. Shown while the song is played:
// not over, not paused (Game::UpdatePausedState: RB3's pause menu, a dropped
// controller's, band3's pause menu), its own screen up (game_screen), and the
// rope's place drawn in the last few frames (the highways up).

namespace gauge = band3::head_to_head::gauge;

// the rope's place counts as on screen this many frames after its last draw
constexpr uint64_t kAnchorFrames = 8;

// the labels the gauge watches, and the script variables their objects are
// looked up into
enum GaugeLabel { kGaugeAnchor, kGaugeLeftReadout, kGaugeRightReadout, kGaugeLabels };
constexpr const char* kGaugeVariables[kGaugeLabels] = {
    "band3_h2h_gauge_anchor", "band3_h2h_gauge_left", "band3_h2h_gauge_right"};
// their guest addresses as last looked up; written on the game thread, read by
// the draw hook (the game thread too)
std::atomic<uint32_t> g_gauge_labels[kGaugeLabels] = {};
// where each was last drawn on the picture, and in which of RunFrame's frames
struct DrawnLabel {
    gauge::UvBox box;
    uint64_t frame = 0;
    bool seen = false;
};
DrawnLabel g_gauge_drawn[kGaugeLabels];
uint64_t g_gauge_frame = 0;

// the snapshot as the game thread keeps it, handed to gauge::TheFeed()
gauge::Snapshot g_gauge;
// the last figures found the band not two players: hidden until they are
bool g_gauge_no_players = false;
// the players' names, as last read for these band slots (0-3)
std::array<int, 2> g_gauge_name_slots{-1, -1};
std::array<std::string, 2> g_gauge_names;

// the mark at the rope's place, in the left player's track, and the gauge's
// labels looked up into kGaugeVariables
std::string GaugeScript(const std::vector<Standing>& standings) {
    const auto [left, right] = Sides(standings);
    if (!left) return "";
    const std::string l = kAnchorLabel;
    const std::string left_track = "{find_obj $d track_" + std::to_string(left->slot) + "}";
    const std::string right_track = "{find_obj $d track_" + std::to_string(right->slot) + "}";
    return " {with " + left_track + " " + TrackLabelScript(l, "600", "1.6") + " {" + l +
           " set alignment " + std::to_string(kAlignMiddleCenter) + "} {" + l + " set_local_pos " +
           Fixed(kMeterX) + " 0 " + Fixed(kMeterZ) + "} {" + l + " set_showing 1}}" + " {set $" +
           kGaugeVariables[kGaugeAnchor] + " {find_obj " + left_track + " " + l + "}}" + " {set $" +
           kGaugeVariables[kGaugeLeftReadout] + " {find_obj " + left_track + " " + kReadoutLabel +
           "}}" + " {set $" + kGaugeVariables[kGaugeRightReadout] + " {find_obj " + right_track +
           " " + kReadoutLabel + "}}";
}

// a script variable's DataNode (DataVariable: value +0, type +4), or 0
uint32_t VariableNode(PPCContext& ctx, uint8_t* base, const char* name) {
    PPCContext call = CallContext(ctx);
    const uint32_t symbol = band3::Symbol(call, base, name).value(base);
    call = CallContext(ctx);
    call.r3.u64 = symbol;
    DataVariable(call, base);
    return call.r3.u32;
}

// the object a script variable holds, or 0
uint32_t ObjectVariable(PPCContext& ctx, uint8_t* base, const char* name) {
    const uint32_t node = VariableNode(ctx, base, name);
    if (!node || REX_LOAD_U32(node + 4) != band3::kDataObject) return 0;
    return REX_LOAD_U32(node);
}

// the text a script variable holds (a string: a DataArray whose first word
// points at it; a symbol: the text itself), or ""
std::string StringVariable(PPCContext& ctx, uint8_t* base, const char* name) {
    const uint32_t node = VariableNode(ctx, base, name);
    if (!node) return "";
    const uint32_t type = REX_LOAD_U32(node + 4);
    uint32_t text = 0;
    if (type == band3::kDataSymbol) {
        text = REX_LOAD_U32(node);
    } else if (type == band3::kDataString) {
        const uint32_t array = REX_LOAD_U32(node);
        text = array ? REX_LOAD_U32(array) : 0;
    }
    return text ? rex::memory::GuestPtr<const char*>(base, text) : "";
}

// The players' names as the results give them (NameScript: the profile's,
// else Player 1 / Player 2 by place), read again only when the band slots
// change (a new song) or the last read found none
void ReadGaugeNames(PPCContext& ctx, uint8_t* base, const Standing& left, const Standing& right) {
    const std::array<int, 2> slots{left.slot, right.slot};
    if (slots == g_gauge_name_slots && !g_gauge_names[0].empty() && !g_gauge_names[1].empty()) {
        return;
    }
    band3::RunScriptInMainDir(ctx, base,
                              "{do {set $band3_h2h_gauge_name_0 " + NameScript(left.slot, 1) +
                                  "} {set $band3_h2h_gauge_name_1 " + NameScript(right.slot, 2) +
                                  "}}");
    for (int i = 0; i < 2; i++) {
        std::string name =
            StringVariable(ctx, base, i ? "band3_h2h_gauge_name_1" : "band3_h2h_gauge_name_0");
        g_gauge_names[i] = name.empty() ? "Player " + std::to_string(i + 1) : std::move(name);
    }
    g_gauge_name_slots = slots;
}

// the turn being played: its index (-1 none), the count, its owner (0 or 1;
// -1 none), and how many are over
struct TurnNow {
    int turn = -1, turns = 0, owner = -1;
    uint32_t over = 0;
};
TurnNow CurrentTurn() {
    TurnNow now;
    std::lock_guard lock(g_tug_mutex);
    now.turns = static_cast<int>(g_tug.turns.size());
    if (g_turn >= 0 && g_turn < now.turns) {
        now.turn = g_turn;
        now.owner = g_tug.turns[static_cast<size_t>(g_turn)].owner;
    }
    for (const TurnPlay& play : g_turn_play) now.over += play.over ? 1 : 0;
    return now;
}

// the snapshot to the UI thread, and with `harness` to the harness's state
void PublishGauge(bool harness) {
    gauge::TheFeed().Set(g_gauge);
    if (!harness) return;
    band3::test::GaugeState out;
    out.show = g_gauge.show;
    out.hidden = g_gauge.hidden;
    out.mode = gauge::ModeName(g_gauge.mode);
    out.lean = g_gauge.lean;
    out.title = g_gauge.title;
    out.sub = g_gauge.sub;
    out.turn = g_gauge.turn;
    out.turns = g_gauge.turns;
    out.playing_slot = g_gauge.playing >= 0 ? g_gauge.sides[size_t(g_gauge.playing)].slot : 0;
    out.turns_over = g_gauge.turns_over;
    out.anchored = g_gauge.anchored;
    out.anchor_u = g_gauge.anchor.u;
    out.anchor_v = g_gauge.anchor.v;
    for (size_t i = 0; i < 2; i++) {
        const gauge::Side& side = g_gauge.sides[i];
        out.names[i] = side.name;
        out.readouts[i] = side.readout;
        out.readout_boxes[i] = {side.readout_box.u0, side.readout_box.v0, side.readout_box.u1,
                                side.readout_box.v1};
    }
    out.rope = RopeDrawn();
    band3::test::GameState::Get().SetGauge(std::move(out));
}

// hidden for `why`, handed on if that's news
void Hide(const char* why) {
    if (!g_gauge.show && g_gauge.hidden == why) return;
    g_gauge.show = false;
    g_gauge.hidden = why;
    PublishGauge(true);
}

// RunFrame calls this or GaugeFrame once a frame
void HideGauge(const char* why) {
    g_gauge_frame++;
    Hide(why);
}

// the labels the gauge watches, forgotten: the next figures look them up
// again (a song's labels can be freed with its track panel, and another
// object made at the same address)
void ForgetGaugeLabels() {
    for (int i = 0; i < kGaugeLabels; i++) {
        g_gauge_labels[i] = 0;
        g_gauge_drawn[i].seen = false;
    }
}

void NewGaugeSong(bool restart) {
    const uint32_t song = g_gauge.song + 1;
    g_gauge = {};
    g_gauge.song = song;
    g_gauge.hidden = "starting";
    g_gauge_no_players = false;
    ForgetGaugeLabels();
    if (!restart) g_gauge_name_slots = {-1, -1};
    PublishGauge(true);
}

void GaugeFrame(PPCContext& ctx, uint8_t* base, band3::head_to_head::Kind kind,
                const std::vector<Standing>* standings) {
    using band3::head_to_head::Kind;
    g_gauge_frame++;
    bool harness = false;
    if (standings) {
        // the figures, with the readouts'
        harness = true;
        const auto [left, right] = Sides(*standings);
        g_gauge_no_players = !left;
        if (!left) return Hide("no_players");
        for (int i = 0; i < kGaugeLabels; i++) {
            const uint32_t label = ObjectVariable(ctx, base, kGaugeVariables[i]);
            if (g_gauge_labels[i].exchange(label) != label) {
                // another object: where the last one drew says nothing of it
                g_gauge_drawn[i].seen = false;
                REXLOG_INFO("Head to Head: the gauge watches {} at {:08X}", kGaugeVariables[i], label);
            }
        }
        ReadGaugeNames(ctx, base, *left, *right);
        g_gauge.mode = kind == Kind::kTug ? gauge::Mode::kTug : gauge::Mode::kDuel;
        const Standing* sides[2] = {left, right};
        for (size_t i = 0; i < 2; i++) {
            gauge::Side& side = g_gauge.sides[i];
            side.name = g_gauge_names[i];
            side.slot = sides[i]->slot + 1;
            side.accuracy = sides[i]->Accuracy();
            side.notes = sides[i]->notes;
        }
        g_gauge.turn = g_gauge.turns = 0;
        g_gauge.playing = -1;
        g_gauge.turns_over = 0;
        if (kind == Kind::kTug) {
            // the meter as the rope drew it: the turns over so far
            g_gauge.lean = ShownLeftToRight(*standings, MeterNow(*standings, false));
            const TurnNow now = CurrentTurn();
            g_gauge.turns = now.turns;
            g_gauge.turn = now.turn + 1;
            g_gauge.turns_over = now.over;
            for (int i = 0; i < 2; i++) {
                if (now.owner >= 0 && sides[i]->turns_of == now.owner) g_gauge.playing = i;
            }
        }
        gauge::Finish(g_gauge);
    }
    // the last figures' failure holds between them (the frames without
    // standings would show the figures from before)
    if (g_gauge_no_players) return Hide("no_players");
    if (g_gauge.mode == gauge::Mode::kNone) return Hide("starting");

    // where the game last drew the rope's place and the readouts
    const auto recent = [](const DrawnLabel& d) {
        return d.seen && g_gauge_frame - d.frame <= kAnchorFrames;
    };
    g_gauge.anchored = recent(g_gauge_drawn[kGaugeAnchor]);
    if (g_gauge.anchored) g_gauge.anchor = g_gauge_drawn[kGaugeAnchor].box.Centre();
    for (size_t i = 0; i < 2; i++) {
        const DrawnLabel& d = g_gauge_drawn[kGaugeLeftReadout + i];
        g_gauge.sides[i].readout = recent(d);
        if (g_gauge.sides[i].readout) g_gauge.sides[i].readout_box = d.box;
    }

    const char* why = "";
    if (band3::song_pause::Paused()) {
        why = "paused";
    } else if (!band3::song_pause::OnGameplayScreen(base)) {
        why = "screen";
    } else if (!g_gauge.anchored) {
        why = "no_anchor";
    }
    const bool show = !*why;
    harness = harness || show != g_gauge.show || g_gauge.hidden != why;
    g_gauge.show = show;
    g_gauge.hidden = why;
    PublishGauge(harness);
}

}  // namespace

bool band3::head_to_head::GaugeWatches(uint32_t label) {
    if (!label) return false;
    for (const auto& watched : g_gauge_labels) {
        if (watched.load(std::memory_order_relaxed) == label) return true;
    }
    return false;
}

void band3::head_to_head::OnGaugeLabelDrawn(uint32_t label, float u0, float v0, float u1, float v1) {
    for (int i = 0; i < kGaugeLabels; i++) {
        if (g_gauge_labels[i].load(std::memory_order_relaxed) != label) continue;
        if (!g_gauge_drawn[i].seen) {
            REXLOG_INFO("Head to Head: the gauge sees {} drawn at {:.3f},{:.3f} to {:.3f},{:.3f}",
                        kGaugeVariables[i], u0, v0, u1, v1);
        }
        g_gauge_drawn[i] = {{u0, v0, u1, v1}, g_gauge_frame, true};
    }
}

bool band3::head_to_head::TakingTurns() { return Mode() == Kind::kTug; }

// SongParser::OnMidiMessageGemOn(tick, pitch, velocity): a note-on on an
// instrument track (5-lane guitar, bass, drums, keys). In a Tug of War the
// head-to-head markers are kept by track.
extern "C" REX_FUNC(SongParser__OnMidiMessageGemOn) {
    const uint32_t pitch = ctx.r5.u32 & 0xFF;
    if ((pitch == kPlayer1Marker || pitch == kPlayer2Marker) && (ctx.r6.u32 & 0xFF) != 0 &&
        band3::head_to_head::Mode() == band3::head_to_head::Kind::kTug) {
        const uint32_t parser = ctx.r3.u32;
        const uint32_t song_data = REX_LOAD_U32(parser + kParserSink);
        const int32_t track = static_cast<int32_t>(REX_LOAD_U32(parser + kParserTrack));
        std::lock_guard lock(g_tug_mutex);
        g_markers[{song_data, track}].push_back(
            {ctx.r4.s32, pitch == kPlayer1Marker ? 0 : 1});
    }
    __imp__SongParser__OnMidiMessageGemOn(ctx, base);
}

// SongDB::PostLoad(DataEventList*): ParseEvents (the song's end and coda),
// SetupPhrases (overdrive and solo phrases, by note index), DisableCodaGems,
// RunMultiplayerAnalyzer (base scores, star thresholds), SetupPracticeSections;
// TU5's (0x82687998) is those five calls and nothing else. In a Tug of War the
// practice sections come first, and the off-turn notes go before the rest is
// built on what's left; there are no unison phrases. Not a hook before
// SetupPhrases keeping the original: SetupPracticeSections appends to the
// sections it has (its vector isn't cleared), so it can't run twice.
// Two-lane charts (two_lanes.cpp) are made before any of it, in every mode.
extern "C" REX_FUNC(SongDB__PostLoad) {
    band3::two_lanes::OnSongLoaded(ctx, base, REX_LOAD_U32(ctx.r3.u32 + kSongDBSongData));
    const uint32_t song_db = ctx.r3.u32;
    if (band3::head_to_head::Mode() != band3::head_to_head::Kind::kTug) {
        PPCContext after = ctx;
        __imp__SongDB__PostLoad(ctx, base);
        band3::blitz::OnSongReady(after, base, song_db);
        return;
    }
    PPCContext call = CallContext(ctx);
    call.r3.u64 = song_db;
    call.r4.u64 = ctx.r4.u32;
    SongDB__ParseEvents(call, base);
    call = CallContext(ctx);
    call.r3.u64 = song_db;
    SongDB__SetupPracticeSections(call, base);
    PlanTug(ctx, base, song_db);
    ClearUnisons(base, REX_LOAD_U32(song_db + kSongDBSongData));
    for (auto step : {SongDB__SetupPhrases, SongDB__DisableCodaGems, SongDB__RunMultiplayerAnalyzer}) {
        call = CallContext(ctx);
        call.r3.u64 = song_db;
        step(call, base);
    }
}

// SongDB::NextPhraseIndexAfter(track, index): the track's next overdrive phrase
// (SongDB::SetupCommonPhrasesForTrack, as it numbers each note's phrase).
// SetupCommonPhrasesForTrack walks the notes up to each phrase's start with no
// check for the chart's end, so with a player's later turns gone a phrase past
// their last note would walk off it: in a Tug of War a player's track has no
// phrases after their last note.
extern "C" REX_FUNC(SongDB__NextPhraseIndexAfter) {
    const uint32_t song_db = ctx.r3.u32;
    const int32_t track = ctx.r4.s32;
    __imp__SongDB__NextPhraseIndexAfter(ctx, base);
    const int32_t index = ctx.r3.s32;
    if (index >= 0 && band3::blitz::PhrasePastNotes(base, song_db, track, index)) {
        ctx.r3.s64 = -1;
        return;
    }
    if (index < 0 || band3::head_to_head::Mode() != band3::head_to_head::Kind::kTug) return;
    int32_t last = INT_MAX;
    {
        std::lock_guard lock(g_tug_mutex);
        if (g_tug.turns.empty() || g_tug.tracks[0] == g_tug.tracks[1]) return;
        for (int p = 0; p < 2; p++) {
            if (g_tug.tracks[p] == track) last = g_tug.last_tick[p];
        }
    }
    if (last == INT_MAX) return;
    const uint32_t analyzer =
        REX_LOAD_U32(REX_LOAD_U32(song_db + kSongDBSongData) + kSongDataPhraseAnalyzer);
    const uint32_t phrase = REX_LOAD_U32(analyzer + kAnalyzerRawPhrases) + index * kRawPhraseSize;
    if (static_cast<int32_t>(REX_LOAD_U32(phrase + kRawPhraseStart)) > last) ctx.r3.s64 = -1;
}

// SongData::RestoreTrackFromBackup(track): drums and keys tracks are put back
// from a copy made at load (a disco flip or keys overlap setting changed, a
// player joined mid-song); a Tug of War's player keeps only their turns
extern "C" REX_FUNC(SongData__RestoreTrackFromBackup) {
    const uint32_t song_data = ctx.r3.u32;
    const int32_t track = ctx.r4.s32;
    __imp__SongData__RestoreTrackFromBackup(ctx, base);
    if (band3::head_to_head::Mode() != band3::head_to_head::Kind::kTug) return;
    std::lock_guard lock(g_tug_mutex);
    if (g_tug.song_data != song_data || g_tug.turns.empty() || g_tug.tracks[0] == g_tug.tracks[1]) {
        return;
    }
    for (int p = 0; p < 2; p++) {
        if (g_tug.tracks[p] != track) continue;
        int removed = 0;
        for (const uint32_t list : TrackLists(base, song_data, track)) {
            removed += KeepTurns(base, list, g_tug.turns, p);
        }
        REXLOG_INFO("Tug of War: track {} put back from its copy; {} off-turn notes gone again",
                    track, removed);
    }
}
