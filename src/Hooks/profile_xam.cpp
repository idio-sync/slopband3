#include "profile_xam.h"
#include "src/sdk_compat/cvar.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>
#include "generated/band3_init.h"
#include "src/Content/profiles.h"
#include "src/Content/save_import.h"
#include "src/Game/DataArray.h"
#include "src/Game/Script.h"
#include "src/Input/input_system.h"
#include "src/Net/online_hooks.h"
#include "src/sdk_export.h"
#include "src/settings.h"

// The SDK (v0.10.1) has one profile, and answers every user call for pads 1-3
// with "no such user". These answer from band3's profiles instead: a pad with
// a profile is answered as the SDK answers pad 0, with that profile's XUID and
// name put in; a pad without one gets what the SDK gives a signed-out pad.
// While online play is on, a signed-in pad counts as signed in to Live, which
// RB3 wants before it goes online (src/Hooks/online.cpp).

extern "C" void DataNode__Evaluate(PPCContext& ctx, uint8_t* base);

namespace {

using band3::SdkFunction;
using band3::profiles::Live;
using band3::profiles::Profile;

// set before the game runs: OnPostSetup aborts if any is missing
SdkFunction* g_sdk_signin_state = nullptr;
SdkFunction* g_sdk_signin_info = nullptr;
SdkFunction* g_sdk_get_xuid = nullptr;
SdkFunction* g_sdk_get_name = nullptr;
SdkFunction* g_sdk_check_privilege = nullptr;
SdkFunction* g_sdk_are_friends = nullptr;
SdkFunction* g_sdk_read_settings = nullptr;

// XUSER_SIGNIN_STATE
constexpr uint32_t kSignedInLocally = 1;
constexpr uint32_t kSignedInToLive = 2;
// XUSER_SIGNIN_INFO: xuid, flags, state, guest number, sponsor, name[16]
constexpr uint32_t kSigninInfoSize = 40;
constexpr uint32_t kSigninInfoState = 0x0C;
constexpr uint32_t kSigninInfoName = 0x18;
constexpr uint32_t kNameBytes = 16;
// X_E_NO_SUCH_USER, the HRESULT, and X_ERROR_NO_SUCH_USER
constexpr uint32_t kENoSuchUser = 0x80070525;
constexpr uint32_t kErrorNoSuchUser = 0x00000525;
constexpr uint32_t kErrorIoPending = 0x000003E5;
// X_USER_READ_PROFILE_SETTINGS (count, settings) then X_USER_PROFILE_SETTING
// (from, unk, user index or xuid at +8, ...), 40 bytes each
constexpr uint32_t kSettingsHeader = 8;
constexpr uint32_t kSettingSize = 40;
constexpr uint32_t kSettingOwner = 8;

std::atomic<bool> g_signin_requested{false};
// bit n: pad n's player was in the band when the game last asked for the
// sign-in screen; filled by kNotePlaying
std::atomic<uint32_t> g_playing{0};

// marks each local player in the band (BandUser is_participating, as
// online.cpp's Play Online asks) by their pad (LocalUser get_pad_num)
constexpr char kNotePlaying[] =
    "{user_mgr foreach_local_user $band3_signin_user "
    "{if {$band3_signin_user is_participating} "
    "{band3_note_playing {$band3_signin_user get_pad_num}}}}";

std::optional<Profile> OnPad(uint32_t pad) {
    if (pad >= uint32_t(band3::profiles::kPads)) return std::nullopt;
    return Live().OnPad(int(pad));
}

uint32_t SigninState() { return band3::online::LiveSpoofed() ? kSignedInToLive : kSignedInLocally; }

void WriteName(uint8_t* base, uint32_t buffer, uint32_t size, const std::string& name) {
    if (!buffer || size == 0) return;
    const uint32_t room = std::min(size, kNameBytes);
    char* out = reinterpret_cast<char*>(base + buffer);
    std::memset(out, 0, room);
    std::memcpy(out, name.data(), std::min<size_t>(name.size(), room - 1));
}

}  // namespace

