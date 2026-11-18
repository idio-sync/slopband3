// band3's app on rexglue v0.11 (rex::app::TitleApp).
//
// rexglue 0.11 port, Milestone A: the game on the SDK's emulated GPU and its
// own input, with no launcher. The dialogs, launcher, key binds, band3's input
// system and GPU come back with milestones B-D, the game:\ overlay and live
// content's XAM side with F (src/port_stubs/README.md). The v0.10 app this
// replaces is in git history (src/band3_app.h before the port).
//
// v0.10 ReXApp hook          here
// OnConfigurePaths           OnConfigure (title-layer paths from band3_config.ini)
// OnPostInitLogging          OnConfigure (startup defaults) + OnInit (the rest)
// OnFinalizePaths (launcher) Milestone D
// OnPreSetup (GPU, input)    OnConfigure: renderer locked to emulated; B and C
// OnPostSetup                OnTitleLaunch
// OnShutdown                 OnShutdown
// CallInUIThreadDeferred     app_context_ (over IUISystem::PostTask)

#pragma once

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#include <rex/app/title_app.h>
#include <rex/logging/logger.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>
#include <rex/ui/windowed_app_context.h>

#include "generated/band3_init.h"

#include "app_quit.h"
#include "build_tag.h"
#include "config.h"
#include "crash_trace.h"
#include "game_writes.h"
#include "ingame_ui.h"
#include "Launcher/binds.h"
#include "guest_memory_file.h"
#include "paths.h"
#include "perf_log.h"
#include "relaunch.h"
#include "settings.h"
#include "stall_watch.h"
#include "steam_deck.h"
#include "Audio/usb_mic_capture.h"
#include "Content/content_hooks.h"
#include "Content/game_song_list.h"
#include "Content/live_content.h"
#include "Content/save_import.h"
#include "Game/SongCache.h"
#include "History/score_history.h"
#include "Hooks/profile_xam.h"
#include "Input/v011/band3_input_driver.h"
#include "Input/virtual_instrument.h"
#include "Launcher/launcher_cvars.h"
#include "Lights/lights.h"
#include "Net/discord.h"
#include "Net/home_assistant.h"
#include "Net/http_server.h"
#include "Net/online_hooks.h"
#include "Net/scrobble.h"
#include "Net/song_requests.h"
#include "Test/test_server.h"
#include "Video/music_video_icon.h"
#include "sdk_compat/cvar.h"
#include "sdk_compat/filesystem.h"
#include "sdk_compat/kernel.h"
#include "sdk_compat/ui_host.h"

class Band3App : public rex::app::TitleApp {
 public:
  Band3App() : TitleApp("band3", kPPCImageConfig) {}

 protected:
  // band3's modules compiled into the program: its input driver
  void OnRegisterModules(std::vector<rex::IModule*>& modules) override {
    modules.push_back(&band3::input::Band3InputModule());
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
    from_ini("paths.user_root", band3::ReadIniString("user_data_root"));
    from_ini("paths.cache_root", band3::ReadIniString("cache_root"));
    for (const auto& d : band3::settings::kStartupDefaults) {
      (void)settings.SetText(rex::SettingLayer::kTitle, d.cvar, d.value);
    }
    // band3's input driver (src/Input/v011) ahead of the SDK's
    (void)settings.SetText(rex::SettingLayer::kTitle, "hid.drivers", band3::input::kHidDrivers);
    // the native GPU isn't on v0.11 yet (Milestone C)
    (void)settings.SetText(rex::SettingLayer::kLock, "band3.renderer", "emulated");
    // the emulated GPU reads its resolves back (v0.10's d3d12_readback_resolve in
    // the manifest), for LockBitmap's reads in the Art Library and elsewhere
    (void)settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.readback_resolve", "fast");
    return rex::Ok();
  }

