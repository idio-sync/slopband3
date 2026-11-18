#include "seat_driver.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_guid.h>
#include <rex/driver_module.h>
#include <rex/logging/logger.h>

#include "src/Input/hid_instruments.h"
#include "src/Input/steam_input.h"
#include "src/Input/midi_drums_driver.h"
#include "src/Input/midi_guitar_driver.h"
#include "src/Input/midi_keys_driver.h"
#include "src/Input/v011/seat_table.h"
#include "src/Input/virtual_instrument.h"
#include "src/Input/xbox360_wireless_driver.h"
#include "src/Input/xinput_caps.h"
#include "src/sdk_compat/cvar.h"
#include "src/settings.h"

REXCVAR_DECLARE(bool, xbox360_wireless_adapter);
REXCVAR_DECLARE(bool, hid_instruments);
REXCVAR_DECLARE(bool, midi_drums);
REXCVAR_DECLARE(bool, midi_keys);
REXCVAR_DECLARE(bool, midi_guitar);

namespace band3::input {

namespace {

using Clock = std::chrono::steady_clock;
// how often the settings the seats follow are looked at (GetDeviceRevision
// runs on each of the game's reads)
constexpr auto kSettingsInterval = std::chrono::milliseconds(250);
// the keys of SDL's pads (band3's devices keep the adapter's ids)
constexpr uint64_t kSdlKeyBase = 0x5D13000000000000ull;

std::mutex g_running_mutex;
SeatDriver* g_running = nullptr;

// one of band3's v0.10-style drivers, kept when it sets up
void AddIfSetUp(LegacyAdapter& adapter, std::unique_ptr<rex::input::InputDriver> driver, const char* what) {
    if (!driver) return;
    if (driver->Setup() != X_STATUS_SUCCESS) {
        REXLOG_WARN("input: band3's {} didn't set up; it's left out", what);
        return;
    }
    REXLOG_INFO("input: band3's {} is on", what);
    adapter.Add(std::move(driver));
}

DeviceKind KindOf(const rex::input::DeviceInfo& device) {
    if (VirtualInstrumentPlayer(device)) return DeviceKind::kVirtual;
    if (IsHidInstrument(device)) return DeviceKind::kHidInstrument;
    if (IsMidiDrums(device)) return DeviceKind::kMidiDrums;
    if (IsMidiKeys(device)) return DeviceKind::kMidiKeys;
    if (IsMidiGuitar(device)) return DeviceKind::kMidiGuitar;
    return DeviceKind::kPad;
}

// SDL's gamepads as SDL lists them: v0.11's SDL driver gives a pad no SDL id,
// GUID or release number, which band3's Stage Kit and Steam Input rules read.
// The SDK's driver has each open, so its serial is there too. Any thread (SDL
// locks its joysticks).
std::vector<SdlGamepadInfo> ListSdlGamepads() {
    std::vector<SdlGamepadInfo> out;
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (!ids) return out;
    for (int i = 0; i < count; i++) {
        SdlGamepadInfo pad;
        pad.id = ids[i];
        const char* name = SDL_GetGamepadNameForID(ids[i]);
        pad.name = name ? name : "";
        pad.vendor = SDL_GetGamepadVendorForID(ids[i]);
        pad.product = SDL_GetGamepadProductForID(ids[i]);
        pad.player_index = SDL_GetGamepadPlayerIndexForID(ids[i]);
        if (SDL_Gamepad* open = SDL_GetGamepadFromID(ids[i])) {
            const char* serial = SDL_GetGamepadSerial(open);
            pad.serial = serial ? serial : "";
        }
        out.push_back(std::move(pad));
    }
    SDL_free(ids);
    return out;
}

// what SDL has of the gamepad behind one of its driver's pads, when exactly
// one fits (MatchSdlGamepad)
struct SdlPadExtra {
    std::optional<uint16_t> release;  // bcdDevice, where SDL has it
    std::string guid;                 // SDL_GUIDToString's
};
std::optional<SdlPadExtra> SdlExtraFor(const std::vector<SdlGamepadInfo>& gamepads,
                                       const rex::hid::PadDevice& device) {
    const auto id = MatchSdlGamepad(gamepads, device.name, device.info.vendor, device.info.product,
                                    device.identity.serial, device.identity.xinput_slot);
    if (!id) return std::nullopt;
    SdlPadExtra extra;
    if (const uint16_t release = SDL_GetGamepadProductVersionForID(*id)) extra.release = release;
    char guid[33] = {};
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(*id), guid, sizeof(guid));
    extra.guid = guid;
    return extra;
}

}  // namespace