namespace band3::profile_xam {

bool ResolveSdkExports() {
    auto find = [](const char* name, SdkFunction*& out) {
        out = band3::SdkExport(name);
        return out != nullptr;
    };
    bool ok = find("__imp__XamUserGetSigninState", g_sdk_signin_state);
    ok &= find("__imp__XamUserGetSigninInfo", g_sdk_signin_info);
    ok &= find("__imp__XamUserGetXUID", g_sdk_get_xuid);
    ok &= find("__imp__XamUserGetName", g_sdk_get_name);
    ok &= find("__imp__XamUserCheckPrivilege", g_sdk_check_privilege);
    ok &= find("__imp__XamUserAreUsersFriends", g_sdk_are_friends);
    ok &= find("__imp__XamUserReadProfileSettings", g_sdk_read_settings);
    return ok;
}

void Start(const std::filesystem::path& user_data) {
    auto& live = Live();
    // a name given on the command line (the test harness's --username) is
    // pad 0's for this session; one in band3.toml only names the first
    // profile, when the list is first made
    const std::string username = rex::cvar::GetFlagByName("username");
    const auto source = rex::cvar::GetFlagSource("username");
    if (!username.empty() &&
        (source == rex::cvar::Source::kCommandLine || source == rex::cvar::Source::kEnvironment)) {
        live.SetPad0NameOverride(username);
    }
    live.SetNotifier([](uint32_t id, uint32_t data) {
        if (auto* kernel = band3::sdk::Runtime()) kernel->GetNotificationBroadcaster().BroadcastNotification(id, data);
    });
    const auto result = live.Open(user_data, username, band3::save_import::NowStamp(), true);
    if (result.rebuilt) {
        REXLOG_WARN("profiles: profiles.toml couldn't be read ({}); kept as {} and made again from the "
                    "profile folders",
                    result.problem, rex::string::PathToUTF8(result.broken));
    } else if (!result.problem.empty()) {
        REXLOG_WARN("profiles: {}", result.problem);
    }
    const auto store = live.Snapshot();
    const auto pad0 = live.OnPad(0);
    REXLOG_INFO("profiles: {} {} profile{}; player 1 is {} ({})", result.created ? "made" : "read",
                store.profiles.size(), store.profiles.size() == 1 ? "" : "s", pad0 ? pad0->name : "nobody",
                pad0 ? band3::profiles::XuidText(pad0->xuid) : "");
}

bool TakeSigninRequest() { return g_signin_requested.exchange(false); }

bool PlayingAtSignin(int pad) { return pad >= 0 && pad < 32 && (g_playing.load() >> pad & 1u); }

void NotePlayingHandler(PPCContext& ctx, uint8_t* base) {
    const uint32_t ret = ctx.r3.u32;
    const uint32_t args = ctx.r4.u32;
    int32_t pad = -1;
    auto* array = reinterpret_cast<const band3::DataArray*>(REX_RAW_ADDR(args));
    if (static_cast<short>(array->mSize) >= 2) {
        PPCContext eval = ctx;
        eval.r3.u64 = array->mNodes + sizeof(band3::DataNode);
        DataNode__Evaluate(eval, base);
        auto* node = reinterpret_cast<const band3::DataNode*>(REX_RAW_ADDR(eval.r3.u32));
        if (node->type == band3::kDataInt) pad = static_cast<int32_t>(static_cast<uint32_t>(node->value));
    }
    if (pad >= 0 && pad < band3::profiles::kPads) g_playing |= 1u << pad;
    REX_STORE_U32(ret, 0);
    REX_STORE_U32(ret + 4, band3::kDataInt);
    ctx.r3.u64 = ret;
}

void SigninClosed() {
    if (auto* kernel = band3::sdk::Runtime()) {
        kernel->GetNotificationBroadcaster().BroadcastNotification(band3::profiles::kXnSysUi, 0);
    }
    REXLOG_INFO("profiles: the sign-in screen closed");
}

}  // namespace band3::profile_xam

