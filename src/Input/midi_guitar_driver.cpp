#include "midi_guitar_driver.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include <rex/logging/logger.h>
#include "midi_port.h"
#include "song_state.h"
#include "src/settings.h"
#include "xinput_state.h"

namespace band3::input {

using rex::X_RESULT;
using rex::X_STATUS;
using rex::input::DeviceId;
using rex::input::DeviceInfo;

namespace {

// clear of the SDK drivers' ids and band3's others ("B3VI", "B3HI", "B3MI",
// "B3MK")
constexpr uint64_t kDeviceIdBase = 0x42334D4700000000ull;  // "B3MG"
constexpr std::string_view kGuidPrefix = "band3-midiguitar:";
// counts across drivers, since the launcher restarts the driver inside one
// input system, which never takes an id back
std::atomic<uint64_t> g_generation{0};
// how many events the Lab shows
constexpr size_t kRecentEvents = 12;
// the port name the test harness's guitar reports
constexpr std::string_view kHarnessPort = "harness";

// The settings the guitar plays by, as they are now. Read as it plays rather
// than handed over by the launcher, so a change takes in the launcher and in
// the game alike, without a restart. A list that doesn't parse leaves its
// default, and says so once.
struct LiveSettings {
    midi_guitar::Settings settings;
    bool bad_channels = false;
    bool bad_tuning = false;
};

LiveSettings ReadSettings() {
    LiveSettings live;
    const std::string& channels = REXCVAR_GET(midi_guitar_channels);
    const std::string& tuning = REXCVAR_GET(midi_guitar_tuning);
    if (const auto parsed = midi_guitar::ParseChannels(channels)) {
        live.settings.channels = *parsed;
    } else {
        live.bad_channels = true;
    }
    if (const auto parsed = midi_guitar::ParseTuning(tuning)) {
        live.settings.open_notes = *parsed;
    } else {
        live.bad_tuning = true;
    }
    live.settings.overdrive_cc =
        static_cast<uint8_t>(std::clamp(REXCVAR_GET(midi_guitar_overdrive_cc), 0, 119));
    live.settings.invert_pedal = REXCVAR_GET(midi_guitar_invert_pedal);
    return live;
}

class MidiGuitarDriver final : public rex::input::InputDriver {
public:
    MidiGuitarDriver()
        : InputDriver(nullptr, 0),
          guitar_({}),
          midi_("MIDI guitar", "band3 guitar"),
          pedal_midi_("MIDI guitar pedal", "band3 guitar pedal") {}
    ~MidiGuitarDriver() override { Stop(); }

    X_STATUS Setup() override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            FollowSettings();
            // only ever under the harness, which is what it's for
            test_device_ = REXCVAR_GET(midi_guitar_test_device) && REXCVAR_GET(test_port) != 0;
        }
        REXLOG_INFO("MIDI guitar: experimental; strings on channels {}, tuned {}",
                    REXCVAR_GET(midi_guitar_channels), REXCVAR_GET(midi_guitar_tuning));
        if (test_device_) {
            REXLOG_INFO("MIDI guitar: the harness's guitar connects with its first message");
        }
        if (!midi_.Start(
                REXCVAR_GET(midi_guitar_device),
                [this](std::span<const uint8_t> message) { OnMessage(message); },
                [this](const std::string& port) { OnPort(port); })) {
            return X_STATUS_UNSUCCESSFUL;
        }
        // the pedal's own port, if it has one: its controllers only, so a
        // keyboard lent for its sustain jack plays no strings
        if (const std::string& pedal = REXCVAR_GET(midi_guitar_overdrive_device); !pedal.empty()) {
            pedal_midi_.Start(
                pedal,
                [this](std::span<const uint8_t> message) {
                    if (message.empty() || (message[0] & 0xF0) != 0xB0) return;
                    OnMessage(message);
                },
                [this](const std::string& port) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    pedal_port_ = port;
                });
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
        info.name = "MIDI guitar: " + port_;
        info.guid = std::string(kGuidPrefix) + port_;
        info.synthetic = false;
        out.push_back(std::move(info));
    }

