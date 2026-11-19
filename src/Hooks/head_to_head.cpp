#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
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

// the locale token whose text is its one argument, for labels band3 writes
// (Locale::Localize's fallback, FallbackName)
constexpr std::string_view kTextToken = "band3_h2h_text";
constexpr const char* kTextFormat = "%s";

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
    if (token == kTextToken) return kTextFormat;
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

namespace {

constexpr uint32_t kTheBandUserMgr = 0x82E023B8;  // BandUserMgr*
constexpr int kSlots = 4;

// BandUser: mTrackType +16, mPreferredScoreType +28 (SelectPartImpl sets it:
// real_drum for Pro Drums, drum for Drums)
constexpr uint32_t kBandUserTrackType = 16;
constexpr uint32_t kBandUserPreferredScoreType = 28;
// TrackType
constexpr uint32_t kTrackDrum = 0;
constexpr uint32_t kTrackVocals = 3;
constexpr uint32_t kTrackNone = 10;  // and above: none, pending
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

// `user` may pick `part` in head to head: not vocals, not as a third player,
// and once the other player has settled on a part (their slot isn't in a
// part-unresolved state, as OvershellPartSelectProvider::IsActive asks), only
// theirs
bool PartAllowed(const PPCContext& ctx, uint8_t* base, uint32_t overshell, uint32_t user,
                 const Part& part) {
    if (part.type == kTrackVocals) return false;
    if (!overshell) return true;
    const uint32_t end = REX_LOAD_U32(overshell + kOvershellSlots + 4);
    int others = 0;
    for (uint32_t s = REX_LOAD_U32(overshell + kOvershellSlots); s < end; s += 4) {
        const uint32_t slot = REX_LOAD_U32(s);
        PPCContext call = CallContext(ctx);
        call.r3.u64 = slot;
        OvershellSlot__GetUser(call, base);
        const uint32_t other = call.r3.u32;
        if (!other || other == user) continue;
        others++;
        const uint32_t state = REX_LOAD_U32(slot + kSlotState);
        if (!state) continue;
        call = CallContext(ctx);
        call.r3.u64 = state;
        OvershellSlotState__IsPartUnresolved(call, base);
        if (call.r3.u32 & 0xFF) continue;
        const Part theirs = PickedPart(base, other);
        if (theirs.type < kTrackNone && !(theirs == part)) return false;
    }
    // a third player (the band was bigger before head to head was picked)
    return others < 2;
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

bool band3::head_to_head::BandFull(PPCContext& ctx, uint8_t* base) {
    if (!Active()) return false;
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

// A player's part list on Deluxe (a script's rows, which Deluxe's functions
// tell it by, such as dx_track_label) gets the parts they can't pick dimmed,
// the rest not. Its DataProvider keeps what's dimmed through its next rows
// (set_data), so once out of head to head a list dimmed in it is undimmed.
void band3::head_to_head::OnSlotUpdateView(PPCContext& ctx, uint8_t* base, uint32_t slot) {
    static std::vector<uint32_t> dimmed;  // the slots whose lists were dimmed; game thread
    const auto was_dimmed = std::find(dimmed.begin(), dimmed.end(), slot);
    const bool active = Active();
    if (!active && was_dimmed == dimmed.end()) return;
    const uint32_t state = REX_LOAD_U32(slot + kSlotState);
    if (!state || REX_LOAD_U32(state + kStateId) != kState_ChoosePart) return;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = slot;
    OvershellSlot__GetUser(call, base);
    const uint32_t user = call.r3.u32;
    const uint32_t overshell = REX_LOAD_U32(slot + kSlotOvershell);
    std::string script = "{if {exists dx_track_label}";
    for (const PartToken& t : kPartTokens) {
        const bool dim = active && !PartAllowed(ctx, base, overshell, user, t.part);
        script += dim ? " {choose_part.lst dim_data " : " {choose_part.lst undim_data ";
        script += t.token;
        script += '}';
    }
    script += " {choose_part.lst refresh}}";
    band3::RunScriptWithThis(ctx, base, slot, script);
    if (active && was_dimmed == dimmed.end()) dimmed.push_back(slot);
    if (!active) dimmed.erase(was_dimmed);
}

// OvershellSlot::SelectPartImpl(TrackType, bool harmony, bool pro_drums): the
// part list's pick (SelectPart, SelectDrumPart, SelectVocalPart). A part the
// player can't have in head to head isn't taken: the list stays up.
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

namespace {

constexpr uint32_t kTheGame = 0x82E02128;  // Game*
// Game: its Band* +0xDC; Band: mActivePlayers (vector<Player*>) +0x2C
constexpr uint32_t kGameBand = 0xDC;
constexpr uint32_t kBandActivePlayers = 0x2C;
// Player: mQuarantined (dropped out mid-song) +0x230, mUser (BandUser*)
// +0x260, mEnabledState +0x280 (kPlayerEnabled 0; Player::CheckCrowdFailure)
constexpr uint32_t kPlayerQuarantined = 0x230;
constexpr uint32_t kPlayerUser = 0x260;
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
// the results screen has had its winner line
bool g_results_shown = false;

using band3::head_to_head::Result;
using band3::head_to_head::Standing;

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

// one player's readout, accuracy over score: made in their gem track the first
// time, then placed (a track can be either side from one song to the next)
// and written
std::string ReadoutScript(const Standing& s, bool left) {
    const std::string l = kReadoutLabel;
    return " {with {find_obj $d track_" + std::to_string(s.slot) + "} {if {! {exists " + l +
           "}} {new BandLabel " + l + "} {" + l + " set resource_name \"pentatonic_outline\"} {" +
           l + " set width 300} {" + l + " set height 120} {" + l + " set text_size 1.6} {" + l +
           " set_local_rot 0 0 0} {" + l + " set_local_scale 1 1 1} {meters.grp add_object " + l +
           "}} {" + l + " set alignment " +
           std::to_string(left ? kAlignMiddleRight : kAlignMiddleLeft) + "} {" + l +
           " set_local_pos " + (left ? kReadoutLeft : kReadoutRight) + "} {" + l +
           " set_showing 1} {" + l + " set_token_fmt " + std::string(kTextToken) + " \"" +
           AccuracyText(s) + "\n" + Thousands(s.score) + "\"}}";
}

// The band layer hidden: the band score (the track panel's scoreboard) and the
// band meter (its crowd_meter, which Deluxe shows by its own setting whatever
// the mode says). In a Score Duel each player's readout is written, the first
// player's track being the left one. Scripts find the track panel's directory
// through its panel (track_panel.dta's get_track_panel).
std::string HudScript(const std::vector<Standing>& standings, bool readouts) {
    std::string script =
        "{do ($d {{get_track_panel} loaded_dir}) {if $d {with $d {scoreboard.grp set_showing 0} "
        "{if {exists crowd_meter} {crowd_meter set_showing 0}}}";
    if (readouts) {
        for (size_t i = 0; i < standings.size(); i++) {
            script += ReadoutScript(standings[i], i == 0);
        }
    }
    return script + "}}";
}

// the readouts hidden as their song ends
std::string HideReadoutsScript() {
    std::string script = "{do ($d {{get_track_panel} loaded_dir}) {if $d";
    for (int t = 0; t < kGemTracks; t++) {
        script += std::string(" {with {find_obj $d track_") + std::to_string(t) + "} {if {exists " +
                  kReadoutLabel + "} {" + kReadoutLabel + " set_showing 0}}}";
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
// percentage goes says who won, and each player's notes-hit figure gets their
// accuracy to a tenth (the game's floors it to a whole percent, which can show
// a tie the accuracy breaks). Each player's score is already there, in their
// song review (Solo Score).
std::string ResultsScript(const std::vector<Standing>& standings) {
    std::string line = "\"Draw\"";
    for (size_t i = 0; i < standings.size(); i++) {
        if (standings[i].result == Result::kWon) {
            line = "{sprint " + NameScript(standings[i].slot, static_cast<int>(i) + 1) + " \" wins\"}";
        }
    }
    std::string script =
        "{with coop_endgame_panel {score.scr set_showing 0} {stars.sd set_showing 0} {$this "
        "clear_highscore_info} {failed_pct.lbl set_showing 1} {failed_pct.lbl set_token_fmt " +
        std::string(kTextToken) + " " + line + "}";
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

std::vector<Standing> band3::head_to_head::Standings(PPCContext& ctx, uint8_t* base) {
    std::vector<Standing> standings;
    const uint32_t game = REX_LOAD_U32(kTheGame);
    const uint32_t band = game ? REX_LOAD_U32(game + kGameBand) : 0;
    if (!band) return standings;
    const uint32_t end = REX_LOAD_U32(band + kBandActivePlayers + 4);
    for (uint32_t p = REX_LOAD_U32(band + kBandActivePlayers); p && p < end; p += 4) {
        const uint32_t player = REX_LOAD_U32(p);
        if (!player || REX_LOAD_U8(player + kPlayerQuarantined)) continue;
        const uint32_t user = REX_LOAD_U32(player + kPlayerUser);
        if (!user || REX_LOAD_U32(user + kBandUserTrackType) == kTrackVocals) continue;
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
        standings.push_back(s);
    }
    std::sort(standings.begin(), standings.end(),
              [](const Standing& a, const Standing& b) { return a.slot < b.slot; });
    if (standings.empty()) return standings;

    Standing leader = standings[0];
    for (const Standing& s : standings) {
        if (Compare(s, leader) > 0) leader = s;
    }
    int level = 0;
    for (const Standing& s : standings) level += Compare(s, leader) == 0 ? 1 : 0;
    for (Standing& s : standings) {
        s.result = Compare(s, leader) != 0 ? Result::kLost : level > 1 ? Result::kDraw : Result::kWon;
    }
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
}

void band3::head_to_head::OnSongEnd(PPCContext& ctx, uint8_t* base) {
    g_in_song = false;
    if (!g_readouts_made) return;
    g_readouts_made = false;
    RunScriptInMainDir(ctx, base, HideReadoutsScript());
}

void band3::head_to_head::RunFrame(PPCContext& ctx, uint8_t* base) {
    static uint32_t frame = 0;
    if (!g_in_song || frame++ % kReadoutFrames != 0) return;
    const Kind kind = Mode();
    if (kind == Kind::kNone) return;
    const std::vector<Standing> standings = Standings(ctx, base);
    if (standings.empty()) return;
    Publish(standings);
    if (kind == Kind::kDuel) g_readouts_made = true;
    RunScriptInMainDir(ctx, base, HudScript(standings, kind == Kind::kDuel));
}

// MetaPerformer::IsNoFailActive: the band's No Fail (in a mode that allows
// it), which keeps a player who'd fail playing (Player::CheckCrowdFailure)
// and the band from losing (BandPerformer::SetCrowdMeter). Always in head to
// head.
extern "C" REX_FUNC(MetaPerformer__IsNoFailActive) {
    if (band3::head_to_head::Active()) {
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
// Score Duel's first gets the winner line and the players' figures, while its
// players are still the Game's.
extern "C" REX_FUNC(NextSongPanel__Poll) {
    __imp__NextSongPanel__Poll(ctx, base);
    if (g_results_shown || band3::head_to_head::Mode() != band3::head_to_head::Kind::kDuel) return;
    const auto standings = band3::head_to_head::Standings(ctx, base);
    if (standings.empty()) return;
    g_results_shown = true;
    Publish(standings);
    for (const Standing& s : standings) {
        REXLOG_INFO("Head to Head: Score Duel, slot {}: {:.1f}% ({} of {}), {} points, {}{}",
                    s.slot, s.Accuracy(), s.hits, s.notes, s.score,
                    band3::head_to_head::ResultName(s.result), s.failed ? " (failed)" : "");
    }
    band3::RunScriptInMainDir(ctx, base, ResultsScript(standings));
}

// NextSongPanel::Exit: leaving the results (Restart too, which shows them
// again after the song)
extern "C" REX_FUNC(NextSongPanel__Exit) {
    g_results_shown = false;
    __imp__NextSongPanel__Exit(ctx, base);
}
