#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <cstdint>
#include <cstring>
#include <string>
#include "generated/band3_init.h"
#include "src/Game/DataArray.h"
#include "src/Game/Script.h"

// Face and Body in Customize Character: the game's character creator, opened
// on the character being customized instead of a new one. Rock Band 3 only
// offers these when a character is made, though both screens edit the same
// BandCharDesc through ClosetMgr and all of it is saved with the character.
//
// CharacterCreatorPanel::Load makes the new character (CreateNewCharacter);
// here it takes ClosetMgr's current one. Enter then sets its lists, sliders
// and the description it edits up in HandleGenderChanged, which it only runs
// for a character that isn't finalized (created) yet, and which starts that
// character off as a random prefab of its gender. So for an edit Enter is told
// the character isn't finalized, and the prefab's description is swapped for
// the character's own.
//
// The creator's Create becomes Done, which saves as the customize screens do
// (ClosetMgr::FinalizeChanges: the profile needs saving, and a new portrait)
// rather than adding a character to the profile. Each change confirmed on the
// way is in the character at once, so leaving without Done puts back a copy
// taken on the way in.
//
// Left out of an edit: the name (the overshell renames characters), gender and
// outfit (both replace the character's clothes), and hair, facial hair and
// glasses, whose lists are the creator's few; Customize has them all. Only
// for the player's own characters: the game's (prefabs) aren't saved.

extern "C" void __imp__CharacterCreatorPanel__Load(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharacterCreatorPanel__Enter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharacterCreatorPanel__Exit(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharacterCreatorPanel__Unload(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharacterCreatorPanel__CreateNewCharacter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharacterCreatorPanel__FinalizeCharacter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CharDesc__Handle(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ClosetMgr__IsCurrentCharacterFinalized(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ClosetMgr__UpdateBandCharDesc(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ClosetMgr__SetUser(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CustomizePanel__Enter(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__CustomizePanel__Handle_82618FD0(PPCContext& ctx, uint8_t* base);
REX_EXTERN(BandCharDesc__NewObject);
REX_EXTERN(BandCharDesc__CopyCharDesc);
REX_EXTERN(ClosetMgr__FinalizeChanges);

namespace {

// CharacterCreatorPanel
constexpr uint32_t kCreator_ClosetMgr = 116;
constexpr uint32_t kCreator_Character = 120;  // TourCharLocal*
constexpr uint32_t kCreator_Gender = 156;     // Symbol
// CustomizePanel
constexpr uint32_t kCustomize_ClosetMgr = 104;
// ClosetMgr
constexpr uint32_t kClosetMgr_Character = 40;    // CharData*, the user's
constexpr uint32_t kClosetMgr_Desc = 52;         // BandCharDesc*, the character's own
constexpr uint32_t kClosetMgr_PreviewDesc = 56;  // BandCharDesc*, the one shown and edited
// TourCharLocal: a character the player made
constexpr uint32_t kTourCharLocal_Vtable = 0x8219912C;
constexpr uint32_t kTourCharLocal_Finalized = 64;  // bool
// BandCharDesc
constexpr uint32_t kBandCharDesc_Gender = 16;          // Symbol
constexpr uint32_t kBandCharDesc_ObjectOffset = 0x238;  // where its Hmx::Object is
// Hmx::Object::mName
constexpr uint32_t kObject_Name = 0x18;

constexpr const char* kButtonName = "band3_face_body.btn";

// game thread
bool g_requested = false;  // the creator is to open on the current character
bool g_editing = false;    // it's loaded on one
bool g_entering = false;   // in its Enter
bool g_saved = false;      // Done was picked
bool g_returning = false;  // to Customize, from an edit
uint32_t g_before = 0;     // BandCharDesc: the character as it was; made once

// the button, under Customize's last (Current Outfit): the same step again as
// the one above it. main_menu.anim fades and turns the menu's own buttons in
// and has no track for this one, so it takes its look when they've settled.
constexpr const char* kButton = R"({with customize_panel
   {if {&& {! {exists band3_face_body.btn}} {exists current_outfit.btn}}
      {new BandButton band3_face_body.btn}
      {band3_face_body.btn copy current_outfit.btn 1}
      {main_menu.grp add_object band3_face_body.btn}
      {band3_face_body.btn set_trans_parent main_menu.grp}
      {band3_face_body.btn set_local_pos_index 2
         {- {* 2 {current_outfit.btn get_local_pos_index 2}} {instruments.btn get_local_pos_index 2}}}
      {band3_face_body.btn set edit_text "Face and Body"}
      {band3_face_body.btn set alpha 1}
      {current_outfit.btn set nav_down band3_face_body.btn}}})";

// 1 is kCustomizeState_MainMenu; the menu starts on its first
constexpr const char* kButtonFocus = R"({with customize_panel
   {if {exists band3_face_body.btn}
      {customize_panel set_focus_component 1 band3_face_body.btn}}})";

// back by the screen the main menu goes in by: it hides the panels until the
// character has loaded, which is when Customize opens its menu
constexpr const char* kOpen = R"({if_else {session_mgr is_local}
   {do
      {customize_panel store_focus_component}
      {closet_mgr set_return_screen customize_clothing_enter_screen}
      {ui goto_screen charactercreator_screen}}
   {push_basic_confirm_dialog overshell_char_creator_denial_remote_players}})";

// what an edit doesn't offer, and Create as Done (the face maker's own word,
// in the game's language)
constexpr const char* kEditLook = R"({with charactercreator_panel
   {foreach $b (name.btn gender.btn outfit.btn glasses.btn hair.btn facehair.btn)
      {charactercreator_panel disable $b}
      {$b set showing 0}}
   {foreach $l (gender.lst outfit.lst glasses.lst hair.lst facehair.lst) {$l set showing 0}}
   {create.btn set text_token face_maker_done}})";

// 1 is kCharCreatorState_CharacterOptions; the creator starts on its Name
constexpr const char* kEditFocus = R"({with charactercreator_panel
   {charactercreator_panel set_focus_component 1 modify_head.btn}
   {charactercreator_panel set_focus modify_head.btn}})";

