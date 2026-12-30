#include "calibration_keeper.h"
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <rex/logging/logger.h>
#include <chrono>
#include <utility>
#include "src/Audio/pw_audio.h"
#include "src/Content/save_import.h"
#include "src/Hooks/calibration.h"
#include "src/notices.h"
#include "src/sdk_compat/filesystem.h"
#include "src/settings.h"
#include "launcher_platform.h"

namespace band3::launcher {

namespace {

double Seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// What the game plays through, by name: an ID is only good while the device
// stays plugged in. What can't be told is left empty.
calibration::Setup ReadSetup() {
    calibration::Setup setup;
    setup.crt = REXCVAR_GET(crt_output);
    // Remote Desktop's own sound and display say nothing about this PC's
    if (RemoteSession()) return setup;
    // SDL keeps the default device's name while its audio is up; this opens
    // nothing. With PipeWire playing instead, SDL's default isn't what's heard.
    if (SDL_WasInit(SDL_INIT_AUDIO) && !audio::pw::Running()) {
        if (const char* name = SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK)) setup.audio_device = name;
    }
    setup.display = DisplayNameOfWindow();
    return setup;
}

}  // namespace

CalibrationKeeper::CalibrationKeeper(std::function<std::filesystem::path()> user_data)
    : user_data_(std::move(user_data)) {}

void CalibrationKeeper::Load() {
    if (loaded_ || !user_data_) return;
    loaded_ = true;
    calibration::LoadResult result = calibration::LoadStore(user_data_(), save_import::NowStamp());
    store_ = std::move(result.store);
    if (!result.problem.empty()) {
        stuck_ = result.broken.empty();
        REXLOG_WARN("calibration: calibrations.toml can't be read: {}; {}", result.problem,
                    stuck_ ? "it couldn't be moved aside either, so nothing is saved over it"
                           : "kept as " + rex::string::PathToUTF8(result.broken.filename()));
    }
    for (const std::string& name : result.dropped) {
        REXLOG_WARN("calibration: left out the preset '{}' in calibrations.toml: its name or numbers aren't usable",
                    name);
    }
}

const calibration::Store& CalibrationKeeper::Presets() {
    Load();
    return store_;
}

std::string CalibrationKeeper::Save(calibration::Store next) {
    Load();
    if (stuck_) return "calibrations.toml can't be read, and band3 couldn't move it aside";
    std::string error = calibration::SaveStore(user_data_ ? user_data_() : std::filesystem::path(), next);
    if (error.empty()) {
        store_ = std::move(next);
    } else {
        REXLOG_ERROR("calibration: {}", error);
    }
    return error;
}

void CalibrationKeeper::Poll() {
    const double now = Seconds();
    if (now < next_look_) return;
    next_look_ = now + 1;
    setup_ = ReadSetup();
    const calibration::Game game = calibration::Status();
    // (the folders are known by then)
    if (game.ready) Load();
    const auto offer = watch_.Step(now, setup_, game, store_);
    if (!offer) return;
    const std::string& name = store_.presets[*offer].name;
    REXLOG_INFO("calibration: '{}' goes with this setup (audio '{}', display '{}', CRT {}) and isn't in use", name,
                setup_.audio_device, setup_.display, setup_.crt ? "on" : "off");
    notices::Post({.key = "calibration",
                   .title = "Calibration",
                   .line = "'" + name + "' matches this setup. Switch in the pause menu."});
}

}  // namespace band3::launcher