// XUSER_SIGNIN_STATE XamUserGetSigninState(user)
extern "C" REX_FUNC(__imp__XamUserGetSigninState) {
    const uint32_t pad = ctx.r3.u32;
    if (pad < uint32_t(band3::profiles::kPads)) {
        ctx.r3.u64 = OnPad(pad) ? SigninState() : 0;
        return;
    }
    (*g_sdk_signin_state)(ctx, base);
}

// XamUserGetSigninInfo(user, flags, XUSER_SIGNIN_INFO*)
extern "C" REX_FUNC(__imp__XamUserGetSigninInfo) {
    const uint32_t pad = ctx.r3.u32, info = ctx.r5.u32;
    if (pad >= uint32_t(band3::profiles::kPads)) {
        (*g_sdk_signin_info)(ctx, base);
        return;
    }
    const auto profile = OnPad(pad);
    if (!profile) {
        if (info) std::memset(base + info, 0, kSigninInfoSize);
        ctx.r3.u64 = info ? kENoSuchUser : 0x80070057;  // E_INVALIDARG
        return;
    }
    ctx.r3.u64 = 0;
    (*g_sdk_signin_info)(ctx, base);
    if (ctx.r3.u32 != 0 || !info) return;
    REX_STORE_U64(info, profile->xuid);
    REX_STORE_U32(info + kSigninInfoState, SigninState());
    WriteName(base, info + kSigninInfoName, kNameBytes, profile->name);
}

// XamUserGetXUID(user, type mask, XUID*)
extern "C" REX_FUNC(__imp__XamUserGetXUID) {
    const uint32_t pad = ctx.r3.u32, out = ctx.r5.u32;
    if (pad >= uint32_t(band3::profiles::kPads)) {
        (*g_sdk_get_xuid)(ctx, base);
        return;
    }
    const auto profile = OnPad(pad);
    if (!profile) {
        if (out) REX_STORE_U64(out, 0);
        ctx.r3.u64 = out ? kENoSuchUser : 0x80070057;
        return;
    }
    ctx.r3.u64 = 0;
    (*g_sdk_get_xuid)(ctx, base);
    if (ctx.r3.u32 == 0 && out) REX_STORE_U64(out, profile->xuid);
}

// XamUserGetName(user, char* buffer, size): the gamertag, which RB3 shows and
// XboxServer::FindPadToLogin logs into Rock Central (GoCentral) with
extern "C" REX_FUNC(__imp__XamUserGetName) {
    const uint32_t pad = ctx.r3.u32, buffer = ctx.r4.u32, size = ctx.r5.u32;
    if (pad >= uint32_t(band3::profiles::kPads)) {
        (*g_sdk_get_name)(ctx, base);
        return;
    }
    const auto profile = OnPad(pad);
    if (!profile) {
        ctx.r3.u64 = kErrorNoSuchUser;
        return;
    }
    WriteName(base, buffer, size, profile->name);
    ctx.r3.u64 = 0;
    if (REXCVAR_GET(log_net_calls)) REXLOG_INFO("profile: XamUserGetName({}) -> {}", pad, profile->name);
}

// XamUserCheckPrivilege(user, privilege, BOOL*): as pad 0's, for a pad with a profile
extern "C" REX_FUNC(__imp__XamUserCheckPrivilege) {
    const uint32_t pad = ctx.r3.u32;
    if (pad < uint32_t(band3::profiles::kPads)) {
        if (!OnPad(pad)) {
            ctx.r3.u64 = kErrorNoSuchUser;
            return;
        }
        ctx.r3.u64 = 0;
    }
    (*g_sdk_check_privilege)(ctx, base);
}

// XamUserAreUsersFriends(user, ...): as pad 0's (no friends), for a pad with a profile
extern "C" REX_FUNC(__imp__XamUserAreUsersFriends) {
    const uint32_t pad = ctx.r3.u32;
    if (pad < uint32_t(band3::profiles::kPads) && OnPad(pad)) ctx.r3.u64 = 0;
    (*g_sdk_are_friends)(ctx, base);
}

