#include "ingame_ui.h"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include <rex/logging/logger.h>
#include <rex/platform/native_window.h>
#include <rex/string/text.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/ui_system.h>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
// this file's own, static: achievements' pictures, which are PNGs
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#include "ThirdParty/stb/stb_image.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include "config.h"
#include "notices.h"
#include "paths.h"
#include "resource_stats.h"
#include "settings.h"
#include "Content/drop_runner.h"
#include "Game/overshell_pc_menu.h"
#include "Hooks/achievement_hooks.h"
#include "Hooks/frame_pacing.h"
#include "Hooks/keyboard_xam.h"
#include "Hooks/profile_xam.h"
#include "Input/instrument_lab.h"
#include "Input/menu_shortcut_dialog.h"
#include "Input/mouse_cursor_dialog.h"
#include "Input/touch_driver.h"
#include "Input/touch_overlay.h"
#include "Launcher/binds.h"
#include "Launcher/ingame_settings_dialog.h"
#include "Launcher/launcher_cvars.h"
#include "Launcher/launcher_style.h"
#include "Launcher/ui/fps_counter.h"
#include "Launcher/ui/sdk_theme.h"
#include "Launcher/ui/theme.h"
#include "Net/discord.h"
#include "Net/lan_play.h"
#include "Net/liveless_join.h"
#include "Net/liveless_rooms.h"
#include "Net/online_hooks.h"
#include "Net/song_pick_qr.h"
#include "Hooks/blitz_hud.h"
#include "Party/party_screen_dialog.h"
#include "Hooks/head_to_head_gauge_dialog.h"
#include "Video/visualizer.h"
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
    if (hidden_) return;
    // under the SDK's emulated GPU, the native picture while it's the shown
    // one (renderer both, F8): on the background draw list, under every dialog
    band3::render::DrawNativeOverlayPicture(io);
    if (!REXCVAR_GET(debug_overlay)) return;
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

constexpr std::string_view kAchievementIcon = "achievement:";

// src/notices.h's notes, as the in-game banners show them: an achievement's
// with its picture, and its name and description where the notice names it
// by number alone (the harness's `banner achievement <id>`)
std::vector<band3::launcher::ui::Banner> TakeNotices() {
  std::vector<band3::launcher::ui::Banner> banners;
  for (band3::notices::Notice& n : band3::notices::Take()) {
    band3::launcher::ui::Banner& b = banners.emplace_back(band3::launcher::ui::Banner{
        .key = std::move(n.key), .title = std::move(n.title), .line = std::move(n.line), .error = n.error,
        .highlight = n.highlight, .detail = std::move(n.detail), .end = n.end});
    if (!n.achievement) continue;
    b.icon = std::format("{}{}", kAchievementIcon, *n.achievement);
    if (b.line.empty()) {
      const auto text = band3::achievements::Find(*n.achievement);
      b.line = text && !text->label.empty() ? text->label : std::format("Achievement {}", *n.achievement);
      if (text && b.detail.empty()) b.detail = text->description;
    }
  }
  return banners;
}

// an achievement's picture, its PNG decoded to RGBA; nullopt if it won't read
struct Rgba {
  int width = 0, height = 0;
  std::vector<uint8_t> pixels;
};
std::optional<Rgba> ReadPng(const std::vector<uint8_t>& bytes) {
  Rgba out;
  int channels = 0;
  stbi_uc* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), int(bytes.size()),
                                        &out.width, &out.height, &channels, 4);
  if (!data) return std::nullopt;
  out.pixels.assign(data, data + size_t(out.width) * size_t(out.height) * 4);
  stbi_image_free(data);
  return out;
}

}  // namespace

