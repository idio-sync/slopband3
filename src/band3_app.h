// band3 - ReXGlue Recompiled Project
//
// This file is yours to edit. 'rexglue migrate' will NOT overwrite it.
// Customize your app by overriding virtual hooks from rex::ReXApp.

#pragma once

#include <rex/rex_app.h>
#include <rex/system/gpu_plugin.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/flags.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/achievement_icon_cache.h>
#include <rex/ui/overlay/achievement_notification.h>
#include <rex/ui/window.h>
#include <rex/ui/window_listener.h>
#include <imgui.h>

#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <vector>

#include "build_tag.h"
#include "config.h"
#include "crash_trace.h"
#include "app_quit.h"
#include "game_writes.h"
#include "gpu_clock_watch.h"
#include "guest_memory_file.h"
#include "notices.h"
#include "paths.h"
#include "relaunch.h"
#include "resource_stats.h"
#include "perf_log.h"
#include "settings.h"
#include "stall_watch.h"
#include "steam_deck.h"
#include "Audio/pw_audio.h"
#include "Audio/pw_audio_driver.h"
#include "Audio/usb_mic_capture.h"
#include "Content/content_hooks.h"
#include "Content/game_song_list.h"
#include "Content/live_content.h"
#include "Content/content_import.h"
#include "Content/save_import.h"
#include "Game/SongCache.h"
#include "Game/overshell_pc_menu.h"
#include "Groovy/groovy_sender.h"
#include "History/score_history.h"
#include "Hooks/deluxe_settings.h"
#include "Hooks/frame_pacing.h"
#include "Input/input_system.h"
#include "Input/instrument_lab.h"
#include "Video/music_video.h"
#include "Video/visualizer.h"
#include "Video/music_video_icon.h"
#include "Hooks/open_flash_texture.h"
#include "Input/menu_shortcut_dialog.h"
#include "Input/mouse_cursor_dialog.h"
#include "Input/virtual_instrument.h"
#include "Launcher/band3_binds.h"
#include "Launcher/game_data_check.h"
#include "Launcher/ingame_settings_dialog.h"
#include "Launcher/fullscreen_key.h"
#include "Launcher/key_capture.h"
#include "Launcher/launcher_cvars.h"
#include "Launcher/launcher_dialog.h"
#include "Launcher/launcher_platform.h"
#include "Launcher/launcher_start.h"
#include "Launcher/launcher_style.h"
#include "Launcher/ui/fps_counter.h"
#include "Launcher/ui/theme.h"
#include "Launcher/mic_meter.h"
#include "Net/discord.h"
#include "Net/home_assistant.h"
#include "Net/scrobble.h"
#include "Net/song_requests.h"
#include "Lights/lights.h"
#include "Net/lan_play.h"
#include "Net/liveless_join.h"
#include "Net/liveless_rooms.h"
#include "Net/online_hooks.h"
#include "Hooks/head_to_head_gauge_dialog.h"
#include "Hooks/profile_xam.h"
#include "Net/http_server.h"
#include "Net/song_pick_qr.h"
#include "Net/update_notice.h"
#include "Net/update_startup.h"
#include "Render/gpu_view.h"
#include "Render/native_view.h"
#include "Render/renderer_switch.h"
#include "Render/scene_capture.h"
#include "Render/sync_gpu/native_only.h"
#include "Render/sync_gpu/sync_graphics_system.h"
#include "Test/test_server.h"

// band3's FPS counter (src/Launcher/ui/fps_counter.h): always attached, and
// draws nothing while debug_overlay is off, so the setting can be flipped in
// the in-game settings. Under band3's menus, and takes no input.
class FpsCounterDialog : public rex::ui::ImGuiDialog {
 public:
  explicit FpsCounterDialog(rex::ui::ImGuiDrawer* imgui_drawer)
      : rex::ui::ImGuiDialog(imgui_drawer) {}

  // hidden while the launcher is up
  void set_hidden(bool hidden) { hidden_ = hidden; }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (hidden_ || !REXCVAR_GET(debug_overlay)) return;
    UpdateGameRate();
    namespace ui = band3::launcher::ui;
    band3::launcher::SetScale(band3::launcher::ScaleFor(io.DisplaySize));
    ui::SetLook(ui::LookFromSetting(REXCVAR_GET(launcher_style)));
    // the rate the cap paces, else the emulated console's refresh (60 unless set)
    const double target = band3::pacing::GameHz();
    const ui::FpsCounterStyle style = ui::FpsCounterStyleFrom(REXCVAR_GET(fps_counter_style));
    ui::FpsReading reading{
        .game_fps = game_fps_,
        .target_fps = target > 0 ? target : 60.0,
        .window_fps = io.Framerate,
        .latency_ms = band3::render::RecentPaintLatencyMs(),
    };
    // the computer's, sampled only while Detailed shows (resource_stats.h)
    if (style == ui::FpsCounterStyle::kDetailed) {
      const band3::resources::Stats stats = band3::resources::Latest();
      reading.resources = true;
      reading.cpu_percent = stats.cpu_percent;
      reading.ram_bytes = stats.ram_bytes;
      reading.gpu_percent = stats.gpu_percent;
      reading.gpu_memory_bytes = stats.gpu_memory_bytes;
    }
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("band3##fps_counter", nullptr, flags)) {
      ui::DrawFpsCounter(ImGui::GetWindowDrawList(), io, reading, style,
                         ui::ScreenCornerFrom(REXCVAR_GET(fps_counter_corner)));
    }
    ImGui::End();
  }

 private:
  // the game's Presents a second, over the last half second or more
  void UpdateGameRate() {
    const auto now = std::chrono::steady_clock::now();
    const uint64_t frames = band3::render::GamePresentCount();
    const double seconds = std::chrono::duration<double>(now - rate_since_).count();
    if (seconds < 0.5) return;
    game_fps_ = (frames - rate_frames_) / seconds;
    rate_frames_ = frames;
    rate_since_ = now;
  }

  bool hidden_ = false;
  double game_fps_ = 0.0;
  uint64_t rate_frames_ = 0;
  std::chrono::steady_clock::time_point rate_since_ = std::chrono::steady_clock::now();
};

// In place of the SDK's achievement toast: each unlock RB3 makes (reported
// on a guest thread) is a banner (src/notices.h); it draws nothing itself
class AchievementNoticeDialog : public rex::ui::AchievementNotificationDialog {
 public:
  explicit AchievementNoticeDialog(rex::ui::ImGuiDrawer* drawer)
      : rex::ui::AchievementNotificationDialog(drawer) {}

