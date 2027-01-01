// band3's app on rexglue v0.11 (rex::app::TitleApp).
//
// rexglue 0.11 port (docs/port/rexglue-0.11.md): band3's input as v0.11's
// "band3" hid driver owning every pad (B, E), the game:\ overlay and live
// content's XAM side (F), the launcher and in-game UI over IUISystem (D), and
// band3's GPU as v0.11's "band3" graphics driver (C). The v0.10 app this
// replaces is in git history (src/band3_app.h before the port).
//
// v0.10 ReXApp hook          here
// OnConfigurePaths           OnConfigure (title-layer paths from band3_config.ini)
// OnPostInitLogging          OnConfigure (startup defaults) + OnInit (the rest)
// OnFinalizePaths (launcher) OnInit's ShowLauncher; main.cpp runs frames until Play
// OnPreSetup (GPU, input)    OnConfigure: renderer → gpu.driver, hid.drivers; OnModules
// OnPostSetup                OnTitleLaunch
// OnShutdown                 OnShutdown
// CallInUIThreadDeferred     app_context_ (over IUISystem::PostTask)

#pragma once

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include <rex/app/title_app.h>
#include <rex/logging/logger.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>
#include <rex/ui/windowed_app_context.h>

#include "generated/band3_init.h"

#include "app_quit.h"
#include "bug_report.h"
#include "build_tag.h"
#include "close_guard.h"
#include "drop_events.h"
#include "config.h"
#include "crash_trace.h"
#include "game_writes.h"
#include "gpu_clock_watch.h"
#include "ingame_ui.h"
#include "Launcher/binds.h"
#include "guest_memory_file.h"
#include "paths.h"
#include "perf_log.h"
#include "relaunch.h"
#include "settings.h"
#include "stall_watch.h"
#include "steam_deck.h"
#include "window_mode.h"
#include "Audio/pw_audio_driver.h"
#include "Audio/usb_mic_capture.h"
#include "Content/content_hooks.h"
#include "Content/game_source_provider.h"
#include "Content/game_version.h"
#include "Content/version_install.h"
#include "Content/game_song_list.h"
#include "Content/live_content.h"
#include "Content/content_import.h"
#include "Content/drop_runner.h"
#include "Content/profiles.h"
#include "Content/save_import.h"
#include "Audio/music_readahead.h"
#include "Hooks/deluxe_settings.h"
#include "Game/SongCache.h"
#include "Groovy/groovy_sender.h"
#include "Hooks/achievement_hooks.h"
#include "exit_now.h"
#include "Hooks/frame_pacing.h"
#include "Hooks/open_flash_texture.h"
#include "Render/gpu_view.h"
#include "Render/native_view.h"
#include "Render/renderer_mode.h"
#include "Render/renderer_switch.h"
#include "Render/sync_gpu/native_only.h"
#include "Render/sync_gpu/sync_graphics_system.h"
#include "History/score_history.h"
#include "Hooks/profile_xam.h"
#include "Input/keyboard_search_driver.h"
#include "Input/mouse_menus_driver.h"
#include "Input/touch_driver.h"
#include "Input/v011/band3_input_driver.h"
#include "Render/v011/band3_gpu_driver.h"
#include "Render/v011/resolution_scale.h"
#include "Input/virtual_instrument.h"
#include "Launcher/game_data_check.h"
#include "Launcher/launcher_cvars.h"
#include "Launcher/launcher_dialog.h"
#include "Launcher/sdk_overlays.h"
#include "Launcher/launcher_platform.h"
#include "Launcher/launcher_start.h"
#include "Launcher/launcher_style.h"
#include "Launcher/mic_meter.h"
#include "Lights/lights.h"
#include "Net/discord.h"
#include "Net/home_assistant.h"
#include "Net/http_server.h"
#include "Net/online_hooks.h"
#include "Party/party.h"
#include "Net/scrobble.h"
#include "Net/song_requests.h"
#include "Net/update_notice.h"
#include "Net/update_startup.h"
#include "sdk_compat/legacy_options.h"
#include "Test/test_server.h"
#include "Video/music_video_icon.h"
#include "Content/autochart.h"
#include "sdk_compat/cvar.h"
#include "sdk_compat/filesystem.h"
#include "sdk_compat/folders.h"
#include "sdk_compat/kernel.h"
#include "sdk_compat/ui_host.h"

