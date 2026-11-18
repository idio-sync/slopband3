#include "pw_audio_driver.h"
#include <array>
#include <atomic>
#include <thread>
#include <rex/audio/audio_driver.h>
#include <rex/audio/audio_system.h>
#include <rex/audio/conversion.h>
#include <rex/audio/downmix.h>
#include <rex/audio/flags.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/thread.h>
#include "pw_audio.h"

namespace band3::audio {

namespace {

// the SDK's status codes (their macros name it unqualified)
using rex::X_STATUS;

// an XAudio render frame, as the SDK's SDL driver takes it
constexpr uint32_t kChannels = 6;
constexpr uint32_t kChannelSamples = 256;

class PwAudioDriver : public rex::audio::AudioDriver {
public:
    PwAudioDriver(rex::memory::Memory* memory, rex::thread::Semaphore* semaphore, int stream)
        : AudioDriver(memory), semaphore_(semaphore), stream_(stream) {}

    bool Initialize() {
        if (!pw::OpenGameStream(stream_)) return false;
        // lets the game render a frame for each the speakers play
        releaser_ = std::thread([this] {
            while (true) {
                const int played = pw::WaitGameFramesPlayed(stream_);
                if (stopping_.load()) return;
                if (played > 0) semaphore_->Release(played, nullptr);
            }
        });
        return true;
    }

    void Shutdown() {
        stopping_.store(true);
        pw::CloseGameStream(stream_);
        if (releaser_.joinable()) releaser_.join();
    }

    void SubmitFrame(uint32_t frame_ptr) override {
        const auto* input = memory_->TranslateVirtual<float*>(frame_ptr);
        std::array<float, kChannelSamples * 2> stereo;
        if (REXCVAR_GET(audio_mute)) {
            stereo.fill(0.0f);
        } else {
            rex::audio::conversion::sequential_6_BE_to_interleaved_2_LE(
                stereo.data(), input, kChannelSamples, rex::audio::GetStereoFold(),
                rex::audio::GetOutputGain());
        }
        if (!pw::WriteGameFrame(stream_, stereo.data(), kChannelSamples) && !reported_full_) {
            reported_full_ = true;
            REXLOG_WARN("PipeWire audio: the game ran ahead of the speakers; a frame was dropped");
        }
    }

private:
    rex::thread::Semaphore* semaphore_;
    int stream_;
    std::thread releaser_;
    std::atomic<bool> stopping_{false};
    bool reported_full_ = false;
};

class PwAudioSystem : public rex::audio::AudioSystem {
public:
    explicit PwAudioSystem(rex::runtime::FunctionDispatcher* function_dispatcher)
        : AudioSystem(function_dispatcher) {}

protected:
    void Initialize() override { AudioSystem::Initialize(); }

    X_STATUS CreateDriver(size_t index, rex::thread::Semaphore* semaphore,
                          rex::audio::AudioDriver** out_driver) override {
        auto* driver = new PwAudioDriver(memory_, semaphore, static_cast<int>(index));
        if (!driver->Initialize()) {
            delete driver;
            return X_STATUS_UNSUCCESSFUL;
        }
        static_assert(kChannels == 6);
        REXLOG_INFO("PipeWire audio: the game's sound (client {}) plays through PipeWire", index);
        *out_driver = driver;
        return X_STATUS_SUCCESS;
    }

    void DestroyDriver(rex::audio::AudioDriver* driver) override {
        auto* pw_driver = static_cast<PwAudioDriver*>(driver);
        pw_driver->Shutdown();
        delete pw_driver;
    }
};

}

std::unique_ptr<rex::system::IAudioSystem> CreatePwAudioSystem(
    rex::runtime::FunctionDispatcher* function_dispatcher) {
    return std::make_unique<PwAudioSystem>(function_dispatcher);
}

}
