#include "pw_audio_driver.h"

#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include <rex/apu/audio_driver.h>
#include <rex/driver.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/logging/logger.h>
#include <rex/settings_registry.h>

#include "audio_output_plan.h"
#include "pw_audio.h"
#include "src/settings.h"
#include "usb_mic_capture.h"

namespace band3::audio {

namespace {

class PipeWireDriver final : public rex::apu::IAudioDriver {
public:
    std::string_view GetName() const override { return kPipeWireDriver; }

    rex::Result<void> Initialize(rex::IDriverContext&) override {
        if (pw::Running()) return rex::Ok();
        return rex::Err(rex::ErrorCategory::kPlatform, "PipeWire isn't running (pipewire_audio)");
    }
    void Shutdown() override { CloseDevice(); }

    // always stereo: the SDK folds the game's 5.1 to it, with its gain and mute
    rex::Result<rex::u32> OpenDevice(rex::u32, rex::apu::AudioFill fill) override {
        constexpr rex::u32 kChannels = 2;
        const bool opened = pw::OpenGameOutput(
            [fill = std::move(fill)](std::span<float> stereo) mutable { fill(stereo, kChannels); });
        if (!opened) return rex::Err<rex::u32>(rex::ErrorCategory::kPlatform, "PipeWire has no output for band3");
        REXLOG_INFO("PipeWire audio: the game's sound plays through PipeWire");
        return kChannels;
    }
    void CloseDevice() override { pw::CloseGameOutput(); }
    bool IsDeviceLost() const override { return pw::GameOutputLost(); }
};

std::unique_ptr<rex::IDriver> CreatePipeWireDriver() { return std::make_unique<PipeWireDriver>(); }

constexpr rex::DriverRegistration kDrivers[] = {
    {rex::DriverType::kAudio, kPipeWireDriver, rex::GraphicsFamily::kNone, &CreatePipeWireDriver},
};

class Module final : public rex::Module, public rex::IDriverModule {
public:
    REX_MODULE_NAME("band3-audio")
    REX_SERVES(rex::IDriverModule)

    std::span<const rex::DriverRegistration> GetDrivers() const override { return kDrivers; }
};

#ifdef __linux__
OutputPlan CurrentPlan() {
    return PlanOutput({.pipewire_audio = REXCVAR_GET(pipewire_audio),
                       .pipewire_audio_frames = REXCVAR_GET(pipewire_audio_frames),
                       .usb_mics = REXCVAR_GET(usb_mics),
                       .usb_mic_monitor = REXCVAR_GET(usb_mic_monitor)});
}

// what SetUpOutput went by
std::optional<OutputPlan> g_plan;
#endif

}

rex::IModule& Band3AudioModule() {
    static Module module;
    return module;
}

void SetUpOutput() {
#ifdef __linux__
    g_plan = CurrentPlan();
    // an apu.driver of the player's own wins over this layer
    if (pw::Start()) {
        if (auto set = rex::GetSettingsRegistry().SetText(rex::SettingLayer::kTitle, "apu.driver", kPipeWireDriver);
            !set) {
            REXLOG_WARN("PipeWire audio: the SDK won't take band3's driver ({}); SDL plays the sound",
                        set.error().GetDescription());
        }
    } else {
        ConfigureUsbMicAudioBuffers();
    }
#endif
}

void StopOutput() { pw::Stop(); }

bool OutputChanged() {
#ifdef __linux__
    return g_plan && CurrentPlan() != *g_plan;
#else
    return false;
#endif
}

}
