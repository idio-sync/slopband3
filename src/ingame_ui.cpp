#include "ingame_ui.h"

#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include <rex/logging/logger.h>
#include <rex/platform/native_window.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/ui_system.h>

#include "config.h"
#include "notices.h"
#include "paths.h"
#include "resource_stats.h"
#include "settings.h"
#include "Game/overshell_pc_menu.h"
#include "Hooks/frame_pacing.h"
#include "Hooks/profile_xam.h"
#include "Input/instrument_lab.h"
#include "Input/menu_shortcut_dialog.h"
#include "Launcher/binds.h"
#include "Launcher/ingame_settings_dialog.h"
#include "Launcher/launcher_cvars.h"
#include "Launcher/launcher_style.h"
#include "Launcher/overlay_watch.h"
#include "Launcher/ui/fps_counter.h"
#include "Launcher/ui/theme.h"
#include "Net/discord.h"
#include "Net/liveless_rooms.h"
#include "Net/song_pick_qr.h"
#include "Render/native_view.h"
#include "Render/renderer_switch.h"
#include "Render/scene_capture.h"
#include "Video/music_video.h"
#include "sdk_compat/cvar.h"
#include "sdk_compat/filesystem.h"
#include "sdk_compat/ui_host.h"

namespace band3 {

namespace {

// band3's FPS counter (src/Launcher/ui/fps_counter.h): always attached, and
// draws nothing while debug_overlay is off, so the setting can be flipped in
// the in-game settings. Under band3's menus, and takes no input.
class FpsCounterDialog : public rex::ui::ImGuiDialog {
 public:
  FpsCounterDialog() : rex::ui::ImGuiDialog(nullptr) {}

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

// src/notices.h's notes, as the in-game banners show them (v0.11 has no
// achievement picture cache, so an achievement's banner has no picture)
std::vector<band3::launcher::ui::Banner> TakeNotices() {
  std::vector<band3::launcher::ui::Banner> banners;
  for (band3::notices::Notice& n : band3::notices::Take()) {
    band3::launcher::ui::Banner& b = banners.emplace_back(band3::launcher::ui::Banner{
        .key = std::move(n.key), .title = std::move(n.title), .line = std::move(n.line),
        .highlight = n.highlight, .detail = std::move(n.detail)});
    if (n.achievement && b.line.empty()) b.line = std::format("Achievement {}", *n.achievement);
  }
  return banners;
}

// the SDK's settings menu: one of v0.11's standard overlays, by the name its
// hotkey setting (ui.bind.settings) carries
constexpr std::string_view kSdkSettingsOverlay = "settings";

}  // namespace

struct InGameUI::Dialogs {
  Host host;
  std::unique_ptr<FpsCounterDialog> fps_counter;
  std::unique_ptr<band3::song_pick_qr::SongPickQrDialog> song_pick_qr;
  std::unique_ptr<band3::input::InstrumentLabDialog> instrument_lab;
  std::unique_ptr<band3::input::MenuShortcutDialog> menu_shortcut;
  std::unique_ptr<band3::launcher::InGameSettingsDialog> ingame_settings;
  std::unique_ptr<band3::render::NativeViewDialog> native_view;
  bool hidden = false;
  // "Every SDK setting": the SDK's overlay band3 asked for (UI thread)
  band3::launcher::OverlayWatch all_settings;
};

InGameUI::InGameUI(Host host) : dialogs_(std::make_unique<Dialogs>()) {
  Dialogs& d = *dialogs_;
  d.host = std::move(host);
  rex::ui::IUISystem* ui = d.host.ui;
  d.fps_counter = std::make_unique<FpsCounterDialog>();
  d.song_pick_qr = std::make_unique<band3::song_pick_qr::SongPickQrDialog>(
      nullptr, [] { return band3::ui::TextureDrawer(); });
  // [ and ]: the playing music video earlier (when the singer's lips come
  // after the sound) or later, 50 ms a press, saved to its .ini; the
  // in-game banners say so (InGameHost::notices)
  binds::Register("bind_music_video_earlier", [] { band3::video::NudgeMusicVideo(0.05); });
  binds::Register("bind_music_video_later", [] { band3::video::NudgeMusicVideo(-0.05); });
  d.instrument_lab = std::make_unique<band3::input::InstrumentLabDialog>(nullptr);
  binds::Register("bind_instrument_lab", [&d] {
    if (d.instrument_lab && !d.hidden) d.instrument_lab->Toggle();
  });
  // the Rooms menu, in the in-game dialog with the pause menu
  binds::Register("bind_liveless_rooms", [&d] {
    if (d.ingame_settings && !d.hidden) d.ingame_settings->ToggleRooms();
  });
  // posted: the shortcut is seen while the dialogs draw, and a bind's press
  // can add or remove a dialog
  d.menu_shortcut = std::make_unique<band3::input::MenuShortcutDialog>(
      nullptr, [ui](band3::input::MenuShortcutAction action) {
        const char* bind = action == band3::input::MenuShortcutAction::kPauseMenu ? "bind_pause_menu"
                                                                                  : "bind_instrument_lab";
        if (ui) ui->PostTask([bind] { binds::Press(bind); });
      });
  d.ingame_settings = std::make_unique<band3::launcher::InGameSettingsDialog>(
      nullptr,
      band3::launcher::InGameHost{
          .config_path = [&d] { return d.host.config_path ? d.host.config_path() : std::filesystem::path(); },
          .path_defaults =
              [] {
                return band3::launcher::PathDefaults{band3::GameDataRoot(), band3::sdk::UserRoot()};
              },
          .anchor = [] { return band3::IniAnchor(); },
          .game_data_root = [] { return band3::GameDataRoot(); },
          .user_data_root = [] { return band3::sdk::UserRoot(); },
          .restart = [&d] { if (d.host.restart) d.host.restart(); },
          .native_window =
              [ui]() -> void* {
                if (!ui) return nullptr;
                const auto window = ui->GetNativeWindow();
                return window ? window->window : nullptr;
              },
          // "Every SDK setting": the SDK's own "settings" overlay (its F4,
          // ui.bind.settings), shown and hidden by name; posted, since the
          // dialog asks while the dialogs draw and showing one adds a dialog
          .open_all_settings =
              [ui, &d] {
                if (!ui) return;
                d.all_settings.Asked();
                ui->PostTask([ui] { ui->ShowOverlay(kSdkSettingsOverlay, true); });
              },
          .close_all_settings =
              [ui, &d] {
                if (!ui) return;
                d.all_settings.Closed();
                ui->PostTask([ui] { ui->ShowOverlay(kSdkSettingsOverlay, false); });
              },
          // v0.11 tells only whether any of the SDK's overlays shows
          // (overlay_watch.h)
          .all_settings_open = [ui, &d] { return ui && d.all_settings.Open(ui->IsAnyOverlayVisible()); },
          .open_instrument_lab = [ui] { if (ui) ui->PostTask([] { binds::Press("bind_instrument_lab"); }); },
          .quit = [&d] { if (d.host.quit) d.host.quit(); },
          .pc_menu_requested = [] { return band3::overshell::PcMenuRequested(); },
          .signin_requested = [] { return band3::profile_xam::TakeSigninRequest(); },
          .signin_closed = [] { band3::profile_xam::SigninClosed(); },
          .immediate_drawer = [] { return band3::ui::TextureDrawer(); },
          .notices = [] { return TakeNotices(); },
          .banner_icon = [](std::string_view) -> rex::ui::ImmediateTexture* { return nullptr; },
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
                  .liveless_port = [] { return band3::settings::Startup().liveless_port; },
              },
      });
  // Escape: band3's pause menu (resume, settings, the Instrument Lab, quit)
  binds::Register("bind_pause_menu", [&d] {
    if (d.ingame_settings && !d.hidden) d.ingame_settings->TogglePause();
  });
  // F9: the native view, its pictures as D's textures
  d.native_view = std::make_unique<band3::render::NativeViewDialog>(
      nullptr, [] { return band3::ui::TextureDrawer(); });
  binds::Register("bind_native_view", [&d] {
    if (d.native_view && !d.hidden) d.native_view->Toggle();
  });
  // F8: the picture, not the renderer setting (renderer_switch.h)
  binds::Register("bind_renderer", [] { band3::render::PressRendererSwitch(); });
}

InGameUI::~InGameUI() {
  for (const char* bind : {"bind_pause_menu", "bind_instrument_lab", "bind_liveless_rooms",
                           "bind_music_video_earlier", "bind_music_video_later", "bind_native_view",
                           "bind_renderer"}) {
    binds::Unregister(bind);
  }
}

void InGameUI::SetHidden(bool hidden) {
  dialogs_->hidden = hidden;
  if (dialogs_->fps_counter) dialogs_->fps_counter->set_hidden(hidden);
  if (dialogs_->song_pick_qr) dialogs_->song_pick_qr->set_hidden(hidden);
}

}  // namespace band3
