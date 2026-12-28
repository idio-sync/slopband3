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

#include "src/Input/driver_follow.h"
#include "src/Input/driver_slot.h"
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

// an empty slot for one of band3's drivers the launcher starts and stops
DriverSlot* AddSlot(LegacyAdapter& adapter) {
    auto slot = std::make_unique<DriverSlot>();
    DriverSlot* at = slot.get();
    adapter.Add(std::move(slot));
    return at;
}

// starts `create`'s driver in `slot` when `on`, else leaves it empty, saying so
void StartIn(DriverSlot& slot, bool on, std::unique_ptr<rex::input::InputDriver> (*create)(),
             const char* what) {
    if (!on) {
        if (slot.running()) {
            slot.Restart(nullptr);
            REXLOG_INFO("input: band3's {} is off", what);
        }
        return;
    }
    if (slot.Restart(create)) {
        REXLOG_INFO("input: band3's {} is on", what);
    } else {
        REXLOG_WARN("input: band3's {} didn't set up; it's left out", what);
    }
}

// the instrument drivers' settings as they are now
InstrumentDriverSettings DriverSettingsNow() {
    InstrumentDriverSettings s;
    s.hid = REXCVAR_GET(hid_instruments);
    s.midi = {REXCVAR_GET(midi_drums), REXCVAR_GET(midi_drums_device), REXCVAR_GET(midi_drums_notes)};
    s.live = {REXCVAR_GET(midi_drums_pulse_ms), REXCVAR_GET(midi_drums_min_velocity),
              REXCVAR_GET(midi_drums_combos)};
    s.keys = {REXCVAR_GET(midi_keys), REXCVAR_GET(midi_keys_device)};
    s.guitar = {REXCVAR_GET(midi_guitar), REXCVAR_GET(midi_guitar_device),
                REXCVAR_GET(midi_guitar_overdrive_device)};
    return s;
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
    // the drivers the launcher's settings start and stop, in band3's adapter
    DriverSlot* hid_slot = nullptr;
    DriverSlot* midi_slot = nullptr;
    DriverSlot* keys_slot = nullptr;
    DriverSlot* guitar_slot = nullptr;
    // what they run with; set up by Initialize
    std::optional<DriverFollower> follower;
    // the title launched: they follow no more changes (as v0.10's once the
    // game had the input system)
    bool game_started = false;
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
            // an instrument the HID driver reads, which SDL opened before that
            // driver started (the launcher turned hid_instruments on): no
            // second player, as v0.10 left it out
            if (src.from_sdl && IsSdlCopyOfHidInstrument(src.device.info.vendor, src.device.info.product)) {
                continue;
            }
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

    // Before the game: restarts the HID and MIDI drivers whose settings
    // changed (`settle`: a MIDI one once they've settled), hands a running
    // MIDI drums driver its live settings, and assigns the players again after
    // any restart, as v0.10's input_system did. mutex held.
    void FollowDriversLocked(bool settle) {
        if (shut_down || game_started || !follower) return;
        const InstrumentDriverSettings wanted = DriverSettingsNow();
        const DriverRestarts due = settle ? follower->Due(wanted, Clock::now()) : follower->DueNow(wanted);
        if (due.live) UpdateMidiDrumsSettings();
        if (!due.hid && !due.midi && !due.keys && !due.guitar) return;
        if (due.hid) {
            StartIn(*hid_slot, wanted.hid, &CreateHidInstrumentDriver, "HID instruments");
            if (hid_slot->running()) {
                HideHidInstrumentsFromSdl();
            } else {
                ShowHidInstrumentsToSdl();
            }
        }
        if (due.midi) StartIn(*midi_slot, wanted.midi.enabled, &CreateMidiDrumsDriver, "MIDI drums");
        if (due.keys) StartIn(*keys_slot, wanted.keys.enabled, &CreateMidiKeysDriver, "MIDI keys");
        if (due.guitar) StartIn(*guitar_slot, wanted.guitar.enabled, &CreateMidiGuitarDriver, "MIDI guitar");
        // a device may read differently now; before the game the others close
        // up over one gone (SeatTable::Assign)
        stale = true;
        RefreshLocked();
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
    // the HID and MIDI drivers in slots, which the launcher's settings restart
    // (FollowDriverSettings)
    s.hid_slot = AddSlot(s.band3);
    s.midi_slot = AddSlot(s.band3);
    s.keys_slot = AddSlot(s.band3);
    s.guitar_slot = AddSlot(s.band3);
    const InstrumentDriverSettings started = DriverSettingsNow();
    StartIn(*s.hid_slot, started.hid, &CreateHidInstrumentDriver, "HID instruments");
    // SDL's copies of them stay out of SDL's list; before SDL's driver starts
    if (s.hid_slot->running()) HideHidInstrumentsFromSdl();
    StartIn(*s.midi_slot, started.midi.enabled, &CreateMidiDrumsDriver, "MIDI drums");
    StartIn(*s.keys_slot, started.keys.enabled, &CreateMidiKeysDriver, "MIDI keys");
    StartIn(*s.guitar_slot, started.guitar.enabled, &CreateMidiGuitarDriver, "MIDI guitar");
    s.follower.emplace(started);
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

void SeatDriver::FollowDriverSettings() {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    s.FollowDriversLocked(true);
}

void SeatDriver::GameStarted() {
    Impl& s = *impl_;
    std::lock_guard lock(s.mutex);
    // Play's last look: a MIDI change made just before it doesn't wait to settle
    s.FollowDriversLocked(false);
    s.game_started = true;
    s.table.GameStarted();
}

bool SeatDriver::AwaitsInstrument(uint32_t player) const {
    std::lock_guard lock(impl_->mutex);
    return impl_->table.AwaitsInstrument(player);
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