rex::hid::PadState MergePadStates(const std::vector<rex::hid::PadState>& states) {
    rex::hid::PadState out;
    bool left = false, right = false;
    for (const rex::hid::PadState& s : states) {
        out.buttons |= s.buttons;
        out.left_trigger = std::max(out.left_trigger, s.left_trigger);
        out.right_trigger = std::max(out.right_trigger, s.right_trigger);
        if (!left && (s.thumb_lx || s.thumb_ly)) {
            out.thumb_lx = s.thumb_lx;
            out.thumb_ly = s.thumb_ly;
            left = true;
        }
        if (!right && (s.thumb_rx || s.thumb_ry)) {
            out.thumb_rx = s.thumb_rx;
            out.thumb_ry = s.thumb_ry;
            right = true;
        }
    }
    return out;
}

struct SeatDriver::Impl {
    rex::IInterfaceFactory* factory = nullptr;
    mutable LegacyAdapter band3;
    std::unique_ptr<rex::IDriver> sdl_owner;
    rex::hid::IInputDriver* sdl = nullptr;

    // a controller: which source has it and what it said at the last look
    struct Source {
        bool from_sdl = false;
        rex::hid::PadDeviceID id;
        rex::hid::PadDevice device;
        uint64_t order = 0;  // when it was first seen
    };

    mutable std::recursive_mutex mutex;
    mutable SeatTable table;
    mutable std::map<uint64_t, Source> sources;  // by key
    mutable std::map<uint64_t, uint64_t> sdl_keys;  // SDL's id -> key
    mutable uint64_t next_sdl_key = kSdlKeyBase + 1;
    mutable uint64_t next_order = 1;
    mutable rex::u64 band3_revision = ~0ull, sdl_revision = ~0ull;
    mutable std::string left_out;
    mutable bool leave_out_deck = true;
    mutable std::optional<Clock::time_point> settings_checked;
    mutable bool stale = true;
    // Shutdown ran: no source is read again
    bool shut_down = false;
    mutable rex::u64 revision = 1;
    // what each seat's device said at the last revision (name, PadInfo)
    mutable std::array<std::optional<std::pair<std::string, std::pair<rex::u16, rex::u16>>>, kPlayers> shown;

    // the sources and seats, when anything changed; mutex held
    void RefreshLocked() const {
        if (shut_down) return;
        const rex::u64 b = band3.GetDeviceRevision();
        const rex::u64 s = sdl ? sdl->GetDeviceRevision() : 0;
        const auto now = Clock::now();
        if (!settings_checked || now - *settings_checked >= kSettingsInterval) {
            settings_checked = now;
            std::string lo = REXCVAR_GET(left_out_controllers);
            const bool deck = REXCVAR_GET(leave_out_deck_controls);
            if (lo != left_out || deck != leave_out_deck) {
                left_out = std::move(lo);
                leave_out_deck = deck;
                stale = true;
                REXLOG_INFO("Input: assigning the players again for the controllers left out");
            }
        }
        if (!stale && b == band3_revision && s == sdl_revision) return;
        stale = false;
        band3_revision = b;
        sdl_revision = s;
        Rescan();
    }

