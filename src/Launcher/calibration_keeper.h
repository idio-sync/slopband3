#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include "src/Game/calibration_presets.h"

// The calibration presets while band3 runs: their file, what the game plays
// through now, and the notice when a preset goes with that and isn't the one
// in use (src/Game/calibration_presets.h). On the UI thread, as SDL's displays
// are its.

namespace band3::launcher {

class CalibrationKeeper {
public:
    // `user_data`: the folder calibrations.toml is in, known once the game is up
    explicit CalibrationKeeper(std::function<std::filesystem::path()> user_data);

    // each UI frame; looks at the devices once a second
    void Poll();
    const calibration::Store& Presets();
    // "" or why it couldn't be written (the presets are then as they were)
    std::string Save(calibration::Store next);
    // the devices, as last looked at
    const calibration::Setup& Now() const { return setup_; }

private:
    void Load();

    std::function<std::filesystem::path()> user_data_;
    calibration::Store store_;
    bool loaded_ = false;
    // the file couldn't be read nor moved out of the way, so it isn't written over
    bool stuck_ = false;
    calibration::Setup setup_;
    calibration::SetupWatch watch_;
    double next_look_ = 0;
};

}  // namespace band3::launcher