struct InGameUI::Dialogs {
  Host host;
  std::unique_ptr<FpsCounterDialog> fps_counter;
  std::unique_ptr<band3::song_pick_qr::SongPickQrDialog> song_pick_qr;
  // the party queue on the game's screen (party_screen_dialog.h)
  std::unique_ptr<band3::party_queue::PartyScreenDialog> party_screen;
  // Head to Head's gauge between the highways (head_to_head_gauge_dialog.h)
  std::unique_ptr<band3::head_to_head::gauge::GaugeDialog> head_to_head_gauge;
  // Blitz's parts and multipliers, beside the highway (blitz_hud.h)
  std::unique_ptr<band3::blitz::HudDialog> blitz_hud;
  std::unique_ptr<band3::input::InstrumentLabDialog> instrument_lab;
  std::unique_ptr<band3::input::MenuShortcutDialog> menu_shortcut;
  // hides the mouse pointer (mouse_cursor), see src/Input/mouse_cursor_dialog.h
  std::unique_ptr<band3::input::MouseCursorDialog> mouse_cursor;
  // the touch screen's lanes and buttons (touch_controls)
  std::unique_ptr<band3::input::TouchOverlayDialog> touch_overlay;
  std::unique_ptr<band3::launcher::InGameSettingsDialog> ingame_settings;
  std::unique_ptr<band3::render::NativeViewDialog> native_view;
  bool hidden = false;
  // achievements' pictures for their banners, loaded on first use (null: none
  // to be had); UI thread
  std::map<uint32_t, std::unique_ptr<rex::ui::ImmediateTexture>> achievement_icons;

  rex::ui::ImmediateTexture* AchievementIcon(std::string_view key) {
    if (!key.starts_with(kAchievementIcon)) return nullptr;
    uint32_t id = 0;
    const std::string_view digits = key.substr(kAchievementIcon.size());
    if (std::from_chars(digits.data(), digits.data() + digits.size(), id).ec != std::errc()) return nullptr;
    if (auto it = achievement_icons.find(id); it != achievement_icons.end()) return it->second.get();
    // no drawer yet: asked again next frame
    rex::ui::ImmediateDrawer* drawer = band3::ui::TextureDrawer();
    if (!drawer) return nullptr;
    std::unique_ptr<rex::ui::ImmediateTexture>& icon = achievement_icons[id];
    const auto png = band3::achievements::IconPng(id);
    if (!png) return nullptr;
    if (const auto image = ReadPng(*png)) {
      icon = drawer->CreateTexture(uint32_t(image->width), uint32_t(image->height),
                                   rex::ui::ImmediateTextureFilter::kLinear, false, image->pixels.data());
    } else {
      REXLOG_WARN("Achievements: can't read achievement {}'s picture", id);
    }
    return icon.get();
  }
};