    void Rescan() const {
        std::vector<rex::hid::PadDevice> listed;
        std::map<uint64_t, Source> next;
        auto keep = [&](uint64_t key, bool from_sdl, const rex::hid::PadDevice& d) {
            Source src;
            src.from_sdl = from_sdl;
            src.id = d.id;
            src.device = d;
            const auto old = sources.find(key);
            src.order = old != sources.end() ? old->second.order : next_order++;
            next.emplace(key, std::move(src));
        };
        band3.EnumerateDevices(listed);
        for (const rex::hid::PadDevice& d : listed) keep(d.id.value, false, d);
        if (sdl) {
            listed.clear();
            sdl->EnumerateDevices(listed);
            for (const rex::hid::PadDevice& d : listed) {
                auto [it, added] = sdl_keys.try_emplace(d.id.value, next_sdl_key);
                if (added) next_sdl_key++;
                keep(it->second, true, d);
            }
        }
        sources = std::move(next);

        // in the order they connected
        std::vector<std::pair<uint64_t, uint64_t>> by_order;
        for (const auto& [key, src] : sources) by_order.emplace_back(src.order, key);
        std::sort(by_order.begin(), by_order.end());
        std::vector<SeatSource> seats;
        const std::vector<SdlGamepadInfo> sdl_gamepads = sdl ? ListSdlGamepads() : std::vector<SdlGamepadInfo>{};
        for (const auto& [order, key] : by_order) {
            const Source& src = sources.at(key);
            SeatSource s;
            s.key = key;
            s.name = src.device.name;
            if (src.from_sdl) {
                rex::u8 subtype = 0x01;
                if (auto caps = sdl->GetDeviceCapabilities(src.id)) subtype = caps->subtype;
                const int slot = src.device.identity.xinput_slot;
                const auto extra = SdlExtraFor(sdl_gamepads, src.device);
                const SdlPadFacts facts =
                    ClassifySdlPad(src.device.name, src.device.info.vendor, src.device.info.product, subtype,
                                   slot >= 0 ? WindowsXInputSubtype(slot) : std::nullopt,
                                   extra ? extra->release : std::nullopt);
                // band3 lights a Stage Kit itself; no player
                s.skipped = facts.stage_kit;
                s.deck = facts.deck;
                // a Steam Input pad copying a controller SDL reads itself (Linux,
                // steam_input_direct)
                if (extra) {
                    const auto steam = SteamPadFor(extra->guid);
                    s.steam_copy = steam && steam->copy;
                }
                if (s.skipped) s.kind = DeviceKind::kStageKit;
                s.vendor = src.device.info.vendor;
                s.product = src.device.info.product;
                s.guid = SdlPadGuid(s.vendor, s.product, src.device.identity.serial);
            } else if (const auto found = band3.FindByPadInfo(src.device.info)) {
                s.guid = found->info.guid;
                s.kind = KindOf(found->info);
                s.virtual_player = VirtualInstrumentPlayer(found->info);
            }
            seats.push_back(std::move(s));
        }
        SeatOptions options;
        options.left_out = left_out;
        options.leave_out_deck = leave_out_deck;
        options.reserved = VirtualInstrumentPlayers();
        bool changed = table.Assign(std::move(seats), options);
        changed |= ShownChanged();
        if (changed) {
            revision++;
            LogPlayers();
        }
    }

    // whether a seat's first controller is another device than it showed
    bool ShownChanged() const {
        bool changed = false;
        for (uint32_t p = 0; p < kPlayers; p++) {
            std::optional<std::pair<std::string, std::pair<rex::u16, rex::u16>>> now;
            if (const auto* src = Front(p)) {
                now.emplace(src->device.name, std::make_pair(src->device.info.vendor, src->device.info.product));
            }
            if (now != shown[p]) changed = true;
            shown[p] = std::move(now);
        }
        return changed;
    }

    void LogPlayers() const {
        for (const InputDevice& d : table.Devices()) {
            if (d.player) REXLOG_INFO("Input: {} is player {}", d.name, d.player);
            else if (d.left_out) REXLOG_INFO("Input: {} is left out (left_out_controllers)", d.name);
            else if (d.deck_aside) REXLOG_INFO("Input: {} sits out beside another controller", d.name);
        }
    }

    const Source* Find(uint64_t key) const {
        const auto it = sources.find(key);
        return it == sources.end() ? nullptr : &it->second;
    }

    const Source* Front(uint32_t player) const {
        const auto& keys = table.Player(player);
        return keys.empty() ? nullptr : Find(keys.front());
    }

    rex::hid::IInputDriver* DriverOf(const Source& src) const {
        if (shut_down) return nullptr;
        return src.from_sdl ? sdl : static_cast<rex::hid::IInputDriver*>(&band3);
    }

    // seat p from a seat id
    static std::optional<uint32_t> SeatOf(rex::hid::PadDeviceID id) {
        if ((id.value & ~0xFFull) != kSeatIdBase) return std::nullopt;
        const rex::u64 p = (id.value & 0xFF) - 1;
        return p < kPlayers ? std::optional<uint32_t>(uint32_t(p)) : std::nullopt;
    }
};

