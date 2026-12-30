#include "launcher_start.h"

namespace band3::launcher {

StartDecision DecideLauncher(const StartInputs& in) {
    // a harness run has no one to press Play unless it asks for the launcher
    // (band3ctl then drives it), and a relaunch already went past it, unless
    // it asks for it again: StartAgain drops --launcher, so only a restart
    // that adds it back has it (an update's, which opens on the hub)
    if (in.test_port && !in.launcher_flag) return {false, "skipped, test_port is set"};
    if (in.update_unfinished) return {true, "shown, an update was cut off and couldn't be undone"};
    if (in.report_crash) return {true, "shown, to report the last run's crash"};
    if (in.relaunched && in.launcher_flag) return {true, "shown, band3 restarted itself into it"};
    if (in.relaunched) return {false, "skipped, band3 relaunched itself"};
    if (!in.game_data_ok) return {true, "shown, the game data folder isn't usable"};
    if (in.launcher_flag) return {true, "shown, --launcher"};
    if (in.shift_held) return {true, "shown, Shift was held"};
    if (in.show_launcher) return {true, "shown, show_launcher is on"};
    return {false, "skipped, show_launcher is off"};
}

bool RestartsForInput(const RestartInputs& in) {
    return (in.backend_changed || in.gpu_changed || in.audio_changed) && in.saved && !in.test_port;
}

CloseAnswer AnswerClose(const CloseInputs& in) {
    if (in.installing) return CloseAnswer::kRefuse;
    if (in.editing && in.unsaved) return CloseAnswer::kAsk;
    return CloseAnswer::kClose;
}

bool LauncherWindowed(std::string_view launcher_window) { return launcher_window == "windowed"; }

bool WindowFullscreen(const WindowInputs& in) {
    if (in.launcher_up && in.launcher_windowed) return false;
    return in.game_fullscreen;
}

}