// The recompiled code without the digest of the default.xex it was made from.
// With one, the SDK refuses any other executable, and band3 runs Rock Band 3's
// Title Update 5 xex on the code made from Rock Band 3 Deluxe's (rb3dx.cpp);
// the launcher checks the game's files itself (CheckGameData).
inline rex::kernel::RecompiledModule& Band3Code() {
  static rex::kernel::RecompiledModule module("band3", [] {
    rex::ppc::PPCImage image = GetRecompiledModule().GetImage();
    image.section_digest = {};
    return image;
  }());
  return module;
}

class Band3App : public rex::app::TitleApp {
 public:
  Band3App() : TitleApp("band3", Band3Code()) {}

 protected:
  // the SDK's SDL input module, loaded for band3's input driver to start
  // itself (band3's owns every pad, so hid.drivers names only it, and the app
  // would otherwise open no SDL module)
  void OnModules(std::vector<std::string>& modules) override {
    modules.push_back(band3::input::kSdlModule);
  }

  void OnRegisterModules(std::vector<rex::IModule*>& modules) override {
    modules.push_back(&band3::input::Band3InputModule());
    // band3's GPU, run when gpu.driver is band3 (Milestone C)
    modules.push_back(&band3::render::Band3GpuModule());
    // the game's sound through PipeWire itself, run when apu.driver is
    // pipewire (SetUpOutput, for pipewire_audio on Linux)
    modules.push_back(&band3::audio::Band3AudioModule());
  }