  void Push(const rex::system::AchievementEvent& event) override {
    const auto& a = event.achievement;
    band3::notices::Post({.key = std::format("achievement {}", a.id),
                          .title = "Achievement unlocked",
                          .line = a.label.empty() ? std::format("Achievement {}", a.id) : a.label,
                          .detail = a.description,
                          .highlight = true,
                          .achievement = a.id});
  }

 protected:
  void OnDraw(ImGuiIO&) override {}
};

namespace band3 {

// settings::kStartupDefaults for those still at their default. A setting
// the GPU plugin defines doesn't exist until the plugin loads, so it's
// skipped until the call after that.
inline void ApplyStartupDefaults() {
  for (const auto& d : band3::settings::kStartupDefaults) {
    if (rex::cvar::GetFlagSource(d.cvar) == rex::cvar::Source::kDefault &&
        rex::cvar::SetFlagByName(d.cvar, d.value)) {
      rex::cvar::ClearPendingRestartFlags();
    }
  }
}

}  // namespace band3

// While a key bind's settings row waits for a key (src/Launcher/key_capture.h),
// the key pressed is the row's alone. On the window ImGui (z-order 64) sees a
// key first and the app's binds (ReXApp's OnKeyDown, rex::ui::ProcessKeyEvent,
// z-order 0) after: between them, this takes the press, so ImGui still has it
// for the row and no bind fires on it, Escape's pause menu included. A key it
// took keeps being taken as it repeats, until it comes up, it's pressed afresh
// or the window loses focus (BindGuard).
class KeyCaptureGuard final : public rex::ui::WindowInputListener, public rex::ui::WindowListener {
 public:
  static constexpr size_t kZOrder = 32;

  explicit KeyCaptureGuard(rex::ui::Window* window) : window_(window) {
    window_->AddInputListener(this, kZOrder);
    window_->AddListener(this);
  }
  ~KeyCaptureGuard() override {
    window_->RemoveListener(this);
    window_->RemoveInputListener(this);
  }
  KeyCaptureGuard(const KeyCaptureGuard&) = delete;
  KeyCaptureGuard& operator=(const KeyCaptureGuard&) = delete;

  void OnKeyDown(rex::ui::KeyEvent& e) override {
    const bool capturing = band3::launcher::KeyCaptureActive(ImGui::GetFrameCount());
    if (guard_.Down(static_cast<uint16_t>(e.virtual_key()), e.prev_state(), capturing)) e.set_handled(true);
  }
  // never taken: ImGui and anything under it see the key come up
  void OnKeyUp(rex::ui::KeyEvent& e) override { guard_.Up(static_cast<uint16_t>(e.virtual_key())); }
  // a key that comes up in another window (Alt+Tab's Alt) never comes up here
  void OnLostFocus(rex::ui::UISetupEvent&) override { guard_.Clear(); }

 private:
  rex::ui::Window* window_;
  band3::launcher::BindGuard guard_;
};

// Alt+Enter: the window to fullscreen and back, by the SDK's fullscreen
// setting, so fullscreen is borderless unless fullscreen_exclusive is on. In a
// launcher with a window mode of its own (`window_only`) it switches just the
// window: the setting is the game's, which Play then applies. Above
// every other listener on the window (keyboard_search_driver.cpp's 1000), as
// ImGui and the keyboard's controller binds would take the Enter.
class FullscreenKeyListener final : public rex::ui::WindowInputListener, public rex::ui::WindowListener {
 public:
  static constexpr size_t kZOrder = 2000;

  FullscreenKeyListener(rex::ui::Window* window, std::function<bool()> window_only)
      : window_(window), window_only_(std::move(window_only)) {
    window_->AddInputListener(this, kZOrder);
    window_->AddListener(this);
  }
  ~FullscreenKeyListener() override {
    window_->RemoveListener(this);
    window_->RemoveInputListener(this);
  }
  FullscreenKeyListener(const FullscreenKeyListener&) = delete;
  FullscreenKeyListener& operator=(const FullscreenKeyListener&) = delete;

  void OnKeyDown(rex::ui::KeyEvent& e) override {
    const auto press = key_.Down(static_cast<uint16_t>(e.virtual_key()), e.prev_state(), e.is_shift_pressed(),
                                 e.is_ctrl_pressed(), e.is_alt_pressed(), e.is_super_pressed(),
                                 band3::launcher::KeyCaptureActive(ImGui::GetFrameCount()));
    if (press.consume) e.set_handled(true);
    if (!press.toggle) return;
    if (window_only_()) {
      window_->SetFullscreen(!window_->IsFullscreen());
      return;
    }
    const bool fullscreen = !rex::cvar::Query<bool>("fullscreen");
    if (!rex::cvar::SetFlagByName("fullscreen", fullscreen ? "true" : "false")) {
      REXLOG_WARN("Alt+Enter: couldn't switch fullscreen {}", fullscreen ? "on" : "off");
    }
  }
  // never taken, as KeyCaptureGuard's
  void OnKeyUp(rex::ui::KeyEvent& e) override { key_.Up(static_cast<uint16_t>(e.virtual_key())); }
  void OnLostFocus(rex::ui::UISetupEvent&) override { key_.Clear(); }

 private:
  rex::ui::Window* window_;
  std::function<bool()> window_only_;
  band3::launcher::FullscreenKey key_;
};