    X_RESULT GetDeviceState(DeviceId id, rex::input::X_INPUT_STATE* out_state) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id == DeviceId::kInvalid || id != id_) return X_ERROR_DEVICE_NOT_CONNECTED;
        FollowSettings();
        last_in_ = guitar_.State(midi_guitar::Clock::now(), CurrentKeysMode());
        RememberTimed();
        const Gamepad360 g = EncodeProGuitar(last_in_);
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
        if (out_caps) StoreCaps(ProGuitarCaps(ProGuitarModel::kSquier), *out_caps);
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

    // the one running driver, for GetMidiGuitarStatus and InjectMidiGuitarMessage
    static std::mutex& driver_mutex() {
        static std::mutex mutex;
        return mutex;
    }
    static MidiGuitarDriver*& driver() {
        static MidiGuitarDriver* running = nullptr;
        return running;
    }

    // the harness's message, as from the port; the harness's guitar connects
    // with the first one while no port is open
    void Inject(std::span<const uint8_t> message) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (test_device_ && id_ == DeviceId::kInvalid) Connect(std::string(kHarnessPort));
        Receive(message);
    }

    MidiGuitarStatus Status() {
        MidiGuitarStatus status;
        status.running = true;
        status.ports = midi_.ports();
        status.mode = CurrentKeysMode();
        std::lock_guard<std::mutex> lock(mutex_);
        status.port = id_ != DeviceId::kInvalid ? port_ : std::string();
        status.pedal_port = pedal_port_;
        status.recent.assign(recent_.begin(), recent_.end());
        status.settings = guitar_.settings();
        status.frets = last_in_.frets;
        status.velocities = last_in_.velocities;
        status.pedal = guitar_.pedal_down();
        status.bad_channels = bad_channels_;
        status.bad_tuning = bad_tuning_;
        return status;
    }

private:
    // RtMidi's threads, for every message from the open ports
    void OnMessage(std::span<const uint8_t> message) {
        std::lock_guard<std::mutex> lock(mutex_);
        Receive(message);
    }

    // under mutex_
    void Receive(std::span<const uint8_t> message) {
        FollowSettings();
        auto event = guitar_.Receive(message, midi_guitar::Clock::now(), CurrentKeysMode());
        RememberTimed();
        if (event) Remember(std::move(*event));
    }

    // under mutex_: the settings as they are now, from the next message or read on
    void FollowSettings() {
        const LiveSettings live = ReadSettings();
        if (live.bad_channels && !bad_channels_) {
            REXLOG_WARN("MIDI guitar: midi_guitar_channels \"{}\" isn't six channels (1-16 or -), "
                        "low E first; playing the default 6 5 4 3 2 1",
                        REXCVAR_GET(midi_guitar_channels));
        }
        if (live.bad_tuning && !bad_tuning_) {
            REXLOG_WARN("MIDI guitar: midi_guitar_tuning \"{}\" isn't six notes, low E first; "
                        "playing standard tuning, E2 A2 D3 G3 B3 E4",
                        REXCVAR_GET(midi_guitar_tuning));
        }
        bad_channels_ = live.bad_channels;
        bad_tuning_ = live.bad_tuning;
        if (!(live.settings == guitar_.settings())) guitar_.SetSettings(live.settings);
    }

    // under mutex_: the menu plucks the guitar let go since it was last asked
    void RememberTimed() {
        for (midi_guitar::Event& event : guitar_.TakeTimedEvents()) Remember(std::move(event));
    }

    // under mutex_
    void Remember(midi_guitar::Event event) {
        recent_.push_back(std::move(event));
        if (recent_.size() > kRecentEvents) recent_.pop_front();
    }

    // under mutex_: reports the guitar on `port`, with a new id, which reads
    // as a new controller
    void Connect(const std::string& port) {
        port_ = port;
        id_ = static_cast<DeviceId>(kDeviceIdBase + ++g_generation);
    }

    // the port's watcher thread, when the port opens (its name) or closes (empty)
    void OnPort(const std::string& port) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (port.empty()) {
            id_ = DeviceId::kInvalid;
            return;
        }
        Connect(port);
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(driver_mutex());
            if (driver() == this) driver() = nullptr;
        }
        pedal_midi_.Stop();
        midi_.Stop();
    }

    // shared by RtMidi's threads, the ports' watcher threads, guest threads,
    // the Lab, the launcher and the harness (Inject)
    std::mutex mutex_;
    midi_guitar::Guitar guitar_;
    bool bad_channels_ = false;
    bool bad_tuning_ = false;
    // midi_guitar_test_device, under the harness
    bool test_device_ = false;
    DeviceId id_ = DeviceId::kInvalid;
    std::string port_;
    std::string pedal_port_;
    std::deque<midi_guitar::Event> recent_;
    ProGuitarInputs last_in_{};
    Gamepad360 last_{};
    uint32_t packet_number_ = 0;

    // last, so they go first: their threads call into the members above
    MidiPort midi_;
    MidiPort pedal_midi_;
};

}

std::unique_ptr<rex::input::InputDriver> CreateMidiGuitarDriver() {
    return std::make_unique<MidiGuitarDriver>();
}

bool IsMidiGuitar(const DeviceInfo& device) { return device.guid.starts_with(kGuidPrefix); }

MidiGuitarStatus GetMidiGuitarStatus() {
    std::lock_guard<std::mutex> lock(MidiGuitarDriver::driver_mutex());
    auto* driver = MidiGuitarDriver::driver();
    return driver ? driver->Status() : MidiGuitarStatus{};
}

bool InjectMidiGuitarMessage(std::span<const uint8_t> message) {
    std::lock_guard<std::mutex> lock(MidiGuitarDriver::driver_mutex());
    auto* driver = MidiGuitarDriver::driver();
    if (!driver) return false;
    driver->Inject(message);
    return true;
}

}