SeatDriver::SeatDriver(rex::IInterfaceFactory* factory) : impl_(std::make_unique<Impl>()) {
    impl_->factory = factory;
}

SeatDriver::~SeatDriver() {
    std::lock_guard lock(g_running_mutex);
    if (g_running == this) g_running = nullptr;
}

rex::Result<void> SeatDriver::Initialize(rex::IDriverContext& context) {
    Impl& s = *impl_;
    AddIfSetUp(s.band3, CreateVirtualInstrumentDriver(), "virtual instrument");
    if (REXCVAR_GET(xbox360_wireless_adapter)) {
        AddIfSetUp(s.band3, CreateXbox360WirelessDriver(), "Xbox 360 wireless adapter");
    }
    if (REXCVAR_GET(hid_instruments)) {
        AddIfSetUp(s.band3, CreateHidInstrumentDriver(), "HID instruments");
        // SDL's copies of them stay out of SDL's list (v0.10 skipped them as
        // IsSdlCopyOfHidInstrument); before SDL's driver starts
        HideHidInstrumentsFromSdl();
    }
    if (REXCVAR_GET(midi_drums)) AddIfSetUp(s.band3, CreateMidiDrumsDriver(), "MIDI drums");
    if (REXCVAR_GET(midi_keys)) AddIfSetUp(s.band3, CreateMidiKeysDriver(), "MIDI keys");
    if (REXCVAR_GET(midi_guitar)) AddIfSetUp(s.band3, CreateMidiGuitarDriver(), "MIDI guitar");
    if (auto r = s.band3.Initialize(context); !r) return r;

    // the SDK's SDL driver, as band3's source for every other pad; before it
    // looks for gamepads, the controllers Steam Input hides shown to SDL
    // (Linux, steam_input_direct; v0.10's input_system did it)
    PrepareSteamInput();
    if (s.factory) {
        auto drivers = rex::SelectDrivers(*s.factory, rex::DriverType::kInput, "sdl3", context);
        if (drivers && !drivers->empty()) {
            s.sdl_owner = std::move(drivers->front());
            s.sdl = static_cast<rex::hid::IInputDriver*>(s.sdl_owner.get());
            REXLOG_INFO("input: band3 reads every other pad through the SDK's SDL driver");
        } else {
            REXLOG_WARN("input: the SDK's SDL driver didn't start ({}); only band3's own devices play",
                        drivers ? std::string("none") : drivers.error().GetDescription());
        }
    }
    {
        std::lock_guard lock(g_running_mutex);
        g_running = this;
    }
    // a Steam pad turning out to copy a controller (or not) assigns the players
    // again (Linux, steam_input_direct; nothing elsewhere)
    StartSteamPadWatch([] { WithSeatDriver([](SeatDriver& seats) { seats.SourcesChanged(); }); });
    return rex::Ok();
}

void SeatDriver::SourcesChanged() {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.stale = true;
    s.RefreshLocked();
}

void SeatDriver::Shutdown() {
    {
        std::lock_guard lock(g_running_mutex);
        if (g_running == this) g_running = nullptr;
    }
    Impl& s = *impl_;
    std::unique_ptr<rex::IDriver> sdl;
    {
        std::lock_guard lock(s.mutex);
        s.shut_down = true;
        sdl = std::move(s.sdl_owner);
        s.sdl = nullptr;
        s.sources.clear();
        s.sdl_keys.clear();
        s.table.Assign({}, SeatOptions{});
        s.revision++;
    }
    // outside the lock: SDL's driver waits on the UI thread, which may be in a
    // call here
    if (sdl) sdl->Shutdown();
    s.band3.Shutdown();
}

bool SeatDriver::Remap(const PlayerRoute& remap) {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.RefreshLocked();
    if (!s.table.Remap(remap)) return false;
    s.ShownChanged();
    s.revision++;
    REXLOG_INFO("Input: the game moved controllers between players: each takes player {}, {}, {}, {}'s",
                remap[0] + 1, remap[1] + 1, remap[2] + 1, remap[3] + 1);
    s.LogPlayers();
    return true;
}

void SeatDriver::FollowSettings() {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.settings_checked.reset();
    s.RefreshLocked();
}

void SeatDriver::GameStarted() {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.table.GameStarted();
}