  // Before band3.toml, the environment and the command line apply: band3's
  // settings registered (old flat names mapped), band3_config.ini's folders and
  // band3's defaults for SDK settings at the title layer, so those all win
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    if (auto registered = band3::sdk_compat::RegisterSettings(settings); !registered) {
      return registered;
    }
    const auto anchor = band3::IniAnchor();
    auto from_ini = [&](std::string_view setting, const std::string& value) {
      if (value.empty()) return;
      const auto path = band3::paths::Resolve(value, anchor);
      (void)settings.SetText(rex::SettingLayer::kTitle, setting, rex::string::PathToUTF8(path));
    };
    from_ini("title.game_root", band3::ReadIniGameDataRoot());
    from_ini("app.user_root", band3::ReadIniString("user_data_root"));
    from_ini("app.cache_root", band3::ReadIniString("cache_root"));
    // the folders with nothing set in band3.toml, the environment or the
    // command line, which apply after this: the launcher's defaults
    default_folders_ = {rex::string::to_path(rex::cvar::GetFlagResolved("title.game_root")),
                        band3::sdk::UserRoot()};
    for (const auto& d : band3::settings::kStartupDefaults) {
      (void)settings.SetText(rex::SettingLayer::kTitle, d.cvar, d.value);
    }
    // band3's input driver (src/Input/v011) alone: it owns every pad
    (void)settings.SetText(rex::SettingLayer::kTitle, "hid.drivers", band3::input::kHidDrivers);
    // the game reads the pads while another window has the focus, as it always
    // has in band3; since v0.13 the SDK leaves them neutral without this
    (void)settings.SetText(rex::SettingLayer::kTitle, "hid.background_input", "true");
    // renderer picks the graphics driver (gpu.driver, read once as the drivers
    // start): band3's for native, the SDK's emulated GPU otherwise
    // (renderer_mode.h GpuDriverFor). Set at the title layer now for the
    // default, then again as band3.toml, the environment and the command line
    // set renderer; a gpu.driver set in one of those wins. After startup
    // gpu.driver refuses changes: renderer then applies at the next start
    // (RendererRestartNeeded).
    {
      const bool presents = band3::render::sync_gpu::CanPresentNativeOnly();
      auto map = [presents](std::string_view renderer) {
        (void)rex::GetSettingsRegistry().SetText(rex::SettingLayer::kTitle, "gpu.driver",
                                                 band3::render::GpuDriverFor(renderer, presents));
      };
      map(REXCVAR_GET(renderer));
      rex::cvar::RegisterChangeCallback("renderer", [map](std::string_view, std::string_view value) { map(value); });
    }
    // Render scale (band3's resolution_scale) sets the emulated GPU's two draw
    // scales at the title layer, now and as band3.toml, the environment and the
    // command line set it, as renderer does gpu.driver; the GPU reads them as
    // it starts, so later changes wait for the next start
    {
      auto scale = [](int32_t value) {
        band3::render::ApplyResolutionScale(rex::GetSettingsRegistry(), value);
      };
      scale(REXCVAR_GET(resolution_scale));
      rex::cvar::RegisterChangeCallback("resolution_scale", [scale](std::string_view, std::string_view value) {
        scale(std::atoi(std::string(value).c_str()));
      });
    }
    // the SDK's own overlays (its settings menu, debug overlay, console and
    // achievements list) are band3's instead: their hotkeys locked unbound
    band3::launcher::TurnOffSdkOverlays(settings);
    // the emulated GPU reads its resolves back (v0.10's d3d12_readback_resolve in
    // the manifest), for LockBitmap's reads in the Art Library and elsewhere
    (void)settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.readback_resolve", "fast");
    // v0.10 SDK options main.cpp held back from the SDK's parse, which refuses
    // them with a box (sdk_compat/legacy_options.h), set now the SDK's modules
    // have registered their settings, just before the SDK sets the rest; the
    // lines are logged in OnInit
    held_option_lines_ = band3::sdk_compat::ApplyHeldOptions(
        band3::sdk_compat::TakeHeldOptions(), [](std::string_view name, std::string_view value) {
          return rex::cvar::SetFlagFromCommandLine(name, value);
        });
    return rex::Ok();
  }

  // The SDK asks for these once band3.toml, the environment and the command line
  // have applied and before its modules start, which fixes its folders: the one
  // place to resolve band3.toml's relative ones.
  rex::platform::CrashReporterOptions GetCrashOptions() override {
#ifdef __ANDROID__
    band3::crash_trace::UseAppFolder();
#endif
    // --settings_reference=<file>: write it and quit, before a window, the GPU
    // or a pad is opened (package.py runs it, on CI's screenless machines too)
    // and so without the two settings the SDK's SDL drivers register later
    if (const std::string out = REXCVAR_GET(settings_reference); !out.empty()) {
      band3::ExitNow(band3::launcher::WriteSettingsReference(rex::string::to_path(out)) ? 0 : 1);
    }
    for (const char* folder : {"title.game_root", "app.user_root", "app.cache_root"}) {
      if (rex::cvar::GetFlagSource(folder) != rex::cvar::Source::kConfig) continue;
      band3::sdk::ResolveFolder(folder, rex::SettingLayer::kFile, band3::IniAnchor());
    }
    // the Steam Deck's defaults, for what those left unset: before the drivers
    // are picked, as they choose the renderer and with it the graphics driver
    // (OnConfigure). Applied in OnInit, a Deck ran the emulated GPU.
    band3::steam_deck::ApplyDefaults();
    // the settings are final and the drivers not picked yet: how the game's
    // sound goes out (pipewire_audio, or SDL's buffers)
    band3::audio::SetUpOutput();
    return rex::app::TitleApp::GetCrashOptions();
  }

  // the systems run and every settings layer has applied
  rex::Result<void> OnInit() override {
    // band3's first line, so any log says which build wrote it
    REXLOG_INFO("band3 build {} (rexglue 0.16.1 port; graphics driver {})", band3::BuildTag(),
                rex::cvar::GetFlagByName("gpu.driver"));
    // and this one which run it was, for a bug report to find it by
    REXLOG_INFO("{}{}", band3::bug_report::kRunLine, band3::crash_trace::RunId());
    for (const std::string& line : held_option_lines_) REXLOG_WARN("{}", line);
    // a relaunch (rb3e_relaunch_game) starts before the last run has closed
    band3::relaunch::WaitForPrevious();
    // an update cut off partway is undone before anything opens band3's
    // files (this may start the build it puts back, and end here), and an
    // update that finished has its leftovers cleared, now that the build
    // before it has exited
    band3::update::RecoverAtStart();
    band3::ApplyLegacyIni();
    band3::settings::MigrateRendererSettings();
    band3::settings::MigratePostEffects();
    // what band3.toml, the environment and the command line set past band3's
    // ranges (v0.11's registry doesn't know them) goes back to its default
    rex::cvar::EnforceConstraints();
    band3::AddSettingArgs();
    band3::settings::Init();
    band3::settings::SnapshotStartupSettings();
    band3::input::InitVirtualInstrument();
    band3::test::Init();
#ifdef _WIN32
    if (REXCVAR_GET(dred)) band3::crash_trace::EnableDred();
#endif
    if (REXCVAR_GET(test_port) == 0) report_crash_ = band3::crash_trace::ShowLastCrashNotice();

    band3::SetGameDataRoot(rex::string::to_path(rex::cvar::GetFlagResolved("title.game_root")));
    band3::SetUserDataRoot(band3::sdk::UserRoot());
    // the version of the game over the player's copy, before anything reads it
    band3::content::RecoverVersions(band3::GameVersionsFolder(band3::sdk::UserRoot()));
    band3::content::SetVersionSettings({band3::GameVersionsFolder(band3::sdk::UserRoot()),
                                        band3::content::VersionChoiceFrom(REXCVAR_GET(game_version))});
    REXLOG_INFO("Folders: game data {}, user data {}, cache {} (ini: {})",
                rex::string::PathToUTF8(band3::GameDataRoot()),
                rex::string::PathToUTF8(band3::sdk::UserRoot()),
                rex::cvar::GetFlagResolved("app.cache_root"),
                rex::string::PathToUTF8(band3::LegacyIniPath()));
    // the window's picture follows the graphics driver the SDK started (band3's
    // sets native-only in its Initialize, before this); F8 and the renderer
    // setting follow from here (renderer_switch.h)
    {
      // under the SDK's emulated GPU band3 draws the native picture over its
      // present (native_view.h's DrawNativeOverlayPicture)
      const band3::render::StartupGpuPlan gpu = band3::render::PlanRunningGpu(
          REXCVAR_GET(renderer), band3::render::sync_gpu::NativeOnly(), true);
      band3::render::StartRendererSwitch(gpu, band3::render::sync_gpu::CanPresentNativeOnly());
      for (const std::string& line : gpu.log) REXLOG_INFO("{}", line);
    }
    app_context_ = std::make_unique<rex::ui::WindowedAppContext>(&GetUI());
    // band3's fonts (the launcher's and its RB3 theme's), as v0.10's
    // OnConfigureFonts added them; v0.11 takes fonts here
    band3::launcher::AddLauncherFonts(&GetUI().GetFonts());
    // band3's dialogs (src/sdk_compat/ui_host.h) go on the UI system from here
    dialog_host_ = band3::ui::MakeUISystemHost(GetUI());
    band3::ui::SetDialogHost(dialog_host_.get());
    // typing to search the song list sees keys before band3's binds, then the
    // binds and band3's UI over the game (src/ingame_ui.h), and the mouse in menus
    band3::input::StartKeyboardSearch(GetUI());
    band3::binds::Start(GetUI());
    band3::input::StartMouseMenus(GetUI());
    // a touch screen as an instrument, and as the mouse in menus
    band3::input::touch::Start(GetUI());
    ingame_ui_ = std::make_unique<band3::InGameUI>(band3::InGameUI::Host{
        .ui = &GetUI(),
        .config_path = [] { return std::filesystem::path(REX_PATHS().config_file.Get()); },
        .restart =
            [this] {
              if (!band3::relaunch::StartAgain()) {
                REXLOG_WARN("Settings: couldn't restart band3; the change applies at the next start");
                return;
              }
              Quit();
            },
        .quit = [this] { Quit(); },
    });
    rex::cvar::FinalizeInit();
    // the window's close (its button, Alt+F4) as v0.10's OnWindowCloseRequested
    // answered it: not while an update installs, and the launcher asks first
    // about unsaved settings (close_guard.h)
    band3::close_guard::Start(
        [this] {
          return band3::launcher::AnswerClose({
              .installing = launcher_ && launcher_->IsInstalling(),
              .editing = launcher_ && launcher_->IsEditing(),
              .unsaved = launcher_ && launcher_->HasUnsavedChanges(),
          });
        },
        [this] {
          GetUI().PostTask([this] {
            if (!launcher_) return;
            band3::ui::ImGuiContextScope imgui(GetUI().GetImGuiIO().Ctx);
            launcher_->RequestQuit();
          });
        },
        [this] { GetUI().PostTask([this] { ToggleFullscreen(); }); });
    // songs dropped on the window, in the launcher and in the game
    band3::content::drop::Start(REX_PATHS().config_file.Get());
    band3::drop_events::Start();
    // content import swaps/removals staged in game, before the launcher reads manifests
    ApplyPendingContentImports(band3::sdk::UserRoot());
    // the launcher, when it's wanted (launcher_start.h): main.cpp runs frames
    // while it's open and launches the title after its Play
    if (!ShowLauncher()) {
      StartFrameCap();
      band3::settings::SnapshotStartupValues();
    }
    return rex::Ok();
  }

 public:
  // band3's launcher is up, holding the title back (main.cpp)
  bool LauncherOpen() const { return launcher_ != nullptr; }

 protected:

  // game:\ for a disc image, a Games on Demand copy, or any copy with a version
  // added over it: band3 reads its files (game_version.h). A plain folder is
  // left to the SDK.
  rex::Result<std::shared_ptr<rex::filesystem::IFileSystemProvider>> CreateGameSource() override {
    auto files = band3::content::GameDataFiles(band3::GameDataRoot());
    if (!files) return std::shared_ptr<rex::filesystem::IFileSystemProvider>();
    REXLOG_INFO("game:\\ is read by band3 from {}", rex::string::PathToUTF8(band3::GameDataRoot()));
    return band3::content::GameSourceProvider(std::move(files));
  }

  // the title is loaded and its main thread not started yet
  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    REXLOG_INFO("{}", band3::bug_report::kGameLine);
    const std::filesystem::path user_data = band3::sdk::UserRoot();
    // the guest memory's /dev/shm file unlinked now it's mapped
    band3::guest_memory_file::Release();
    band3::crash_trace::WatchGuestFaults();
    band3::crash_trace::RunCrashTest();
    // content imports staged in game (swaps/removals), before game:\ lists their
    // layers and live content scans their songs
    ApplyPendingContentImports(user_data);
    // game:\ writes to the user data folder, before the game opens anything
    // there; the content imports' layers are read between it and the game data
    if (!band3::MountGameWrites(title.GetFileSystem(), band3::GameDataRoot(),
                                band3::GameWritesFolder(user_data),
                                band3::GameImportLayers(user_data))) {
      REXLOG_WARN("game:\\ is the game data alone: what the game writes there is lost");
    }
    // a song cache rb3e_delete_songcache marked, before the game mounts it
    band3::song_cache::DeletePending(user_data);
    // a save imported or restored in the settings, before the game loads its saves
    ApplyImportedSave(user_data);
    // and a copy of each profile's save as it was before this game
    BackUpSaves(user_data);
    if (!band3::video::WriteMusicVideoIcon(band3::GameWritesFolder(user_data))) {
      REXLOG_WARN("Music video marks: can't write the icon");
    }
    if (!band3::content::autochart::WriteIcon(band3::GameWritesFolder(user_data))) {
      REXLOG_WARN("origin icons: can't write Autochart's icon");
    }
    if (!band3::open_tap::WriteOpenFlash(band3::GameWritesFolder(user_data))) {
      REXLOG_WARN("Open and tap notes: can't write the open notes' flash texture");
    }
    if (!band3::content::ResolveSdkContentExports()) {
      REXLOG_ERROR("content: the SDK's content exports are missing, can't continue");
      std::abort();
    }
    if (!band3::profile_xam::ResolveSdkExports()) {
      REXLOG_ERROR("profiles: the SDK's user exports are missing, can't continue");
      std::abort();
    }
    // RB3's achievements as band3's banners, not the SDK's toast
    band3::achievements::Attach(&title.GetAchievementManager(), title.GetTitleXDBF());
    band3::profile_xam::Start(user_data);
    // from now on a controller left out keeps the others' players (before
    // this, the launcher's, they close up over it)
    band3::input::GameStarted();
    band3::online::Start();
    band3::content::StartLiveContent(&title.GetFileSystem());
    band3::content::StartGameSongSnapshot();
    const std::filesystem::path config = REX_PATHS().config_file.Get();
    band3::discord::Start();
    band3::scrobble::Start(config);
    // where Deluxe's settings band3 takes over are saved, the first start
    band3::deluxe_settings::SetConfigPath(config);
    band3::requests::Start(config);
    band3::requests::GameStarted();
    band3::ha::Start();
    band3::lights::Start();
    band3::audio::StartUsbMics();
    // BAND3_NATIVE_VIEW_DUMP's captures, and the MiSTer's stream (crt_output)
    // the native renderer's worker draws
    band3::render::StartDumpIfRequested();
    band3::groovy::StartCrtOutput();
    // no window object on v0.11: the harness's keys, mouse and pictures wait for D
    band3::test::StartServer(&title, app_context_.get(), nullptr);
    band3::perf_log::Start();
    // a banner when the GPU runs below the manual clock set for it (Linux)
    band3::gpu_clock_watch::Start();
    band3::history::OpenForGame();
    // before it too: the party queue, which it serves
    band3::party_queue::Start(REX_PATHS().config_file.Get());
    band3::http::StartServer();
    // the game's own Quit (its exit DTA function) ends band3
    band3::app::SetQuit([this] { Quit(); });
    return rex::Ok();
  }

  void OnShutdown() override {
    // no more answers from the launcher, which goes below
    band3::close_guard::Stop();
    // before the content they're added to goes; a copy under way stops
    band3::drop_events::Stop();
    band3::content::drop::Stop();
    StopWindowModeWatch();
    band3::achievements::Attach(nullptr, nullptr);
    band3::pacing::StopFrameCap();
    band3::stall_watch::Stop();
    band3::perf_log::Stop();
    band3::gpu_clock_watch::Stop();
    // the Rooms client's thread reaches into the game, so it ends first
    band3::online::Stop();
    band3::http::StopServer();
    // after it: what it's waiting on the game for has been given up
    band3::party_queue::Stop();
    band3::test::StopServer();
    band3::discord::Stop();
    band3::scrobble::Stop();
    band3::requests::Stop();
    band3::ha::Stop();
    band3::lights::Stop();
    band3::audio::StopUsbMics();
    band3::audio::StopMusicReadAhead();
    // band3's dialogs go before the UI system does (their guards reach into it),
    // with ImGui's context current: their textures and screens let go through it
    {
      band3::ui::ImGuiContextScope imgui(GetUI().GetImGuiIO().Ctx);
      band3::render::StopNativeOverlayPicture();
      launcher_.reset();
      ingame_ui_.reset();
    }
    band3::input::touch::Stop();
    band3::input::StopMouseMenus();
    band3::binds::Stop();
    band3::input::StopKeyboardSearch();
    band3::ui::SetDialogHost(nullptr);
    // the MiSTer told the stream's over, before the worker that feeds it goes
    band3::groovy::StopCrtOutput();
    // OnShutdown comes before the drivers' Shutdown: the native picture off
    // band3's present (the driver's own stop is then a no-op) and the GPU done
    // with what it sampled, then the native view, before the GPU device goes
    const bool settled = band3::render::StopNativePresent();
    band3::render::StopNativeView();
    if (settled) {
      band3::render::GpuRenderer::Get().Shutdown();
    } else {
      // a present that never ends (a hung GPU, a display that takes no more
      // frames) would hold up the SDK's own shutdown, which waits for the
      // present thread; everything of band3's is stopped and saved by now
      REXLOG_WARN("native renderer: left running, as the GPU may still read its pictures; "
                  "ending band3 without the rest of the shutdown");
      band3::ExitNow(0);
    }
  }

 private:
  // --launcher, for this start only: a value saved in band3.toml doesn't count
  static bool LauncherFlag() {
    return REXCVAR_GET(launcher) && rex::cvar::GetFlagSource("launcher") != rex::cvar::Source::kConfig;
  }

  // Shows the launcher when it's wanted, as v0.10's OnFinalizePaths did; true
  // when it shows. The title waits for its Play (main.cpp).
  bool ShowLauncher() {
    const std::filesystem::path game_data = band3::GameDataRoot();
    const auto check = band3::launcher::CheckGameData(game_data);
    // which game, version and build the player's xex is, for crash reports
    const auto game = band3::content::OpenGame(game_data);
    if (game.added) {
      REXLOG_INFO("Game version: {}, over the player's copy", band3::content::VersionName(game.added->version));
    }
    if (const auto xex = band3::content::
            ReadXexIdentity(*game.files, "default.xex")) {
      REXLOG_INFO("default.xex: title {:08X}, version {:08X}, executable linked {:08X}", xex->title_id,
                  xex->version, xex->pe_timestamp);
    }
    if (!check.ok) {
      REXLOG_WARN("Game data {}: {}", rex::string::PathToUTF8(game_data),
                  band3::launcher::DescribeCheck(check));
    }
    const auto decision = band3::launcher::DecideLauncher({
        .test_port = REXCVAR_GET(test_port) != 0,
        .relaunched = band3::relaunch::WasRelaunched(),
        .game_data_ok = check.ok,
        .launcher_flag = LauncherFlag(),
        .shift_held = band3::launcher::ShiftHeld(),
        .show_launcher = REXCVAR_GET(show_launcher),
        .update_unfinished = band3::update::SwapUnfinished(band3::update::InstallFolder()),
        .report_crash = !report_crash_.empty(),
    });
    // cleared, so no later save keeps it
    if (REXCVAR_GET(launcher) && !rex::cvar::SetFlagByName("launcher", "false")) {
      REXLOG_WARN("Launcher: couldn't clear the launcher setting");
    }
    REXLOG_INFO("Launcher: {}", decision.reason);
    if (!decision.show) return false;
    startup_user_root_ = band3::sdk::UserRoot();
    startup_cache_root_ = rex::cvar::GetFlagByName("app.cache_root");
    // for Settings > Lights: the kits it lists and tests (it also starts with the game)
    band3::lights::Start();
    // the launcher touches ImGui as it's built (its screens' input), outside a frame
    band3::ui::ImGuiContextScope imgui(GetUI().GetImGuiIO().Ctx);
    launcher_ = std::make_unique<band3::launcher::LauncherDialog>(
        nullptr,
        band3::launcher::LauncherHost{
            .config_path = REX_PATHS().config_file.Get(),
            // not the folders in use: a save leaves out what's at its default
            .path_defaults = default_folders_,
            .anchor = band3::IniAnchor(),
            .game_data_root = [] { return rex::string::to_path(rex::cvar::GetFlagResolved("title.game_root")); },
            .user_data_root = [] { return band3::sdk::UserRoot(); },
            .refresh_rate =
                [this] { return band3::launcher::DisplayRefreshRate(NativeWindowHandle()); },
            .native_window = [this] { return NativeWindowHandle(); },
            .start_game = [this](bool restart) { StartFromLauncher(restart); },
            .quit = [] { rex::app::RequestShutdown(0); },
            .immediate_drawer = [] { return band3::ui::TextureDrawer(); },
            .report_crash = std::exchange(report_crash_, {}),
        });
    ingame_ui_->SetHidden(true);
    // While the launcher is up band3 applies the window mode over the SDK, which
    // follows the fullscreen setting: it would take a windowed launcher
    // fullscreen as the game's Window mode is set in it. Posted twice, so this
    // comes after the SDK's own change. The SDK opened the window by the setting
    // before OnInit, so a windowed launcher over a fullscreen game starts by
    // leaving fullscreen.
    for (const char* cvar : kWindowModeSettings) {
      rex::cvar::RegisterChangeCallback(cvar, [this](std::string_view, std::string_view) {
        GetUI().PostTask([this] {
          GetUI().PostTask([this] {
            if (launcher_) ApplyWindowMode();
          });
        });
      });
    }
    ApplyWindowMode();
    return true;
  }

  // The launcher's watches on the window mode's settings. Off before the UI
  // system goes: the SDK clears its settings' values after that, which calls
  // them.
  static constexpr const char* kWindowModeSettings[] = {"fullscreen", "launcher_window"};
  static void StopWindowModeWatch() {
    for (const char* cvar : kWindowModeSettings) rex::cvar::UnregisterChangeCallbacks(cvar);
  }

  static bool LauncherIsWindowed() {
    return band3::launcher::LauncherWindowed(REXCVAR_GET(launcher_window));
  }

  // the window to the launcher's mode while it's up, otherwise the game's
  void ApplyWindowMode() {
    const bool fullscreen = band3::launcher::WindowFullscreen(
        {.game_fullscreen = rex::cvar::Query<bool>("fullscreen"),
         .launcher_up = launcher_ != nullptr,
         .launcher_windowed = LauncherIsWindowed()});
    if (fullscreen != band3::window_mode::IsFullscreen()) band3::window_mode::SetFullscreen(fullscreen);
  }

  // Alt+Enter: the window to fullscreen and back, by the fullscreen setting. In
  // a launcher with a window mode of its own it switches just the window: the
  // setting is the game's, which Play then applies.
  void ToggleFullscreen() {
    if (launcher_ && LauncherIsWindowed()) {
      band3::window_mode::SetFullscreen(!band3::window_mode::IsFullscreen());
      return;
    }
    const bool fullscreen = !rex::cvar::Query<bool>("fullscreen");
    if (!rex::cvar::SetFlagByName("fullscreen", fullscreen ? "true" : "false")) {
      REXLOG_WARN("Alt+Enter: couldn't switch fullscreen {}", fullscreen ? "on" : "off");
    }
  }

  void* NativeWindowHandle() {
    const auto window = GetUI().GetNativeWindow();
    return window ? window->window : nullptr;
  }

  // The frame cap (src/Hooks/frame_pacing.h), with the settings the game
  // starts with, as main's OnFinalizePaths and launcher Play started it: once
  // the window and band3's GPU driver (whose vblank it lets run free) exist, and
  // before the title's GPU reads the guest's refresh rate (LaunchTitle). The
  // port left it out in Milestone A and never put it back, so frame_cap did
  // nothing on v0.11 and the vblank paced the game, a core busy waiting.
  void StartFrameCap() {
    band3::pacing::StartFrameCap(NativeWindowHandle(), [this](std::function<void()> task) {
      app_context_->CallInUIThreadDeferred(std::move(task));
    });
  }

  // The launcher's Play: the settings read at startup are taken again from
  // what the launcher left, then the title starts (main.cpp leaves its loop
  // once the launcher is gone). The game data folder applies now (v0.11 reads
  // title.game_root at LaunchTitle); a new user data or cache folder, or a new
  // input setting the drivers can't follow (`restart`), needs band3 to start
  // again, which it does.
  void StartFromLauncher(bool restart) {
    const bool folders_moved = band3::sdk::UserRoot() != startup_user_root_ ||
                               rex::cvar::GetFlagByName("app.cache_root") != startup_cache_root_;
    if (restart || folders_moved) {
      if (band3::relaunch::StartAgain()) {
        REXLOG_INFO("Launcher: starting band3 again for the {}", folders_moved ? "new folders" : "new input setting");
        rex::app::RequestShutdown(0);
        return;
      }
      REXLOG_WARN("Launcher: couldn't restart band3; the change applies at the next start");
    }
    band3::launcher::CloseMicMeters();
    band3::settings::SnapshotStartupSettings();
    band3::AddSettingArgs();
    band3::sdk::ResolveFolder("title.game_root", rex::SettingLayer::kRuntime, band3::IniAnchor());
    band3::SetGameDataRoot(rex::string::to_path(rex::cvar::GetFlagResolved("title.game_root")));
    // not inside the launcher's draw, which this runs in, but in the next
    // frame's (another dialog's): its textures go where no overlay render
    // overlaps, whichever GPU draws the overlays
    auto close = [this] {
      launcher_.reset();
      StopWindowModeWatch();
      // the game's window mode, before the frame cap reads its display's rate
      ApplyWindowMode();
      ingame_ui_->SetHidden(false);
      StartFrameCap();
      band3::settings::SnapshotStartupValues();
      REXLOG_INFO("Launcher: Play, starting the game from {}", rex::string::PathToUTF8(band3::GameDataRoot()));
    };
    if (!band3::binds::RunInFrame(close)) GetUI().PostTask(std::move(close));
  }

  // closes band3 as the window's close button would: online play lets go of
  // the router's port mapping and the Rooms server first
  void Quit() {
    app_context_->CallInUIThreadDeferred([] {
      band3::online::Stop();
      band3::lights::Stop();
      rex::app::RequestShutdown(0);
    });
  }

  // content import swaps and removals staged in game (content_import.h)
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
                  rex::string::PathToUTF8(result.backup));
    }
  }

  // each profile's save copied to save_backups, the newest few kept
  // (save_import.h); a failure is only logged
  static void BackUpSaves(const std::filesystem::path& user_data) {
    for (const auto& done : band3::save_import::BackUpSaves(user_data, band3::save_import::NowStamp())) {
      const std::string profile = band3::profiles::XuidText(done.xuid);
      if (!done.folder.empty()) {
        REXLOG_INFO("Save backups: copied profile {}'s save to {}{}", profile,
                    rex::string::PathToUTF8(done.folder),
                    done.deleted ? "; old automatic backups deleted: " + std::to_string(done.deleted) : "");
      }
      if (done.damaged) {
        REXLOG_WARN(
            "Save backups: profile {}'s save looks damaged, so it isn't backed up and the older "
            "backups are kept: {} If progress is missing, Settings > Game > Profile > Restore a "
            "backup puts one back",
            profile, done.problem);
      } else if (!done.problem.empty()) {
        REXLOG_WARN("Save backups: profile {}: {}", profile, done.problem);
      }
    }
  }

  std::unique_ptr<rex::ui::WindowedAppContext> app_context_;
  // what OnConfigure did with the held-back v0.10 options, for OnInit's log
  std::vector<std::string> held_option_lines_;
  // the crashed run the player asked to report, for the launcher; "" for none
  std::string report_crash_;
  std::unique_ptr<band3::ui::DialogHost> dialog_host_;
  std::unique_ptr<band3::InGameUI> ingame_ui_;
  // the launcher while it's up, before the title starts (src/Launcher/)
  std::unique_ptr<band3::launcher::LauncherDialog> launcher_;
  // the game data and user data folders with nothing set (OnConfigure)
  band3::launcher::PathDefaults default_folders_;
  std::filesystem::path startup_user_root_;
  std::string startup_cache_root_;
};
