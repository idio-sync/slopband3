#include "steam_input.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#ifdef __linux__
#include <cstdlib>
#include <unistd.h>
#endif
#include <vector>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_guid.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_joystick.h>
#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>
#include "src/settings.h"
#include "steam_pads.h"
#include "xbox360_wireless_driver.h"

namespace band3::input {

namespace {

constexpr uint16_t kValve = 0x28de, kSteamPad = 0x11ff;

std::atomic<bool> g_direct{false};

std::mutex g_mutex;
SteamPadMatcher g_matcher;
// the Steam pads at the last poll, by GUID: SDL names each for its number
// ("Microsoft X-Box 360 pad 2"), so no two connected share one
struct Known {
    uint32_t id = 0;
    std::string name;
    uint16_t vendor = 0;
    uint16_t product = 0;
};
std::vector<std::pair<std::string, Known>> g_steam_pads;
// the matcher's clock
const auto g_start = std::chrono::steady_clock::now();

uint64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now() - g_start).count();
}

bool IsSteamPad(SDL_JoystickID id) {
    Uint16 vendor = 0, product = 0;
    SDL_GetJoystickGUIDInfo(SDL_GetJoystickGUIDForID(id), &vendor, &product, nullptr, nullptr);
    return vendor == kValve && product == kSteamPad;
}

std::string GuidString(SDL_JoystickID id) {
    char text[33] = {};
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), text, sizeof(text));
    return text;
}

// the gamepads SDL has open, held as they are now
std::vector<PadSample> Sample(std::vector<std::pair<std::string, Known>>& steam_pads) {
    std::vector<PadSample> samples;
    steam_pads.clear();
    // the SDK closes a gamepad on its own thread as it goes; SDL's joystick
    // lock keeps it open while it's read here
    SDL_LockJoysticks();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; i++) {
        SDL_Gamepad* gamepad = SDL_GetGamepadFromID(ids[i]);
        if (!gamepad) continue;
        PadSample sample;
        sample.id = ids[i];
        sample.steam = IsSteamPad(ids[i]);
        sample.vendor = SDL_GetGamepadVendor(gamepad);
        sample.product = SDL_GetGamepadProduct(gamepad);
        for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT && button < 32; button++) {
            if (SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(button))) {
                sample.buttons |= 1u << button;
            }
        }
        if (sample.steam) {
            const char* name = SDL_GetGamepadName(gamepad);
            steam_pads.push_back(
                {GuidString(ids[i]), {sample.id, name ? name : "", sample.vendor, sample.product}});
        }
        samples.push_back(sample);
    }
    SDL_free(ids);
    SDL_UnlockJoysticks();
    // and the controllers band3 reads off an Xbox 360 wireless adapter, which
    // SDL doesn't see
    for (const PadSample& sample : Xbox360WirelessSamples()) samples.push_back(sample);
    return samples;
}

std::string NameOf(const std::vector<std::pair<std::string, Known>>& pads, uint32_t id) {
    for (const auto& [guid, pad] : pads) {
        if (pad.id == id) return pad.name;
    }
    return {};
}

void Watch(void (*changed)()) {
    std::vector<std::pair<std::string, Known>> steam_pads;
    std::vector<std::pair<uint32_t, uint32_t>> logged;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        const std::vector<PadSample> samples = Sample(steam_pads);
        const uint64_t now = NowMs();
        bool verdicts_changed = false;
        std::vector<std::pair<uint32_t, uint32_t>> verdicts;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            verdicts_changed = g_matcher.Update(samples, now);
            g_steam_pads = steam_pads;
            for (const auto& [guid, pad] : steam_pads) {
                // copy or not, and what it was matched to: 1 for a copy by
                // Steam's ids, the controller's id by input
                const bool copy = g_matcher.IsCopy(pad.id);
                verdicts.push_back({pad.id, copy ? std::max(g_matcher.MatchedTo(pad.id), 1u) : 0});
            }
            if (verdicts != logged) {
                verdicts_changed = true;
                for (const auto& [id, verdict] : verdicts) {
                    const bool known = std::find(logged.begin(), logged.end(),
                                                 std::pair<uint32_t, uint32_t>{id, verdict}) != logged.end();
                    if (known) continue;
                    const bool copy = verdict != 0;
                    const uint32_t matched = g_matcher.MatchedTo(id);
                    REXLOG_INFO("Steam Input: pad {} (\"{}\") {}", id, NameOf(steam_pads, id),
                                copy ? (matched ? "presses what a controller band3 reads does, so it's "
                                                  "left out as its copy"
                                                : "names a controller band3 reads, so it's left out "
                                                  "as its copy until input says otherwise")
                                     : "copies no controller band3 reads, so it plays");
                }
                logged = verdicts;
            }
        }
        if (verdicts_changed && changed) changed();
    }
}

}