  // the systems run and every settings layer has applied
  rex::Result<void> OnInit() override {
    // band3's first line, so any log says which build wrote it
    REXLOG_INFO("band3 build {} (rexglue 0.11 port, milestone A: emulated GPU, no launcher)",
                band3::BuildTag());
    // --settings_reference=<file>: write it and quit, before anything else starts
    if (const std::string out = REXCVAR_GET(settings_reference); !out.empty()) {
      std::quick_exit(band3::launcher::WriteSettingsReference(rex::string::to_path(out)) ? 0 : 1);
    }
    // a relaunch (rb3e_relaunch_game) starts before the last run has closed
    band3::relaunch::WaitForPrevious();
    band3::steam_deck::ApplyDefaults();
    band3::ApplyLegacyIni();
    band3::settings::MigrateRendererSettings();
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
    if (REXCVAR_GET(test_port) == 0) band3::crash_trace::ShowLastCrashNotice();

    band3::SetGameDataRoot(rex::string::to_path(rex::cvar::GetFlagByName("title.game_root")));
    band3::SetUserDataRoot(band3::sdk::UserRoot());
    REXLOG_INFO("Folders: game data {}, user data {}, cache {} (ini: {})",
                rex::string::PathToUTF8(band3::GameDataRoot()),
                rex::string::PathToUTF8(band3::sdk::UserRoot()),
                rex::cvar::GetFlagByName("paths.cache_root"),
                rex::string::PathToUTF8(band3::LegacyIniPath()));
    app_context_ = std::make_unique<rex::ui::WindowedAppContext>(&GetUI());
    // band3's dialogs (src/sdk_compat/ui_host.h) go on the UI system from here
    dialog_host_ = band3::ui::MakeUISystemHost(GetUI());
    band3::ui::SetDialogHost(dialog_host_.get());
    // band3's key binds and its UI over the game (src/ingame_ui.h)
    band3::binds::Start(GetUI());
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
    band3::settings::SnapshotStartupValues();
    rex::cvar::FinalizeInit();
    return rex::Ok();
  }

  // the title is loaded and its main thread not started yet
  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    const std::filesystem::path user_data = band3::sdk::UserRoot();
    // the guest memory's /dev/shm file unlinked now it's mapped
    band3::guest_memory_file::Release();
    band3::crash_trace::WatchGuestFaults();
    band3::crash_trace::RunCrashTest();
    // game:\ writes to the user data folder, before the game opens anything there
    if (!band3::MountGameWrites(title.GetFileSystem(), band3::GameDataRoot(),
                                band3::GameWritesFolder(user_data))) {
      REXLOG_WARN("game:\\ is the game data alone: what the game writes there is lost");
    }
    // a song cache rb3e_delete_songcache marked, before the game mounts it
    band3::song_cache::DeletePending(user_data);
    // a save imported or restored in the settings, before the game loads its saves
    ApplyImportedSave(user_data);
    if (!band3::video::WriteMusicVideoIcon(band3::GameWritesFolder(user_data))) {
      REXLOG_WARN("Music video marks: can't write the icon");
    }
    if (!band3::content::ResolveSdkContentExports()) {
      REXLOG_ERROR("content: the SDK's content exports are missing, can't continue");
      std::abort();
    }
    if (!band3::profile_xam::ResolveSdkExports()) {
      REXLOG_ERROR("profiles: the SDK's user exports are missing, can't continue");
      std::abort();
    }
    band3::profile_xam::Start(user_data);
    band3::online::Start();
    band3::content::StartLiveContent(&title.GetFileSystem());
    band3::content::StartGameSongSnapshot();
    const std::filesystem::path config = REX_PATHS().config_file.Get();
    band3::discord::Start();
    band3::scrobble::Start(config);
    band3::requests::Start(config);
    band3::requests::GameStarted();
    band3::ha::Start();
    band3::lights::Start();
    band3::audio::StartUsbMics();
    // no window object on v0.11: the harness's keys, mouse and pictures wait for D
    band3::test::StartServer(&title, app_context_.get(), nullptr);
    band3::perf_log::Start();
    band3::history::OpenForGame();
    band3::http::StartServer();
    // the game's own Quit (its exit DTA function) ends band3
    band3::app::SetQuit([this] { Quit(); });
    return rex::Ok();
  }

  void OnShutdown() override {
    band3::stall_watch::Stop();
    band3::perf_log::Stop();
    // the Rooms client's thread reaches into the game, so it ends first
    band3::online::Stop();
    band3::http::StopServer();
    band3::test::StopServer();
    band3::discord::Stop();
    band3::scrobble::Stop();
    band3::requests::Stop();
    band3::ha::Stop();
    band3::lights::Stop();
    band3::audio::StopUsbMics();
    ingame_ui_.reset();
    band3::binds::Stop();
    band3::ui::SetDialogHost(nullptr);
  }

 private:
  // closes band3 as the window's close button would: online play lets go of
  // the router's port mapping and the Rooms server first
  void Quit() {
    app_context_->CallInUIThreadDeferred([] {
      band3::online::Stop();
      band3::lights::Stop();
      rex::app::RequestShutdown(0);
    });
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

  std::unique_ptr<rex::ui::WindowedAppContext> app_context_;
  std::unique_ptr<band3::ui::DialogHost> dialog_host_;
  std::unique_ptr<band3::InGameUI> ingame_ui_;
};