// XamUserReadProfileSettings(title, user, xuid count, XUID*, setting count,
// ids, size*, buffer, overlapped): the SDK's settings, which every profile
// shares (RB3 never writes them), answered for the pad's profile
extern "C" REX_FUNC(__imp__XamUserReadProfileSettings) {
    const uint32_t pad = ctx.r4.u32, xuid_count = ctx.r5.u32, xuids = ctx.r6.u32;
    const uint32_t setting_count = ctx.r7.u32, buffer = ctx.r10.u32;
    std::optional<Profile> profile;
    uint64_t asked_xuid = 0;
    if (xuid_count >= 1 && xuids) {
        // asked by XUID: the SDK only knows its own
        asked_xuid = REX_LOAD_U64(xuids);
        const int on = Live().PadOf(asked_xuid);
        if (on >= 0) profile = Live().OnPad(on);
        if (profile) REX_STORE_U64(xuids, band3::profiles::kSdkXuid);
    } else if (pad < uint32_t(band3::profiles::kPads)) {
        profile = OnPad(pad);
        if (profile) ctx.r4.u64 = 0;
    }
    (*g_sdk_read_settings)(ctx, base);
    if (!profile) return;
    if (asked_xuid) REX_STORE_U64(xuids, asked_xuid);
    if ((ctx.r3.u32 != 0 && ctx.r3.u32 != kErrorIoPending) || !buffer) return;
    for (uint32_t i = 0; i < setting_count; i++) {
        const uint32_t owner = buffer + kSettingsHeader + i * kSettingSize + kSettingOwner;
        if (asked_xuid) {
            REX_STORE_U64(owner, profile->xuid);
        } else {
            REX_STORE_U32(owner, pad);
        }
    }
}

// XamDeviceRemap(remap): Swap to User. PlatformMgr::SwapUserPads hands it four
// dwords, for each player the player whose controller it is to take (the two
// swapped, the others their own), and only on 0 swaps its own pad data
// (JoypadSwapPads) and tells the players' slots. The SDK stubs it, failing, so
// the swap did nothing (bug report band3_026). band3's player assignment takes
// it: the profile stays on its player, and the controller that asked comes to
// it, as on a 360.
extern "C" REX_FUNC(__imp__XamDeviceRemap) {
    constexpr uint32_t kErrorInvalidParameter = 0x57;
    const uint32_t list = ctx.r3.u32;
    band3::input::PlayerRoute remap{};
    for (uint32_t i = 0; list && i < remap.size(); i++) remap[i] = REX_LOAD_U32(list + i * 4);
    const bool moved = list && band3::input::RemapPlayers(remap);
    if (!moved) {
        REXLOG_WARN("profiles: the game's controller swap ({}, {}, {}, {}) was refused", remap[0], remap[1],
                    remap[2], remap[3]);
    }
    ctx.r3.u64 = moved ? 0 : kErrorInvalidParameter;
}

// XamShowSigninUI(panes, flags): the SDK shows nothing and says at once that
// the sign-in changed and the system UI closed; band3 opens its sign-in
// screen over the game (src/Launcher/ui/profiles_screen.h), the system UI
// open until it closes. The game waits for that (OvershellSlot's
// kState_SignInWait), and a pick tells it the sign-in changed. Which players
// are in the band is noted first, on the game thread, for the screen to offer
// the profiles of controllers whose players aren't.
extern "C" REX_FUNC(__imp__XamShowSigninUI) {
    const uint32_t panes = ctx.r3.u32, flags = ctx.r4.u32;
    g_playing = 0;
    band3::RunScript(ctx, base, kNotePlaying);
    REXLOG_INFO("profiles: the game asked for the sign-in screen (panes {}, flags {:#x}); players in the band: {:#x}",
                panes, flags, g_playing.load());
    g_signin_requested = true;
    if (auto* kernel = band3::sdk::Runtime()) kernel->GetNotificationBroadcaster().BroadcastNotification(band3::profiles::kXnSysUi, 1);
    ctx.r3.u64 = 0;
}