// Create's own steps after its question, which is about making a character
constexpr const char* kDone = R"({if_else {closet_mgr is_character_loading}
   {charactercreator_panel set_is_waiting_to_finalize 1}
   {do
      {charactercreator_panel finalize_character}
      {ui goto_screen {closet_mgr get_return_screen}}}})";

PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x200;
    call.r13 = ctx.r13;
    return call;
}

const char* GuestString(uint8_t* base, uint32_t addr) {
    return addr ? reinterpret_cast<const char*>(REX_RAW_ADDR(addr)) : nullptr;
}

// the message's name, or null
const char* MessageName(uint8_t* base, uint32_t msg) {
    if (!msg) return nullptr;
    auto* array = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(msg));
    if (static_cast<short>(array->mSize) < 2) return nullptr;
    auto* nodes = reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(array->mNodes));
    return nodes[1].type == band3::kDataSymbol ? GuestString(base, nodes[1].value) : nullptr;
}

// whether msg is (component_select <component> <user>) for this component
bool Selects(uint8_t* base, uint32_t msg, const char* component) {
    const char* name = MessageName(base, msg);
    if (!name || std::strcmp(name, "component_select") != 0) return false;
    auto* array = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(msg));
    if (static_cast<short>(array->mSize) < 3) return false;
    auto* nodes = reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(array->mNodes));
    if (nodes[2].type != band3::kDataObject || !nodes[2].value) return false;
    const char* selected = GuestString(base, REX_LOAD_U32(nodes[2].value + kObject_Name));
    return selected && std::strcmp(selected, component) == 0;
}

// ClosetMgr's current character if the player made it, else 0
uint32_t OwnCharacter(uint8_t* base, uint32_t closet) {
    const uint32_t character = closet ? REX_LOAD_U32(closet + kClosetMgr_Character) : 0;
    if (!character || REX_LOAD_U32(character) != kTourCharLocal_Vtable) return 0;
    return REX_LOAD_U8(character + kTourCharLocal_Finalized) ? character : 0;
}

