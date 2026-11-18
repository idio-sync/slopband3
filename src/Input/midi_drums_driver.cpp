#include "midi_drums_driver.h"
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <rex/logging/logger.h>
#include "midi_port.h"
#include "src/settings.h"
#include "xinput_state.h"

namespace band3::input {

using rex::X_RESULT;
using rex::X_STATUS;
using rex::input::DeviceId;
using rex::input::DeviceInfo;

namespace {

// clear of the SDK drivers' ids and band3's others ("B3VI", "B3HI", "B3MK")
constexpr uint64_t kDeviceIdBase = 0x42334D4900000000ull;  // "B3MI"
constexpr std::string_view kGuidPrefix = "band3-midi:";
// counts across drivers, since the launcher restarts the driver inside one
// input system, which never takes an id back
std::atomic<uint64_t> g_generation{0};
// how many notes the Lab shows
constexpr size_t kRecentHits = 12;

// The settings the kit reads as it plays, as they are now: the ones a running
// driver follows without a restart (UpdateMidiDrumsSettings). UI thread, or
// Setup's.
midi_drums::Settings LiveSettings() {
    midi_drums::Settings settings;
    settings.pulse = std::chrono::milliseconds(REXCVAR_GET(midi_drums_pulse_ms));
    settings.min_velocity = static_cast<uint8_t>(REXCVAR_GET(midi_drums_min_velocity));
    settings.combos = REXCVAR_GET(midi_drums_combos);
    return settings;
}

class MidiDrumsDriver final : public rex::input::InputDriver {
public:
    MidiDrumsDriver()
        : InputDriver(nullptr, 0),
          kit_(midi_drums::DefaultNoteMap(), {}),
          midi_("MIDI drums", "band3 drums") {}
    ~MidiDrumsDriver() override { Stop(); }

    X_STATUS Setup() override {
        midi_drums::NoteMap notes = midi_drums::DefaultNoteMap();
        for (const auto& bad : midi_drums::ApplyOverrides(notes, REXCVAR_GET(midi_drums_notes))) {
            REXLOG_WARN("MIDI drums: ignoring the note override \"{}\" (expected note=Part, "
                        "e.g. 44=Kick)", bad);
        }
        {
            const midi_drums::Settings settings = LiveSettings();
            std::lock_guard<std::mutex> lock(mutex_);
            kit_ = midi_drums::Kit(notes, settings);
            min_velocity_ = settings.min_velocity;
        }
        if (!midi_.Start(
                REXCVAR_GET(midi_drums_device),
                [this](std::span<const uint8_t> message) { OnMessage(message); },
                [this](const std::string& port) { OnPort(port); })) {
            return X_STATUS_UNSUCCESSFUL;
        }

        {
            std::lock_guard<std::mutex> lock(driver_mutex());
            driver() = this;
        }
        return X_STATUS_SUCCESS;
    }

    void EnumerateDevices(std::vector<DeviceInfo>& out) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id_ == DeviceId::kInvalid) return;
        DeviceInfo info;
        info.id = id_;
        info.name = "MIDI drums: " + port_;
        info.guid = std::string(kGuidPrefix) + port_;
        info.synthetic = false;
        out.push_back(std::move(info));
    }