class Band3App : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;
  std::unique_ptr<FpsCounterDialog> fps_counter_;
  // achievements' pictures for their banners (BannerIcon), made on first use
  std::unique_ptr<rex::ui::AchievementIconCache> achievement_icons_;
  // the web page's QR code on the song list, see src/Net/song_pick_qr.h
  std::unique_ptr<band3::song_pick_qr::SongPickQrDialog> song_pick_qr_;
  // Head to Head's gauge between the highways, see src/Hooks/head_to_head_gauge_dialog.h
  std::unique_ptr<band3::head_to_head::gauge::GaugeDialog> head_to_head_gauge_;
  std::unique_ptr<band3::input::InstrumentLabDialog> instrument_lab_;
  std::unique_ptr<band3::input::MenuShortcutDialog> menu_shortcut_;
  // hides the mouse pointer (mouse_cursor), see src/Input/mouse_cursor_dialog.h
  std::unique_ptr<band3::input::MouseCursorDialog> mouse_cursor_;
  // the native view, see src/Render/native_view.h
  std::unique_ptr<band3::render::NativeViewDialog> native_view_;
  // the launcher while it's up, before the game starts (src/Launcher/)
  std::unique_ptr<band3::launcher::LauncherDialog> launcher_;
  // band3's pause menu (Escape) and its settings in game
  // (src/Launcher/ingame_settings_dialog.h)
  std::unique_ptr<band3::launcher::InGameSettingsDialog> ingame_settings_;
  // keeps the binds from a key a key bind's settings row is waiting for
  std::unique_ptr<KeyCaptureGuard> key_capture_guard_;
  // Alt+Enter
  std::unique_ptr<FullscreenKeyListener> fullscreen_key_;
  // OnFinalizePaths' folders and resume, kept for the launcher's Play, and
  // what the path rule needs from the ini
  rex::PathConfig path_defaults_;
  std::function<void(rex::PathConfig)> resume_;
  std::filesystem::path anchor_;
  bool cache_in_ini_ = false;
  // quitting from the launcher was confirmed, so the window may close
  bool quit_confirmed_ = false;
  // --launcher, once read (LauncherFlag)
  std::optional<bool> launcher_flag_;
  // the fullscreen setting, while SetupPresentation opens the window without it
  std::optional<bool> held_fullscreen_;

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<Band3App>(new Band3App(ctx, "band3",
        PPCImageConfig));
  }

  // paths are fixed before band3.toml loads, so band3_config.ini's are the ones
  // read here, relative to its folder; the command line wins over the ini, and
  // OnFinalizePaths puts band3.toml's (and the launcher's) over the ini's
  void OnConfigurePaths(rex::PathConfig& paths) override {
    const auto anchor = band3::IniAnchor();
    auto from_ini = [&](const char* cvar, const std::string& value, std::filesystem::path& out) {
      if (rex::cvar::GetFlagSource(cvar) != rex::cvar::Source::kDefault || value.empty()) return false;
      out = band3::paths::Resolve(value, anchor);
      return true;
    };
    from_ini("game_data_root", band3::ReadIniGameDataRoot(), paths.game_data_root);
    const bool user_set = from_ini("user_data_root", band3::ReadIniString("user_data_root"),
                                   paths.user_data_root);
    const bool cache_set = from_ini("cache_root", band3::ReadIniString("cache_root"), paths.cache_root);
    // the SDK put the cache in the default user data folder; keep it with the new one
    if (user_set && !cache_set && rex::cvar::GetFlagSource("cache_root") == rex::cvar::Source::kDefault) {
      paths.cache_root = paths.user_data_root / "cache";
    }
    band3::SetGameDataRoot(paths.game_data_root);
  }

  // band3.toml, the environment and the command line are applied by now, and
  // the window and input system don't exist yet, so everything set here applies
  // at startup
  void OnPostInitLogging() override {
    // band3's first line, so any log says which build wrote it
    REXLOG_INFO("band3 build {}", band3::BuildTag());
    // --settings_reference=<file>: write it and quit, before anything else
    // starts (no window, no game, nothing for a crash notice to report)
    if (const std::string& out = REXCVAR_GET(settings_reference); !out.empty()) {
      std::quick_exit(band3::launcher::WriteSettingsReference(rex::to_path(out)) ? 0 : 1);
    }
    // a relaunch (rb3e_relaunch_game) starts before the last run has closed
    band3::relaunch::WaitForPrevious();
    // an update cut off partway is undone before anything opens band3's
    // files (this may start the build it puts back, and end here), and an
    // update that finished has its leftovers cleared, now that the build
    // before it has exited
    band3::update::RecoverAtStart();
    LogFolders(game_data_root(), user_data_root(), cache_root());
    // before the ini, so a desktop ini's window settings don't undo them
    band3::steam_deck::ApplyDefaults();
    band3::ApplyLegacyIni();

    // band3's defaults for SDK settings (a shorter audio queue, a window)
    // unless told otherwise; the GPU plugin's once it's loaded (OnPreSetup)
    band3::ApplyStartupDefaults();

#ifndef _WIN32
    if (rex::cvar::GetFlagByName("input_backend") == "xinput") {
      REXLOG_WARN("input_backend = xinput is Windows-only, using sdl");
      rex::cvar::SetFlagByName("input_backend", "sdl");
    }
#endif

    // before OnPreSetup reads renderer
    band3::settings::MigrateRendererSettings();
    band3::settings::MigratePostEffects();
    band3::AddSettingArgs();
    band3::settings::Init();
    band3::settings::SnapshotStartupSettings();
    band3::input::InitVirtualInstrument();
    band3::test::Init();
#ifdef _WIN32
    // GPU hang reports, before SetupPresentation makes the SDK's device
    if (REXCVAR_GET(dred)) band3::crash_trace::EnableDred();
#endif
    // the last run's crash, if it crashed: not for the test harness, which
    // reads its own runs' reports
    if (REXCVAR_GET(test_port) == 0) band3::crash_trace::ShowLastCrashNotice();
  }

  static void LogFolders(const std::filesystem::path& game_data,
                         const std::filesystem::path& user_data,
                         const std::filesystem::path& cache) {
    REXLOG_INFO("Folders: game data {}, user data {}, cache {} (ini: {})",
                rex::path_to_utf8(game_data), rex::path_to_utf8(user_data),
                rex::path_to_utf8(cache), rex::path_to_utf8(band3::LegacyIniPath()));
  }

  // The folders the game would start with: OnFinalizePaths' defaults with the
  // path rule (paths.h) applied for the folder settings as they are now, so
  // ones from band3.toml or the launcher count. The launcher asks every frame.
  rex::PathConfig RulePaths() const {
    using rex::cvar::Source;
    using band3::paths::PathSource;
    // fixed: the command line and the environment, which the launcher shows
    // locked for the same reason (launcher_cvars.cpp)
    auto setting = [](const char* cvar) {
      const Source source = rex::cvar::GetFlagSource(cvar);
      const PathSource from = source == Source::kDefault ? PathSource::kUnset
                              : source == Source::kCommandLine || source == Source::kEnvironment
                                  ? PathSource::kFixed
                                  : PathSource::kSaved;
      return band3::paths::PathSetting{rex::cvar::GetFlagByName(cvar), from};
    };
    band3::paths::PathRuleInputs in;
    in.defaults = {path_defaults_.game_data_root, path_defaults_.user_data_root,
                   path_defaults_.cache_root};
    in.game_data = setting("game_data_root");
    in.user_data = setting("user_data_root");
    in.cache = setting("cache_root");
    in.cache_in_ini = cache_in_ini_;
    in.anchor = anchor_;
    const band3::paths::Folders folders = band3::paths::ApplyPathRule(in);

    rex::PathConfig paths = path_defaults_;
    paths.game_data_root = folders.game_data;
    paths.user_data_root = folders.user_data;
    paths.cache_root = folders.cache;
    return paths;
  }

  // RulePaths, as the game starts with them
  rex::PathConfig FinalPaths() const {
    rex::PathConfig paths = RulePaths();
    band3::SetGameDataRoot(paths.game_data_root);
    band3::SetUserDataRoot(paths.user_data_root);
    LogFolders(paths.game_data_root, paths.user_data_root, paths.cache_root);
    return paths;
  }

  // The window and ImGui are up and the runtime isn't built yet: the launcher
  // shows here when it's wanted (launcher_start.h), holding the game back until
  // its Play calls resume.
  std::optional<rex::PathConfig> OnFinalizePaths(
      const rex::PathConfig& defaults, std::function<void(rex::PathConfig)> resume) override {
    path_defaults_ = defaults;
    anchor_ = band3::IniAnchor();
    cache_in_ini_ = !band3::ReadIniString("cache_root").empty();
    rex::PathConfig paths = FinalPaths();
    const auto check = band3::launcher::CheckGameData(paths.game_data_root);
    // which game, version and build the player's xex is, for crash reports
    if (const auto xex = band3::launcher::ReadXexIdentity(paths.game_data_root / "default.xex")) {
      REXLOG_INFO("default.xex: title {:08X}, version {:08X}, executable linked {:08X}",
                  xex->title_id, xex->version, xex->pe_timestamp);
    }
    if (!check.ok) {
      REXLOG_WARN("Game data {}: {}", rex::path_to_utf8(paths.game_data_root),
                  band3::launcher::DescribeCheck(check));
    }
    const auto decision = DecideLauncher(check.ok, LauncherFlag());
    // cleared, so no later save keeps it
    if (REXCVAR_GET(launcher) && !rex::cvar::SetFlagByName("launcher", "false")) {
      REXLOG_WARN("Launcher: couldn't clear the launcher setting");
    }
    REXLOG_INFO("Launcher: {}", decision.reason);
    if (!decision.show) {
      // SetupPresentation opened it windowed if Shift was only held until now
      ApplyWindowMode();
      StartFrameCap();
      band3::settings::SnapshotStartupValues();
      return paths;
    }
    if (!imgui_drawer()) {
      REXLOG_WARN("Launcher: no ImGui to draw it with, starting the game");
      ApplyWindowMode();
      StartFrameCap();
      band3::settings::SnapshotStartupValues();
      return paths;
    }

    resume_ = std::move(resume);
    // apply any content import swap/removal staged in game before the launcher reads manifests
    ApplyPendingContentImports(paths.user_data_root);
    // the input system the game will take over (OnPreSetup), built now so the
    // launcher lists and tests the devices the game will read
    band3::input::PrepareInputSystem(window());
    // for Settings > Lights: the kits it lists and tests (it also starts with the game)
    band3::lights::Start();
    launcher_ = std::make_unique<band3::launcher::LauncherDialog>(
        imgui_drawer(),
        band3::launcher::LauncherHost{
            .config_path = defaults.config_path,
            .path_defaults = {defaults.game_data_root, defaults.user_data_root},
            .anchor = anchor_,
            .game_data_root = [this] { return RulePaths().game_data_root; },
            .user_data_root = [this] { return RulePaths().user_data_root; },
            .refresh_rate =
                [this] {
                  return band3::launcher::DisplayRefreshRate(
                      window() ? window()->GetNativeWindowHandle() : nullptr);
                },
            .native_window =
                [this]() -> void* { return window() ? window()->GetNativeWindowHandle() : nullptr; },
            .start_game = [this](bool restart) { StartFromLauncher(restart); },
            .quit = [this] { QuitFromLauncher(); },
            .immediate_drawer = [this] { return immediate_drawer(); },
        });
    if (fps_counter_) fps_counter_->set_hidden(true);
    if (song_pick_qr_) song_pick_qr_->set_hidden(true);
    if (head_to_head_gauge_) head_to_head_gauge_->set_hidden(true);
    // from here on band3 applies the window mode, in place of the SDK's callback
    // on fullscreen, which would take a windowed launcher fullscreen as the
    // game's Window mode is set in it
    rex::cvar::UnregisterChangeCallbacks("fullscreen");
    for (const char* cvar : {"fullscreen", "launcher_window"}) {
      rex::cvar::RegisterChangeCallback(cvar, [this](std::string_view, std::string_view) {
        app_context().CallInUIThread([this] { ApplyWindowMode(); });
      });
    }
    ApplyWindowMode();
    return std::nullopt;
  }

  static band3::launcher::StartDecision DecideLauncher(bool game_data_ok, bool launcher_flag) {
    return band3::launcher::DecideLauncher({
        .test_port = REXCVAR_GET(test_port) != 0,
        .relaunched = band3::relaunch::WasRelaunched(),
        .game_data_ok = game_data_ok,
        .launcher_flag = launcher_flag,
        .shift_held = band3::launcher::ShiftHeld(),
        .show_launcher = REXCVAR_GET(show_launcher),
        .update_unfinished = band3::update::SwapUnfinished(band3::update::InstallFolder()),
    });
  }

  static bool LauncherIsWindowed() {
    return band3::launcher::LauncherWindowed(REXCVAR_GET(launcher_window));
  }

  // the window to the launcher's mode while it's up, otherwise the game's
  void ApplyWindowMode() {
    if (!window()) return;
    const bool fullscreen = band3::launcher::WindowFullscreen(
        {.game_fullscreen = REXCVAR_GET(fullscreen),
         .launcher_up = launcher_ != nullptr,
         .launcher_windowed = LauncherIsWindowed()});
    if (fullscreen != window()->IsFullscreen()) window()->SetFullscreen(fullscreen);
  }

  // The SDK opens the window here by the fullscreen setting, before
  // OnFinalizePaths decides on the launcher. For a windowed launcher
  // OnPreSetup (HoldFullscreen) has it open as a window instead of going
  // fullscreen and back, and the setting is the game's again after.
  bool SetupPresentation() override {
    const bool ok = rex::ReXApp::SetupPresentation();
    if (held_fullscreen_) REXCVAR_SET(fullscreen, *held_fullscreen_);
    held_fullscreen_.reset();
    return ok;
  }

  // The storage alone, not SetFlagByName: the setting's source, which the
  // settings lock and save by, stays as it was. The game data isn't checked
  // yet, so a launcher that shows only as it's missing opens fullscreen first.
  void HoldFullscreen() {
    if (!REXCVAR_GET(fullscreen) || !LauncherIsWindowed()) return;
    if (!DecideLauncher(true, LauncherFlag()).show) return;
    held_fullscreen_ = true;
    REXCVAR_SET(fullscreen, false);
  }

  // --launcher, for this start only: a value saved in band3.toml (the SDK's old
  // settings window's "Save to config" of a run started with it) doesn't count. Read once, since
  // OnFinalizePaths clears the setting once it has decided.
  bool LauncherFlag() {
    if (!launcher_flag_) {
      launcher_flag_ = REXCVAR_GET(launcher) &&
                       rex::cvar::GetFlagSource("launcher") != rex::cvar::Source::kConfig;
    }
    return *launcher_flag_;
  }

  // the launcher's Play, once its "Starting" frame is drawn: the settings read
  // at startup are taken again from what the launcher left, then the game
  // starts. With `restart` (a new input_backend, which the input system can't
  // switch to while band3 runs: input_system.h) band3 starts again instead,
  // with this run's command line less --launcher; a relaunch skips the
  // launcher and reads the band3.toml Play just saved.
  void StartFromLauncher(bool restart) {
    if (restart) {
      if (band3::relaunch::StartAgain()) {
        QuitFromLauncher();
        return;
      }
      REXLOG_WARN("Launcher: couldn't restart band3; the new input backend applies at the next start");
    }
    // what the launcher opened for itself goes; the input system stays open
    // for the game, which takes it over in Runtime::Setup (OnPreSetup)
    band3::launcher::CloseMicMeters();
    band3::input::ReadyInputForGame();
    band3::settings::SnapshotStartupSettings();
    band3::AddSettingArgs();
    // what the launcher changed is read from here on, so nothing waits on a
    // restart. That holds for swap_post_effect (FXAA) too: it's read once,
    // when the guest GPU is set up (GraphicsSystem::SetupGuestGpu, through
    // CommandProcessor::SetDesiredSwapPostEffect), which Runtime::Setup runs
    // inside resume, so the launcher's value applies without a relaunch; a
    // change to it in the in-game settings applies at the next start.
    rex::cvar::ClearPendingRestartFlags();
    rex::PathConfig paths = FinalPaths();
    // not inside the launcher's draw: resume builds the runtime and starts the
    // native renderer on the same drawer
    app_context().CallInUIThreadDeferred([this, paths = std::move(paths)] {
      launcher_.reset();
      // the game's window mode, before the frame cap reads its display's rate
      ApplyWindowMode();
      if (fps_counter_) fps_counter_->set_hidden(false);
      if (song_pick_qr_) song_pick_qr_->set_hidden(false);
      if (head_to_head_gauge_) head_to_head_gauge_->set_hidden(false);
      StartFrameCap();
      band3::settings::SnapshotStartupValues();
      auto resume = std::move(resume_);
      resume(paths);
    });
  }

  // The frame cap (src/Hooks/frame_pacing.h), with the settings the game
  // starts with. Not in OnPreSetup: that runs before the window, the launcher
  // and the GPU plugin (whose vsync it turns off) exist. Here they all do, and
  // the runtime that starts the plugin's vblank thread, which reads the
  // guest's refresh rate once, isn't built yet.
  void StartFrameCap() {
    band3::pacing::StartFrameCap(window() ? window()->GetNativeWindowHandle() : nullptr,
                                 [this](std::function<void()> task) {
                                   app_context().CallInUIThreadDeferred(std::move(task));
                                 });
  }

  void QuitFromLauncher() {
    quit_confirmed_ = true;
    app_context().CallInUIThreadDeferred([this] {
      if (window()) window()->RequestClose();
    });
  }

  // while the launcher's settings are being edited and aren't saved, closing
  // the window asks first; once Play is pressed it closes as usual
  // Closing the window ends the process without OnShutdown, so an accepted
  // close also deletes the port mapping and closes the Rooms connection, and
  // turns the Stage Kits off.
  // The harness's quit closes without asking and stops online play itself
  // (src/Test/test_server.cpp).
  bool OnWindowCloseRequested() override {
    // an update's files are moving: band3 restarts itself once they're in
    // place (a download, though, just stops; the next start clears it)
    if (launcher_ && !quit_confirmed_ && launcher_->IsInstalling()) return false;
    if (launcher_ && !quit_confirmed_ && launcher_->IsEditing() &&
        launcher_->HasUnsavedChanges()) {
      launcher_->RequestQuit();
      return false;
    }
    band3::online::Stop();
    band3::lights::Stop();
    band3::groovy::StopCrtOutput();
    return true;
  }

  // with renderer native the native renderer asks for the window's paints
  // itself, none while it's minimized, and one as soon as it's restored
  void OnWindowMinimized() override { band3::render::NativePresentMinimized(true); }
  void OnWindowRestored() override { band3::render::NativePresentMinimized(false); }

  // the launcher's larger font, which the pause menu and the in-game settings
  // use too, so every run has it
  void OnConfigureFonts(ImFontAtlas* atlas) override { band3::launcher::AddLauncherFonts(atlas); }

  // GPU emulation is a plugin (rexgpu-xenos) that the SDK leaves off unless
  // named; keep any gpu_plugin the user set in band3.toml. With renderer
  // native there's none: band3's sync-only GPU is the runtime's graphics
  // system instead (src/Render/sync_gpu/sync_graphics_system.h). Set here,
  // before the window exists, the SDK has it make its presenter and wires the
  // window and the overlays to it as it does the plugin's. A build with
  // nothing to present with but the plugin (neither Direct3D 12 nor Vulkan)
  // runs renderer native as emulated. This runs before the launcher shows
  // (OnFinalizePaths), so the launcher's Play restarts band3 for a renderer
  // that needs the other GPU (src/Render/renderer_mode.h).
  void OnPreSetup(rex::RuntimeConfig& config) override {
    namespace sync_gpu = band3::render::sync_gpu;
    const bool presentable = sync_gpu::CanPresentNativeOnly();
    const band3::render::StartupGpuPlan gpu =
        band3::render::PlanStartupGpu(REXCVAR_GET(renderer), config.gpu_plugin, presentable);
    sync_gpu::SetNativeOnly(gpu.native_only);
    band3::render::StartRendererSwitch(gpu, presentable);
    for (const std::string& line : gpu.log) REXLOG_INFO("{}", line);
    if (gpu.native_only) {
      config.gpu_plugin.clear();
      config.graphics = std::make_unique<sync_gpu::Band3GraphicsSystem>();
    } else {
      if (config.gpu_plugin.empty()) config.gpu_plugin = "xenos";
      // loaded here rather than by the SDK right after this, so its settings
      // exist for band3's defaults (render_target_path_vulkan) before it
      // reads them; null leaves the SDK to load it and report the failure
      config.graphics = rex::system::LoadGpuPlugin(config.gpu_plugin);
      band3::ApplyStartupDefaults();
    }
    // the SDK's input drivers plus band3's (virtual and PS3/Wii instruments):
    // the launcher's, when it was shown (OnFinalizePaths), or a new one. The
    // runtime calls Setup on it, which does nothing for an InputSystem (its
    // drivers were set up as they were added), then AttachWindow, which the
    // drivers take a second time without harm (input_system.h).
    config.input_factory = band3::input::CreateInputSystem;
    // before the runtime makes its audio system and the mics start:
    // pipewire_audio plays and records through PipeWire itself, otherwise
    // SDL plays, with short buffers while the mics are monitored
    if (band3::audio::pw::Start()) {
      config.audio_factory = band3::audio::CreatePwAudioSystem;
    } else {
      band3::audio::ConfigureUsbMicAudioBuffers();
    }
    // last: the defaults applied above can set fullscreen
    HoldFullscreen();
  }

  // before the game starts, so its mic threads find the microphones running
  // and its first file opens find game:\ writable
  void OnPostSetup() override {
    // the guest memory's /dev/shm file unlinked now it's mapped, as band3
    // never ends through the SDK's Memory destructor that would remove it
    band3::guest_memory_file::Release();
    // after the runtime's own exception handlers, which handle MMIO and GPU writes
    band3::crash_trace::WatchGuestFaults();
    band3::crash_trace::RunCrashTest();
    // a song cache rb3e_delete_songcache marked, before the game mounts it
    band3::song_cache::DeletePending(runtime()->user_data_root());
    // a save imported or restored in the settings, before the game loads its saves
    ApplyImportedSave(runtime()->user_data_root());
    // content imports staged in game (swaps/removals), before mounts and live content scan
    ApplyPendingContentImports(runtime()->user_data_root());
    // band3's own files the game reads, there before game:\ lists its folders
    if (!band3::video::WriteMusicVideoIcon(band3::GameWritesFolder(runtime()->user_data_root()))) {
      REXLOG_WARN("Music video marks: can't write the icon");
    }
    if (!band3::open_tap::WriteOpenFlash(band3::GameWritesFolder(runtime()->user_data_root()))) {
      REXLOG_WARN("Open and tap notes: can't write the open notes' flash texture");
    }
    band3::MountGameWrites(*runtime());
    // band3's content overrides hand saves to the SDK's own exports; without
    // them the first save would fail, so fail here instead
    if (!band3::content::ResolveSdkContentExports()) {
      REXLOG_ERROR("content: the SDK's content exports are missing, can't continue");
      std::abort();
    }
    // band3's sign-in overrides hand calls on to the SDK's
    if (!band3::profile_xam::ResolveSdkExports()) {
      REXLOG_ERROR("profiles: the SDK's user exports are missing, can't continue");
      std::abort();
    }
    // the profiles, before online play takes pad 0's name
    band3::profile_xam::Start(runtime()->user_data_root());
    band3::online::Start();
    band3::content::StartLiveContent(runtime()->file_system());
    band3::content::StartGameSongSnapshot();
    band3::discord::Start();
    band3::scrobble::Start(path_defaults_.config_path);
    // where Deluxe's settings band3 takes over are saved, the first start
    band3::deluxe_settings::SetConfigPath(path_defaults_.config_path);
    // Discord song requests: running already if the launcher's settings
    // looked for bots; polls for requests from now on
    band3::requests::Start(path_defaults_.config_path);
    band3::requests::GameStarted();
    band3::ha::Start();
    band3::lights::Start();
    band3::audio::StartUsbMics();
    band3::render::StartDumpIfRequested();
    // the native renderer's drawer; here rather than in OnCreateDialogs,
    // which runs before the runtime has its graphics system
    if (auto* graphics = runtime()->graphics_system()) {
      band3::render::StartNativePresent(graphics->presenter(), graphics->provider(), window(),
                                        [this] { return immediate_drawer(); });
    }
    // the MiSTer's stream (crt_output), drawn by the native renderer's worker
    band3::groovy::StartCrtOutput();
    band3::test::StartServer(runtime(), &app_context(), window());
    // writes nothing until perf_log is on
    band3::perf_log::Start();
    // a banner when the GPU runs below the manual clock set for it (Linux)
    band3::gpu_clock_watch::Start();
    // before the web server, which serves it
    band3::history::OpenForGame();
    band3::http::StartServer();
    // the game's own Quit (its exit DTA function) closes band3 as the
    // window's close button does, as the harness's quit does
    band3::app::SetQuit([this] {
      app_context().CallInUIThreadDeferred([this] {
        band3::online::Stop();
        band3::lights::Stop();
        band3::groovy::StopCrtOutput();
        if (window()) window()->RequestClose();
      });
    });
  }

  void OnShutdown() override {
    // before the ImGui drawer it's attached to goes
    launcher_.reset();
    band3::pacing::StopFrameCap();
    band3::stall_watch::Stop();
    band3::perf_log::Stop();
    band3::gpu_clock_watch::Stop();
    // the Liveless Rooms client's thread reaches into the game (a join's
    // invite, a NAT punch from the game's socket), so it ends while the kernel
    // is still there, and before the test server that asks it for its status.
    // Closing the window doesn't come here: the SDK exits the process at once
    band3::online::Stop();
    band3::http::StopServer();
    band3::test::StopServer();
    for (const band3::launcher::Band3Bind& bind : band3::launcher::kBand3Binds)
      rex::ui::UnregisterBind(bind.name);
    // before the input system goes: it holds the game's input while open
    ingame_settings_.reset();
    key_capture_guard_.reset();
    fullscreen_key_.reset();
    // the MiSTer told the stream's over, before the worker that feeds it goes
    band3::groovy::StopCrtOutput();
    // off the presenter, and the GPU done with the textures its paints read,
    // before the GPU device goes
    band3::render::StopNativePresent();
    band3::render::StopNativeView();
    // the F9 window's worker would draw on the CPU once the GPU is gone
    native_view_.reset();
    // its caption's textures, before the GPU device goes
    song_pick_qr_.reset();
    head_to_head_gauge_.reset();
    achievement_icons_.reset();
    band3::render::GpuRenderer::Get().Shutdown();
    band3::discord::Stop();
    band3::scrobble::Stop();
    band3::requests::Stop();
    // says "offline" and disconnects; it reads only GameState, which outlives it
    band3::ha::Stop();
    // the Stage Kits go dark
    band3::lights::Stop();
    band3::audio::StopUsbMics();
  }

  // the SDK applies the fullscreen cvar to the window itself
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    if (drawer) {
      fps_counter_ = std::make_unique<FpsCounterDialog>(drawer);
      song_pick_qr_ = std::make_unique<band3::song_pick_qr::SongPickQrDialog>(
          drawer, [this] { return immediate_drawer(); });
      // under band3's pause menu, its settings (the SDK's page among them) and
      // the Rooms menu too
      head_to_head_gauge_ = std::make_unique<band3::head_to_head::gauge::GaugeDialog>(
          drawer, [this] { return immediate_drawer(); },
          [this] { return ingame_settings_ && ingame_settings_->Showing(); });
      // [ and ]: the playing music video earlier (when the singer's lips come
      // after the sound) or later, 50 ms a press, saved to its .ini; the
      // in-game banners say so (InGameHost::notices)
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_music_video_earlier"),
                        [] { band3::video::NudgeMusicVideo(0.05); });
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_music_video_later"),
                        [] { band3::video::NudgeMusicVideo(-0.05); });
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_visualizer_style"),
                        [] { band3::visualizer::StepStyle(); });
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_visualizer_preset"),
                        [] { band3::visualizer::StepPreset(); });
      instrument_lab_ = std::make_unique<band3::input::InstrumentLabDialog>(drawer);
      // F6 and F9 do nothing while the launcher is up: both need the game
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_instrument_lab"), [this] {
        if (instrument_lab_ && !launcher_) instrument_lab_->Toggle();
      });
      native_view_ = std::make_unique<band3::render::NativeViewDialog>(
          drawer, [this] { return immediate_drawer(); });
      // F9: the native view (F7 was the SDK's achievements overlay, which goes: CreateSettings)
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_native_view"), [this] {
        if (native_view_ && !launcher_) native_view_->Toggle();
      });
      // the picture, not the renderer setting (renderer_switch.h)
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_renderer"),
                        [] { band3::render::PressRendererSwitch(); });
      // the Rooms menu, in the in-game dialog with the pause menu (also
      // opened by the overshell's Invite Friends while Rooms is on, which the
      // dialog watches for itself)
      RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_liveless_rooms"), [this] {
        if (ingame_settings_ && !launcher_) ingame_settings_->ToggleRooms();
      });
      // deferred: this runs while the dialogs draw, and a key bind's press
      // can add or remove a dialog
      menu_shortcut_ = std::make_unique<band3::input::MenuShortcutDialog>(
          drawer, [this](band3::input::MenuShortcutAction action) {
            const char* bind = action == band3::input::MenuShortcutAction::kPauseMenu
                                   ? "bind_pause_menu"
                                   : "bind_instrument_lab";
            app_context().CallInUIThreadDeferred([this, bind] { PressBind(bind); });
          });
      mouse_cursor_ = std::make_unique<band3::input::MouseCursorDialog>(
          drawer, window(), [this] { return launcher_ != nullptr; });
      CreateSettings(drawer);
      // the launcher's settings and the in-game ones: a key bind's row
      // waiting for a key takes it from the binds (src/Launcher/key_capture.h)
      if (window()) {
        key_capture_guard_ = std::make_unique<KeyCaptureGuard>(window());
        fullscreen_key_ = std::make_unique<FullscreenKeyListener>(
            window(), [this] { return launcher_ && LauncherIsWindowed(); });
      }
    } else {
      key_capture_guard_.reset();
      fullscreen_key_.reset();
      ingame_settings_.reset();
      fps_counter_.reset();
      achievement_icons_.reset();
      song_pick_qr_.reset();
      head_to_head_gauge_.reset();
      instrument_lab_.reset();
      menu_shortcut_.reset();
      mouse_cursor_.reset();
      native_view_.reset();
    }
  }

  // the SDK's achievement toast's place: unlocks go to the in-game banners
  std::unique_ptr<rex::ui::AchievementNotificationDialog> CreateAchievementNotificationDialog() override {
    if (!imgui_drawer()) return nullptr;
    return std::make_unique<AchievementNoticeDialog>(imgui_drawer());
  }

  // src/notices.h's notes, as the in-game banners show them
  // An achievement's picture, its name and description where a notice
  // names it by ID alone (the harness's), from the game's own data
  std::vector<band3::launcher::ui::Banner> TakeNotices() {
    std::vector<band3::launcher::ui::Banner> banners;
    for (band3::notices::Notice& n : band3::notices::Take()) {
      band3::launcher::ui::Banner& b = banners.emplace_back(band3::launcher::ui::Banner{
          .key = std::move(n.key), .title = std::move(n.title), .line = std::move(n.line),
          .highlight = n.highlight, .detail = std::move(n.detail)});
      if (!n.achievement) continue;
      b.icon = std::format("achievement:{}", *n.achievement);
      if (b.line.empty() && runtime()) {
        const auto info = achievements().FindAchievement(*n.achievement);
        b.line = info && !info->label.empty() ? info->label : std::format("Achievement {}", *n.achievement);
        if (info && b.detail.empty()) b.detail = info->description;
      }
    }
    return banners;
  }

  // an achievement's picture, for its banner (on the UI thread): loaded once
  // by the SDK's cache, from the game's data (its XDBF images)
  rex::ui::ImmediateTexture* BannerIcon(std::string_view key) {
    constexpr std::string_view kPrefix = "achievement:";
    if (!key.starts_with(kPrefix) || !runtime() || !immediate_drawer()) return nullptr;
    uint32_t id = 0;
    const std::string_view digits = key.substr(kPrefix.size());
    if (std::from_chars(digits.data(), digits.data() + digits.size(), id).ec != std::errc()) return nullptr;
    const auto info = achievements().FindAchievement(id);
    if (!info) return nullptr;
    if (!achievement_icons_) {
      achievement_icons_ = std::make_unique<rex::ui::AchievementIconCache>(immediate_drawer(), runtime());
    }
    return achievement_icons_->GetIcon(*info);
  }


  // Escape (bind_pause_menu) opens band3's pause menu, whose Settings are
  // band3's own settings in game, in place of the SDK's settings menu on F4
  // (its settings are band3's rows: Advanced > Every SDK setting). The SDK's
  // SetupOverlays registered F4 (bind_settings) for its menu just before
  // OnCreateDialogs; that bind goes. Like F6 and F9, Escape does nothing while
  // the launcher is up.
  void CreateSettings(rex::ui::ImGuiDrawer* drawer) {
    ingame_settings_ = std::make_unique<band3::launcher::InGameSettingsDialog>(
        drawer,
        band3::launcher::InGameHost{
            .config_path = [this] { return path_defaults_.config_path; },
            .path_defaults =
                [this] {
                  return band3::launcher::PathDefaults{path_defaults_.game_data_root,
                                                       path_defaults_.user_data_root};
                },
            .anchor = [this] { return anchor_; },
            .game_data_root = [this] { return game_data_root(); },
            .user_data_root = [this] { return user_data_root(); },
            .restart = [this] { RestartFromPauseMenu(); },
            .native_window =
                [this]() -> void* { return window() ? window()->GetNativeWindowHandle() : nullptr; },
            .open_instrument_lab =
                [this] {
                  app_context().CallInUIThreadDeferred([this] { PressBind("bind_instrument_lab"); });
                },
            .quit = [this] { QuitFromPauseMenu(); },
            .pc_menu_requested = [] { return band3::overshell::PcMenuRequested(); },
            .signin_requested = [] { return band3::profile_xam::TakeSigninRequest(); },
            .signin_closed = [] { band3::profile_xam::SigninClosed(); },
            .signin_playing = [](int pad) { return band3::profile_xam::PlayingAtSignin(pad); },
            .immediate_drawer = [this] { return immediate_drawer(); },
            .notices = [this] { return TakeNotices(); },
            .banner_icon = [this](std::string_view key) { return BannerIcon(key); },
            // online play's menu, request box and banners (the Rooms menu,
            // Discord's Ask to Join)
            .online =
                band3::launcher::OnlineHost{
                    .discord_status = []() -> std::optional<band3::discord_join::Status> {
                      if (!band3::discord::Enabled()) return std::nullopt;
                      return band3::discord::JoinStatus();
                    },
                    .discord_answer = [](const std::string& user_id,
                                         bool accept) { return band3::discord::Answer(user_id, accept); },
                    .rooms_on = [] { return band3::settings::Startup().liveless_rooms; },
                    .rooms_status = [] { return band3::rooms::GetStatus(); },
                    .rooms_join = [](const std::string& code) { return band3::rooms::Join(code); },
                    .rooms_reconnect = [] { return band3::rooms::Connect(); },
                    .rooms_check_port = [] { return band3::rooms::CheckPort(); },
                    .rooms_requested = [] { return band3::rooms::PanelRequested(); },
                    .lan_on = [] { return band3::settings::Startup().liveless; },
                    .lan_status = [] { return band3::lan::GetStatus(); },
                    .lan_join = [](uint64_t session) { return band3::lan::Join(session); },
                    .join_wait = [] {
                      const band3::liveless_join::Status join = band3::liveless_join::GetStatus();
                      return band3::launcher::ui::JoinWait{.waiting = join.waiting, .error = join.error};
                    },
                    .game_online = [] { return band3::liveless_join::GameOnline(); },
                    .go_online = [] { return band3::online::GoOnline(); },
                    .liveless_port = [] { return band3::settings::Startup().liveless_port; },
                },
        });
    // The SDK's other overlays go too, so nothing of its UI shows: its debug
    // overlay (F3; band3's FPS counter has its
    // place), its log console (the backtick, which opens Rock Band 3
    // Deluxe's console) and its achievements list (F7). Its achievement toast
    // is band3's banners instead (CreateAchievementNotificationDialog).
    // UnregisterBind leaves each bind's cvar registered, so it goes too.
    for (const char* bind : {"bind_settings", "bind_debug_overlay", "bind_console", "bind_achievements"}) {
      rex::ui::UnregisterBind(bind);
      rex::cvar::UnregisterFlag(bind);
    }
    RegisterBand3Bind(band3::launcher::Band3BindNamed("bind_pause_menu"), [this] {
      if (ingame_settings_ && !launcher_) ingame_settings_->TogglePause();
    });
  }

  // one of band3's key binds, with its key and description from
  // src/Launcher/band3_binds.h, which the settings reference lists them from
  static void RegisterBand3Bind(const band3::launcher::Band3Bind& bind, std::function<void()> callback) {
    rex::ui::RegisterBind(bind.name, bind.key, bind.description, std::move(callback));
  }

  // as the window's close button: RequestClose skips the close request the
  // button makes (OnWindowCloseRequested), so online play lets go of the
  // router's port mapping and the Rooms server here first
  static void ApplyPendingContentImports(const std::filesystem::path& user_data) {
    const auto result = band3::content_import::ApplyPending(user_data);
    if (result.nothing) return;
    if (result.applied > 0) {
      REXLOG_INFO("Content import: applied {} pending change(s)", result.applied);
    }
    if (result.failed > 0) {
      REXLOG_ERROR("Content import: {} pending change(s) failed and remain staged: {}",
                   result.failed, result.problem);
    }
  }

  // a save the settings staged (save_import.h) in place of the current one
  static void ApplyImportedSave(const std::filesystem::path& user_data) {
    const auto result = band3::save_import::ApplyPending(user_data, band3::save_import::NowStamp());
    if (result.nothing) return;
    if (!result.applied) {
      REXLOG_ERROR("Save import: {} wasn't applied, and stays staged for the next start: {}",
                   result.source, result.problem);
      return;
    }
    if (result.backup.empty()) {
      REXLOG_INFO("Save import: applied {}; there was no save before it", result.source);
    } else {
      REXLOG_INFO("Save import: applied {}; the save it replaced is in {}", result.source,
                  rex::path_to_utf8(result.backup));
    }
  }

  // the settings' restart (an imported save): starts band3 again, which waits
  // for this one to close, then closes this one as Quit does
  void RestartFromPauseMenu() {
    if (!band3::relaunch::StartAgain()) {
      REXLOG_WARN("Settings: couldn't restart band3; the change applies at the next start");
      return;
    }
    QuitFromPauseMenu();
  }

  void QuitFromPauseMenu() {
    app_context().CallInUIThreadDeferred([this] {
      band3::online::Stop();
      if (window()) window()->RequestClose();
    });
  }

  // presses whatever key a bind is set to, so the menu shortcut follows a
  // rebound Escape or F6
  void PressBind(const char* bind) {
    const auto key = rex::ui::ParseVirtualKey(rex::cvar::GetFlagByName(bind));
    if (key == rex::ui::VirtualKey::kNone || !window()) return;
    rex::ui::KeyEvent e(window(), key, 0, false, false, false, false, false);
    rex::ui::ProcessKeyEvent(e);
  }

  // Override virtual hooks for customization:
  // void OnPostInitLogging() override {}
  // void OnLoadXexImage(std::string& xex_image) override {}
};