void CopyDesc(PPCContext& ctx, uint8_t* base, uint32_t to, uint32_t from) {
    PPCContext call = CallContext(ctx);
    call.r3.u64 = to;
    call.r4.u64 = from;
    BandCharDesc__CopyCharDesc(call, base);
}

// keeps the character as it is now in g_before
bool KeepBefore(PPCContext& ctx, uint8_t* base, uint32_t closet) {
    if (!g_before) {
        PPCContext call = CallContext(ctx);
        BandCharDesc__NewObject(call, base);
        if (!call.r3.u32) return false;
        g_before = call.r3.u32 - kBandCharDesc_ObjectOffset;
    }
    CopyDesc(ctx, base, g_before, REX_LOAD_U32(closet + kClosetMgr_Desc));
    return true;
}

void ReturnInt(PPCContext& ctx, uint8_t* base, uint32_t ret, uint32_t value) {
    REX_STORE_U32(ret, value);
    REX_STORE_U32(ret + 4, band3::kDataInt);
    ctx.r3.u64 = ret;
}

}  // namespace

// ClosetMgr::SetUser(ClosetMgr*, LocalBandUser*): every way into making a
// character starts here, and an edit doesn't, so a request whose screen never
// came can't turn a new character into an edit
extern "C" REX_FUNC(ClosetMgr__SetUser) {
    g_requested = false;
    g_returning = false;
    __imp__ClosetMgr__SetUser(ctx, base);
}

// CustomizePanel::Enter(CustomizePanel*): adds the button
extern "C" REX_FUNC(CustomizePanel__Enter) {
    PPCContext after = ctx;
    const uint32_t panel = ctx.r3.u32;
    __imp__CustomizePanel__Enter(ctx, base);
    g_requested = false;
    if (!OwnCharacter(base, REX_LOAD_U32(panel + kCustomize_ClosetMgr))) return;
    band3::RunScriptInMainDir(after, base, kButton);
    if (g_returning) band3::RunScriptInMainDir(after, base, kButtonFocus);
    g_returning = false;
}

// DataNode CustomizePanel::Handle(this, DataArray* msg, bool warn): r3 is the
// DataNode it returns, r4 this, r5 msg. The panel's script doesn't know the
// button.
extern "C" REX_FUNC(CustomizePanel__Handle_82618FD0) {
    const uint32_t ret = ctx.r3.u32;
    if (!Selects(base, ctx.r5.u32, kButtonName)) {
        __imp__CustomizePanel__Handle_82618FD0(ctx, base);
        return;
    }
    REXLOG_INFO("Edit character: opening the character creator on the current character");
    g_requested = true;
    band3::RunScriptInMainDir(ctx, base, kOpen);
    ReturnInt(ctx, base, ret, 1);
}

// CharacterCreatorPanel::Load(CharacterCreatorPanel*): it ends with the gender
// set to male
extern "C" REX_FUNC(CharacterCreatorPanel__Load) {
    const uint32_t panel = ctx.r3.u32;
    g_editing = false;
    g_saved = false;
    __imp__CharacterCreatorPanel__Load(ctx, base);
    g_requested = false;
    if (!g_editing) return;
    const uint32_t closet = REX_LOAD_U32(panel + kCreator_ClosetMgr);
    const uint32_t desc = REX_LOAD_U32(closet + kClosetMgr_Desc);
    REX_STORE_U32(panel + kCreator_Gender, REX_LOAD_U32(desc + kBandCharDesc_Gender));
}

// CharacterCreatorPanel::CreateNewCharacter(CharacterCreatorPanel*), from Load
extern "C" REX_FUNC(CharacterCreatorPanel__CreateNewCharacter) {
    const uint32_t panel = ctx.r3.u32;
    const uint32_t closet = REX_LOAD_U32(panel + kCreator_ClosetMgr);
    const uint32_t character = g_requested ? OwnCharacter(base, closet) : 0;
    if (!character || !KeepBefore(ctx, base, closet)) {
        __imp__CharacterCreatorPanel__CreateNewCharacter(ctx, base);
        return;
    }
    REX_STORE_U32(panel + kCreator_Character, character);
    g_editing = true;
    REXLOG_INFO("Edit character: the character creator has the current character");
}

