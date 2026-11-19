#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <array>
#include <atomic>
#include <cstdint>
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
// min_players). RunScript has no macros, so FALSE is 0.
constexpr const char* kModes = R"({do
   {push_back {find $syscfg modes}
      (h2h_duel
         (parent_mode qp_coop)
         (update_leaderboards 0)
         (insta_rank 0)
         (library_trainers_allowed 0)
         (max_players 2)
         (min_players 2))}
   {push_back {find $syscfg modes}
      (h2h_tow
         (parent_mode qp_coop)
         (update_leaderboards 0)
         (insta_rank 0)
         (library_trainers_allowed 0)
         (max_players 2)
         (min_players 2))}})";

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
// the rest not
void band3::head_to_head::OnSlotUpdateView(PPCContext& ctx, uint8_t* base, uint32_t slot) {
    if (!Active()) return;
    const uint32_t state = REX_LOAD_U32(slot + kSlotState);
    if (!state || REX_LOAD_U32(state + kStateId) != kState_ChoosePart) return;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = slot;
    OvershellSlot__GetUser(call, base);
    const uint32_t user = call.r3.u32;
    const uint32_t overshell = REX_LOAD_U32(slot + kSlotOvershell);
    std::string script = "{if {exists dx_track_label}";
    for (const PartToken& t : kPartTokens) {
        script += PartAllowed(ctx, base, overshell, user, t.part) ? " {choose_part.lst undim_data "
                                                                 : " {choose_part.lst dim_data ";
        script += t.token;
        script += '}';
    }
    script += " {choose_part.lst refresh}}";
    band3::RunScriptWithThis(ctx, base, slot, script);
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

