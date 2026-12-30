#pragma once

// Whether band3 shows the launcher before the game starts. Decided once, in
// Band3App::OnFinalizePaths. And whether its window is fullscreen.

#include <string_view>

namespace band3::launcher {

struct StartInputs {
    // test_port is set: a test harness run
    bool test_port = false;
    // started again by relaunch::StartAgain (relaunch::WasRelaunched)
    bool relaunched = false;
    // CheckGameData passed on the folder the game would start with
    bool game_data_ok = true;
    // --launcher
    bool launcher_flag = false;
    // Shift held while band3 started (Windows only)
    bool shift_held = false;
    // the show_launcher setting
    bool show_launcher = true;
    // update/swap.toml is still there after this start tried to undo the
    // update it records (update::SwapUnfinished): band3's files may be half
    // swapped, so the hub says what to do and Play is refused
    bool update_unfinished = false;
    // the player picked Report in the notice about the last run's crash
    bool report_crash = false;
};

struct StartDecision {
    bool show = false;
    // why, for the log
    const char* reason = "";
};

// Never for a relaunch unless it asks for it with --launcher (an update's
// restart, which StartAgain gives --launcher=true), nor for a test run unless
// --launcher asks for it (a harness that drives the launcher itself); always
// when the game data is missing or the launcher is asked for (--launcher,
// Shift) or an update was cut off and couldn't be undone (the hub says what
// to do), a relaunch too; otherwise as show_launcher says.
StartDecision DecideLauncher(const StartInputs& in);

struct RestartInputs {
    // input_backend names another backend than the launcher's input system's
    // (input::InputBackendChanged)
    bool backend_changed = false;
    // Play saved band3.toml
    bool saved = false;
    // test_port is set: a test harness run
    bool test_port = false;
    // renderer needs another GPU than this run's (render::RendererRestartNeeded:
    // native, or the emulated GPU for emulated and both): the runtime's
    // graphics system was chosen before the launcher showed
    bool gpu_changed = false;
    // the audio output was opened before the launcher showed, for other
    // settings than these (audio::OutputChanged)
    bool audio_changed = false;
};

// Whether Play starts band3 again rather than the game, for a new input
// backend, a renderer that needs the other GPU or another audio output: none
// can be swapped while band3 runs (input_system.h, Band3App::OnConfigure), and
// a relaunch skips the launcher. The new run reads band3.toml, so only once
// it's saved; and never under the test harness, which follows this process.
// Otherwise the change applies at the next start.
bool RestartsForInput(const RestartInputs& in);

struct CloseInputs {
    // the launcher is installing an update (LauncherDialog::IsInstalling)
    bool installing = false;
    // the launcher is up and Play hasn't been pressed (LauncherDialog::IsEditing)
    bool editing = false;
    // the launcher has settings it hasn't saved (LauncherDialog::HasUnsavedChanges)
    bool unsaved = false;
};

enum class CloseAnswer {
    kClose,   // the window closes and band3 quits
    kRefuse,  // it stays open, nothing asked
    kAsk,     // it stays open and the launcher asks (LauncherDialog::RequestQuit)
};

// The window's close button, Alt+F4 or the system's close: refused while an
// update installs (band3's files are moving, and it restarts itself once
// they're in place), asked about while the launcher has unsaved settings,
// otherwise closed. band3's own Quit doesn't come here.
CloseAnswer AnswerClose(const CloseInputs& in);

// launcher_window: "windowed" keeps the launcher in a window whatever the
// game's window mode is; "game" (and anything else) follows it
bool LauncherWindowed(std::string_view launcher_window);

struct WindowInputs {
    // the fullscreen setting: always the game's, never the launcher's own
    bool game_fullscreen = false;
    // the launcher is showing, or is about to
    bool launcher_up = false;
    // LauncherWindowed
    bool launcher_windowed = false;
};

// Whether band3's window is fullscreen: the launcher and the game share it.
bool WindowFullscreen(const WindowInputs& in);

}