    X_RESULT GetDeviceState(DeviceId id, rex::input::X_INPUT_STATE* out_state) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id == DeviceId::kInvalid || id != id_) return X_ERROR_DEVICE_NOT_CONNECTED;
        const Gamepad360 g = EncodeDrums(kit_.State(midi_drums::Clock::now()));
        if (std::memcmp(&g, &last_, sizeof(g)) != 0) {
            last_ = g;
            packet_number_++;
        }
        if (out_state) {
            out_state->packet_number = packet_number_;
            StoreGamepad(g, out_state->gamepad);
        }
        return X_ERROR_SUCCESS;
    }

    X_RESULT GetDeviceCapabilities(DeviceId id, uint32_t,
                                   rex::input::X_INPUT_CAPABILITIES* out_caps) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id == DeviceId::kInvalid || id != id_) return X_ERROR_DEVICE_NOT_CONNECTED;
        if (out_caps) StoreCaps(DrumCaps(true), *out_caps);
        return X_ERROR_SUCCESS;
    }

    X_RESULT SetDeviceVibration(DeviceId id, rex::input::X_INPUT_VIBRATION*) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return id != DeviceId::kInvalid && id == id_ ? X_ERROR_SUCCESS
                                                     : X_ERROR_DEVICE_NOT_CONNECTED;
    }

    X_RESULT GetDeviceKeystroke(DeviceId id, uint32_t, rex::input::X_INPUT_KEYSTROKE*) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return id != DeviceId::kInvalid && id == id_ ? X_ERROR_EMPTY
                                                     : X_ERROR_DEVICE_NOT_CONNECTED;
    }

    // the one running driver, for GetMidiDrumsStatus
    static std::mutex& driver_mutex() {
        static std::mutex mutex;
        return mutex;
    }
    static MidiDrumsDriver*& driver() {
        static MidiDrumsDriver* running = nullptr;
        return running;
    }

    // the settings the kit reads as it plays, changed while it runs
    void Update(const midi_drums::Settings& settings) {
        std::lock_guard<std::mutex> lock(mutex_);
        kit_.SetSettings(settings);
        min_velocity_ = settings.min_velocity;
    }

    MidiDrumsStatus Status() {
        MidiDrumsStatus status;
        status.running = true;
        status.ports = midi_.ports();
        std::lock_guard<std::mutex> lock(mutex_);
        status.port = id_ != DeviceId::kInvalid ? port_ : std::string();
        status.recent.assign(recent_.begin(), recent_.end());
        status.min_velocity = min_velocity_;
        return status;
    }

private:
    // RtMidi's thread, for every message from the open port
    void OnMessage(std::span<const uint8_t> message) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto hit = kit_.Receive(message, midi_drums::Clock::now());
        if (!hit) return;
        recent_.push_back(*hit);
        if (recent_.size() > kRecentHits) recent_.pop_front();
    }

    // the port's watcher thread, when the port opens (its name) or closes (empty)
    void OnPort(const std::string& port) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (port.empty()) {
            id_ = DeviceId::kInvalid;
            return;
        }
        port_ = port;
        // a new id reads as a new controller
        id_ = static_cast<DeviceId>(kDeviceIdBase + ++g_generation);
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(driver_mutex());
            if (driver() == this) driver() = nullptr;
        }
        midi_.Stop();
    }

    // shared by RtMidi's thread, the port's watcher thread, guest threads, the
    // Lab and the launcher (Update)
    std::mutex mutex_;
    midi_drums::Kit kit_;
    uint8_t min_velocity_ = 0;
    DeviceId id_ = DeviceId::kInvalid;
    std::string port_;
    std::deque<midi_drums::Hit> recent_;
    Gamepad360 last_{};
    uint32_t packet_number_ = 0;

    // last, so it goes first: its threads call into the members above
    MidiPort midi_;
};

}

std::unique_ptr<rex::input::InputDriver> CreateMidiDrumsDriver() {
    return std::make_unique<MidiDrumsDriver>();
}

bool IsMidiDrums(const DeviceInfo& device) { return device.guid.starts_with(kGuidPrefix); }

void UpdateMidiDrumsSettings() {
    const midi_drums::Settings settings = LiveSettings();
    std::lock_guard<std::mutex> lock(MidiDrumsDriver::driver_mutex());
    if (auto* driver = MidiDrumsDriver::driver()) driver->Update(settings);
}

MidiDrumsStatus GetMidiDrumsStatus() {
    std::lock_guard<std::mutex> lock(MidiDrumsDriver::driver_mutex());
    auto* driver = MidiDrumsDriver::driver();
    return driver ? driver->Status() : MidiDrumsStatus{};
}

}