#ifdef __linux__
namespace {

// Steam's ignore list as it gave it, once band3 has started again for it
constexpr const char* kSteamList = "BAND3_STEAM_IGNORE_DEVICES";

// Steam's overlay library, which Steam preloads into the games it launches,
// reads SDL_GAMECONTROLLER_IGNORE_DEVICES itself as it loads, and keeps the
// devices it names from being opened. An SDL hint can't change that, and the
// environment is read before band3 runs, so band3 starts again (exec, the same
// process) with the list down to Valve's devices before anything else, and
// keeps Steam's in kSteamList for PrepareSteamInput. Runs before main, when
// the settings aren't read yet: steam_input_direct = false puts Steam's list
// back for SDL (PrepareSteamInput).
__attribute__((constructor)) void StartAgainForSteamInput(int argc, char** argv, char** envp) {
    (void)argc;
    (void)envp;
    if (std::getenv(kSteamList)) return;  // started again already
    const char* allow = std::getenv("SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD");
    const char* ignore = std::getenv("SDL_GAMECONTROLLER_IGNORE_DEVICES");
    const char* preload = std::getenv("LD_PRELOAD");
    if (!allow || std::strcmp(allow, "1") != 0 || !ignore || !argv || !argv[0]) return;
    const std::string kept = SteamHiddenDevices(ignore);
    if (IgnoreListSize(kept) == IgnoreListSize(ignore)) return;  // nothing to show
    setenv(kSteamList, ignore, 1);
    setenv("SDL_GAMECONTROLLER_IGNORE_DEVICES", kept.c_str(), 1);
    // without the overlay there's nothing to start again for: SDL's hint will do
    if (!preload || !std::strstr(preload, "gameoverlayrenderer")) return;
    // by its own path, not /proc/self/exe, which would name the process "exe"
    char path[4096];
    const ssize_t length = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (length <= 0) return;
    path[length] = '\0';
    execv(path, argv);
    // it didn't: carry on, with the overlay hiding what it hides
}

}
#endif

void PrepareSteamInput() {
#ifdef __linux__
    static bool done = false;
    if (done) return;
    done = true;
    // Steam sets both for the games it launches with Steam Input on; SDL reads
    // this one, which has no SDL_HINT_ name of its own, as a hint
    if (!SDL_GetHintBoolean("SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD", false)) return;
    const char* steam_list = std::getenv(kSteamList);
    if (!REXCVAR_GET(steam_input_direct)) {
        // as Steam had it, for SDL at least (the overlay, started again, hides
        // nothing more than Valve's devices)
        if (steam_list) {
            SDL_SetHintWithPriority(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES, steam_list,
                                    SDL_HINT_OVERRIDE);
        }
        return;
    }
    const char* ignore = steam_list ? steam_list : SDL_GetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES);
    const std::string ignored = ignore ? ignore : "";
    const std::string kept = SteamHiddenDevices(ignored);
    SDL_SetHintWithPriority(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES, kept.c_str(),
                            SDL_HINT_OVERRIDE);
    if (const char* except = SDL_GetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT);
        except && *except) {
        REXLOG_WARN("Steam Input: SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT is set ({}), which "
                    "may still hide controllers",
                    except);
    }
    g_direct = true;
    REXLOG_INFO("Steam Input: band3 reads controllers itself, past Steam's virtual pads (Steam "
                "hid {} device ids; Valve's {} stay hidden{}). steam_input_direct = false turns "
                "this off",
                IgnoreListSize(ignored), IgnoreListSize(kept),
                steam_list ? "; band3 started again so Steam's overlay hides no more" : "");
#endif
}

bool SteamInputDirect() { return g_direct; }

void StartSteamPadWatch(void (*changed)()) {
    if (!g_direct) return;
    static std::once_flag once;
    std::call_once(once, [changed] { std::thread(Watch, changed).detach(); });
}

std::optional<SteamPad> SteamPadFor(std::string_view guid) {
    if (!g_direct) return std::nullopt;
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto find = [&]() -> std::optional<SteamPad> {
        for (const auto& [pad_guid, pad] : g_steam_pads) {
            if (pad_guid == guid) return SteamPad{g_matcher.IsCopy(pad.id), pad.vendor, pad.product};
        }
        return std::nullopt;
    };
    if (auto pad = find()) return pad;
    // a pad that connected since the watch last looked: it's guessed now, so
    // it doesn't take a player for the moment until then. (SDL's lock is
    // taken under this one only here; the watch never holds both.)
    std::vector<std::pair<std::string, Known>> steam_pads;
    const std::vector<PadSample> samples = Sample(steam_pads);
    g_matcher.Update(samples, NowMs());
    g_steam_pads = std::move(steam_pads);
    return find();
}

std::optional<std::pair<uint16_t, uint16_t>> SteamPadIds(std::string_view guid) {
    if (guid.size() != 32) return std::nullopt;
    const std::string text(guid);
    std::optional<std::pair<uint16_t, uint16_t>> ids;
    SDL_LockJoysticks();
    int count = 0;
    SDL_JoystickID* joysticks = SDL_GetJoysticks(&count);
    for (int i = 0; joysticks && i < count; i++) {
        if (!IsSteamPad(joysticks[i]) || GuidString(joysticks[i]) != text) continue;
        ids = {SDL_GetJoystickVendorForID(joysticks[i]), SDL_GetJoystickProductForID(joysticks[i])};
        break;
    }
    SDL_free(joysticks);
    SDL_UnlockJoysticks();
    return ids;
}

}