std::vector<InputDevice> SeatDriver::Devices() const {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.RefreshLocked();
    return s.table.Devices();
}

std::optional<rex::hid::PadState> SeatDriver::ReadSource(uint64_t key) {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    const Impl::Source* src = s.Find(key);
    if (!src || !s.DriverOf(*src)) return std::nullopt;
    auto state = s.DriverOf(*src)->GetDeviceState(src->id);
    return state ? std::optional<rex::hid::PadState>(*state) : std::nullopt;
}

std::optional<rex::hid::PadCapabilities> SeatDriver::SourceCaps(uint64_t key) {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    const Impl::Source* src = s.Find(key);
    if (!src || !s.DriverOf(*src)) return std::nullopt;
    auto caps = s.DriverOf(*src)->GetDeviceCapabilities(src->id);
    return caps ? std::optional<rex::hid::PadCapabilities>(*caps) : std::nullopt;
}

std::optional<rex::hid::PadInfo> SeatDriver::SourceInfo(uint64_t key) const {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    const Impl::Source* src = s.Find(key);
    return src ? std::optional<rex::hid::PadInfo>(src->device.info) : std::nullopt;
}

std::optional<LegacyAdapter::Found> SeatDriver::FindBand3(const rex::hid::PadInfo& info) const {
    return impl_->band3.FindByPadInfo(info);
}

rex::u64 SeatDriver::GetDeviceRevision() const {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.RefreshLocked();
    return s.revision;
}

void SeatDriver::EnumerateDevices(std::vector<rex::hid::PadDevice>& out) {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.RefreshLocked();
    out.clear();
    for (uint32_t p = 0; p < kPlayers; p++) {
        const Impl::Source* src = s.Front(p);
        if (!src) continue;
        rex::hid::PadDevice d;
        d.id = {kSeatIdBase | (p + 1)};
        d.name = src->device.name;
        d.info = src->device.info;
        // the game's player p (v0.11's AssignOrdinals)
        d.identity.xinput_slot = int32_t(p);
        out.push_back(std::move(d));
    }
}

rex::Result<rex::hid::PadState> SeatDriver::GetDeviceState(rex::hid::PadDeviceID id) {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    const auto p = Impl::SeatOf(id);
    if (!p) return std::unexpected(rex::Error(rex::ErrorCategory::kNotFound, "no such seat"));
    std::vector<rex::hid::PadState> states;
    for (uint64_t key : s.table.Player(*p)) {
        if (const Impl::Source* src = s.Find(key); src && s.DriverOf(*src)) {
            if (auto state = s.DriverOf(*src)->GetDeviceState(src->id)) states.push_back(*state);
        }
    }
    if (states.empty()) return std::unexpected(rex::Error(rex::ErrorCategory::kNotFound, "the seat's controllers are gone"));
    return states.size() == 1 ? states.front() : MergePadStates(states);
}

rex::Result<rex::hid::PadCapabilities> SeatDriver::GetDeviceCapabilities(rex::hid::PadDeviceID id) {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    const auto p = Impl::SeatOf(id);
    const Impl::Source* src = p ? s.Front(*p) : nullptr;
    if (!src || !s.DriverOf(*src)) return std::unexpected(rex::Error(rex::ErrorCategory::kNotFound, "no such seat"));
    return s.DriverOf(*src)->GetDeviceCapabilities(src->id);
}

rex::Result<void> SeatDriver::SetDeviceVibration(rex::hid::PadDeviceID id, const rex::hid::PadVibration& vibration) {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    const auto p = Impl::SeatOf(id);
    if (!p) return std::unexpected(rex::Error(rex::ErrorCategory::kNotFound, "no such seat"));
    bool any = false;
    for (uint64_t key : s.table.Player(*p)) {
        if (const Impl::Source* src = s.Find(key); src && s.DriverOf(*src)) {
            any |= bool(s.DriverOf(*src)->SetDeviceVibration(src->id, vibration));
        }
    }
    if (!any) return std::unexpected(rex::Error(rex::ErrorCategory::kNotFound, "the seat's controllers are gone"));
    return rex::Ok();
}

bool WithSeatDriver(const std::function<void(SeatDriver&)>& fn) {
    std::lock_guard lock(g_running_mutex);
    if (!g_running) return false;
    fn(*g_running);
    return true;
}

}  // namespace band3::input