InGameUI::InGameUI(Host host) : dialogs_(std::make_unique<Dialogs>()) {
  Dialogs& d = *dialogs_;
  d.host = std::move(host);
  rex::ui::IUISystem* ui = d.host.ui;
  // the SDK's own boxes and windows, in the theme's colours
  if (ui) {
    band3::launcher::ui::SetLook(band3::launcher::ui::LookFromSetting(REXCVAR_GET(launcher_style)));
    band3::launcher::ui::ApplySdkTheme(ui->GetStyle(), ui->GetImGuiStyle());
  }
  d.fps_counter = std::make_unique<FpsCounterDialog>();
  d.song_pick_qr = std::make_unique<band3::song_pick_qr::SongPickQrDialog>(
      nullptr, [] { return band3::ui::TextureDrawer(); });
  // after it: its board covers that code
  d.party_screen = std::make_unique<band3::party_queue::PartyScreenDialog>(nullptr);
  // [ and ]: the playing music video earlier (when the singer's lips come
  // after the sound) or later, 50 ms a press, saved to its .ini; the
  // in-game banners say so (InGameHost::notices)
  binds::Register("bind_music_video_earlier", [] { band3::video::NudgeMusicVideo(0.05); });
  binds::Register("bind_music_video_later", [] { band3::video::NudgeMusicVideo(-0.05); });
  binds::Register("bind_visualizer_style", [] { band3::visualizer::StepStyle(); });
  binds::Register("bind_visualizer_preset", [] { band3::visualizer::StepPreset(); });
  d.instrument_lab = std::make_unique<band3::input::InstrumentLabDialog>(
      nullptr, [&d]() -> const band3::launcher::ui::Skin& { return d.ingame_settings->ReadySkin(); });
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
  // hidden: the launcher is up
  d.mouse_cursor = std::make_unique<band3::input::MouseCursorDialog>([&d] { return d.hidden; });
  d.touch_overlay = std::make_unique<band3::input::TouchOverlayDialog>();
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
          .open_instrument_lab = [ui] { if (ui) ui->PostTask([] { binds::Press("bind_instrument_lab"); }); },
          .quit = [&d] { if (d.host.quit) d.host.quit(); },
          .pc_menu_requested = [] { return band3::overshell::PcMenuRequested(); },
          .signin_requested = [] { return band3::profile_xam::TakeSigninRequest(); },
          .signin_closed = [] { band3::profile_xam::SigninClosed(); },
          .signin_playing = [](int pad) { return band3::profile_xam::PlayingAtSignin(pad); },
          .text_requested = []() -> std::optional<band3::launcher::ui::TextEntry> {
            auto request = band3::keyboard_xam::TakeRequest();
            if (!request) return std::nullopt;
            return band3::launcher::ui::TextEntry{.title = std::move(request->title),
                                                  .description = std::move(request->description),
                                                  .text = std::move(request->text),
                                                  .selected = request->selected,
                                                  .max_length = request->max_length};
          },
          .text_entered = [](const std::optional<std::string>& text) { band3::keyboard_xam::Finish(text); },
          .immediate_drawer = [] { return band3::ui::TextureDrawer(); },
          .notices = [] { return TakeNotices(); },
          // the launcher shows it itself while it's up
          .drop_question = [&d] {
            return d.hidden ? std::optional<band3::content::drop::Question>() : band3::content::drop::Pending();
          },
          .banner_icon = [&d](std::string_view key) { return d.AchievementIcon(key); },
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
  band3::keyboard_xam::SetShown(true);
  // under band3's pause menu, its settings (the SDK's page among them) and
  // the Rooms menu too
  d.head_to_head_gauge = std::make_unique<band3::head_to_head::gauge::GaugeDialog>(
      nullptr, [] { return band3::ui::TextureDrawer(); },
      [&d] { return d.ingame_settings && d.ingame_settings->Showing(); });
  d.blitz_hud = std::make_unique<band3::blitz::HudDialog>(
      nullptr, [&d] { return d.ingame_settings && d.ingame_settings->Showing(); },
      [&d]() -> const band3::launcher::ui::Skin& { return d.ingame_settings->ReadySkin(); });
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
  // a text the game waits for won't come
  band3::keyboard_xam::SetShown(false);
  for (const char* bind : {"bind_pause_menu", "bind_instrument_lab", "bind_liveless_rooms",
                           "bind_music_video_earlier", "bind_music_video_later", "bind_visualizer_style",
                           "bind_visualizer_preset", "bind_native_view",
                           "bind_renderer"}) {
    binds::Unregister(bind);
  }
}

void InGameUI::SetHidden(bool hidden) {
  dialogs_->hidden = hidden;
  if (dialogs_->fps_counter) dialogs_->fps_counter->set_hidden(hidden);
  if (dialogs_->song_pick_qr) dialogs_->song_pick_qr->set_hidden(hidden);
  if (dialogs_->party_screen) dialogs_->party_screen->set_hidden(hidden);
  if (dialogs_->head_to_head_gauge) dialogs_->head_to_head_gauge->set_hidden(hidden);
  if (dialogs_->blitz_hud) dialogs_->blitz_hud->set_hidden(hidden);
  band3::input::touch::SetHidden(hidden);
}

}  // namespace band3