extern "C" REX_FUNC(CharacterCreatorPanel__Enter) {
    PPCContext after = ctx;
    g_entering = g_editing;
    __imp__CharacterCreatorPanel__Enter(ctx, base);
    g_entering = false;
    if (!g_editing) return;
    band3::RunScriptInMainDir(after, base, kEditLook);
    band3::RunScriptInMainDir(after, base, kEditFocus);
}

// bool ClosetMgr::IsCurrentCharacterFinalized(ClosetMgr*)
extern "C" REX_FUNC(ClosetMgr__IsCurrentCharacterFinalized) {
    if (g_entering) {
        ctx.r3.u64 = 0;
        return;
    }
    __imp__ClosetMgr__IsCurrentCharacterFinalized(ctx, base);
}

// ClosetMgr::UpdateBandCharDesc(ClosetMgr*, BandCharDesc*): gives the
// character, and what's shown, this description; HandleGenderChanged's is a
// prefab's
extern "C" REX_FUNC(ClosetMgr__UpdateBandCharDesc) {
    if (g_editing) ctx.r4.u64 = REX_LOAD_U32(ctx.r3.u32 + kClosetMgr_Desc);
    __imp__ClosetMgr__UpdateBandCharDesc(ctx, base);
}

// DataNode CharacterCreatorPanel::Handle(this, DataArray* msg, bool warn)
// (CharDesc__Handle in the function map), as CustomizePanel's above
extern "C" REX_FUNC(CharDesc__Handle) {
    if (!g_editing) {
        __imp__CharDesc__Handle(ctx, base);
        return;
    }
    const uint32_t ret = ctx.r3.u32;
    const uint32_t msg = ctx.r5.u32;
    if (Selects(base, msg, "create.btn")) {
        band3::RunScriptInMainDir(ctx, base, kDone);
        ReturnInt(ctx, base, ret, 1);
        return;
    }
    const char* name = MessageName(base, msg);
    // the character has loaded: it sets the lists, and shows facial hair's again
    const bool lists_set = name && std::strcmp(name, "update_ui_components") == 0;
    PPCContext after = ctx;
    __imp__CharDesc__Handle(ctx, base);
    if (lists_set) band3::RunScriptInMainDir(after, base, kEditLook);
}

// CharacterCreatorPanel::FinalizeCharacter(CharacterCreatorPanel*): marks the
// character made, adds it to the profile and earns the goal for making one
extern "C" REX_FUNC(CharacterCreatorPanel__FinalizeCharacter) {
    if (!g_editing) {
        __imp__CharacterCreatorPanel__FinalizeCharacter(ctx, base);
        return;
    }
    PPCContext call = CallContext(ctx);
    call.r3.u64 = REX_LOAD_U32(ctx.r3.u32 + kCreator_ClosetMgr);
    call.r4.u64 = 1;  // needs a portrait
    call.r5.u64 = 0;
    ClosetMgr__FinalizeChanges(call, base);
    g_saved = true;
    REXLOG_INFO("Edit character: saved to the character");
}

extern "C" REX_FUNC(CharacterCreatorPanel__Exit) {
    PPCContext after = ctx;
    const uint32_t panel = ctx.r3.u32;
    __imp__CharacterCreatorPanel__Exit(ctx, base);
    g_returning = g_editing;
    if (!g_editing || g_saved) return;
    const uint32_t closet = REX_LOAD_U32(panel + kCreator_ClosetMgr);
    CopyDesc(after, base, REX_LOAD_U32(closet + kClosetMgr_Desc), g_before);
    CopyDesc(after, base, REX_LOAD_U32(closet + kClosetMgr_PreviewDesc), g_before);
    REXLOG_INFO("Edit character: left without saving, the character is as it was");
}

extern "C" REX_FUNC(CharacterCreatorPanel__Unload) {
    __imp__CharacterCreatorPanel__Unload(ctx, base);
    g_editing = false;
}
