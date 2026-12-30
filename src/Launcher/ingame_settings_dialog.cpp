#include "ingame_settings_dialog.h"
#include <SDL3/SDL_misc.h>
#include <imgui.h>
#include <imgui_internal.h>
#include "src/sdk_compat/filesystem.h"
#include <rex/input/input_system.h>
#include <rex/logging/logger.h>
#include <algorithm>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include "src/Content/live_content.h"
#include "src/Content/profiles.h"
#include "src/Game/party_mode.h"
#include "src/Hooks/calibration.h"
#include "src/Hooks/song_pause.h"
#include "src/Input/input_lock.h"
#include "src/Input/input_system.h"
#include "src/Input/xinput_state.h"
#include "src/Net/http_server.h"
#include "src/Render/native_view.h"
#include "src/paths.h"
#include "src/settings.h"
#include "bug_report_host.h"
#include "config_file.h"
#include "launcher_style.h"
#include "ui/keyboard_actions.h"
#include "ui/online_overlay.h"
#include "ui/screen_kit.h"
#include "ui/widgets.h"

namespace band3::launcher {

InGameSettingsDialog::InGameSettingsDialog(rex::ui::ImGuiDrawer* imgui_drawer, InGameHost host)
    : rex::ui::ImGuiDialog(imgui_drawer),
      host_(std::move(host)),
      calibrations_([this] { return host_.user_data_root ? host_.user_data_root() : std::filesystem::path(); }) {
    skin_ = std::make_unique<ui::Skin>(host_.immediate_drawer);
    pause_ = std::make_unique<ui::PauseScreen>(
        *skin_, ui::PauseHost{
                    .resume = [this] { Resume(); },
                    .settings = [this] { OpenSettings(); },
                    .profiles =
                        [this] {
                            profiles_from_game_ = false;
                            profiles_->ShowPlayers();
                            SetView(View::kProfiles);
                            REXLOG_INFO("Profiles: opened from the pause menu");
                        },
                    .calibration =
                        [this] {
                            calibration_->Show();
                            SetView(View::kCalibration);
                            REXLOG_INFO("Calibration: opened from the pause menu");
                        },
                    .instrument_lab =
                        [this] {
                            // the lab shows what the game reads, which it reads
                            // nothing of while the menu has the controllers: the
                            // menu closes, and a song stays paused for its own
                            // pause menu to resume
                            band3::song_pause::Forget();
                            SetView(View::kClosed);
                            REXLOG_INFO("Pause menu: closed for the Instrument Lab");
                            if (host_.open_instrument_lab) host_.open_instrument_lab();
                        },
                    // Rooms' menu is LAN Play's too: it's there for either
                    .rooms_on =
                        [this] {
                            const OnlineHost& online = host_.online;
                            return (online.rooms_on && online.rooms_on()) || (online.lan_on && online.lan_on());
                        },
                    // LAN Play alone: its games, as the overshell's LAN Play did
                    .lan_only =
                        [this] {
                            const OnlineHost& online = host_.online;
                            return !(online.rooms_on && online.rooms_on()) && online.lan_on && online.lan_on();
                        },
                    .rooms =
                        [this] {
                            const OnlineHost& online = host_.online;
                            if (!(online.rooms_on && online.rooms_on())) {
                                OpenLanPlay(ui::OnlineClock::now(), true);
                            } else {
                                OpenRooms(true);
                            }
                        },
                    // the web page on this PC, at its RhythmVerse tab while that's on
                    .web_page_label =
                        []() -> std::string {
                            if (!http::ListeningOn()) return {};
                            return REXCVAR_GET(http_rhythmverse) ? "RhythmVerse" : "Song Browser";
                        },
                    .open_web_page =
                        [] {
                            const auto listening = http::ListeningOn();
                            if (!listening) return;
                            // listening on every address: this PC's is one
                            const std::string host =
                                listening->address == "0.0.0.0" ? "127.0.0.1" : listening->address;
                            const std::string url = "http://" + host + ":" + std::to_string(listening->port) +
                                                    (REXCVAR_GET(http_rhythmverse) ? "/#rv" : "/#library");
                            REXLOG_INFO("Pause menu: opening {}", url);
                            SDL_OpenURL(url.c_str());
                        },
                    .report_bug =
                        [this] {
                            report_->Show();
                            SetView(View::kReport);
                            REXLOG_INFO("Report a Bug: opened from the pause menu");
                        },
                    .quit =
                        [this] {
                            REXLOG_INFO("Pause menu: quitting");
                            if (host_.quit) host_.quit();
                        },
                    .in_song = [] { return render::InSong(); },
                    .unsaved_settings = [this] { return model_ && model_->HasUnsavedChanges(); },
                });
    profiles_ = std::make_unique<ui::ProfilesScreen>(
        *skin_, ui::ProfilesHost{
                    .store = [] { return profiles::Live().Snapshot(); },
                    .on_pad = [](int pad) { return profiles::Live().OnPad(pad); },
                    .sign_in =
                        [](int pad, uint64_t xuid) {
                            std::string error = profiles::Live().SignIn(pad, xuid);
                            if (error.empty()) {
                                const auto on = profiles::Live().OnPad(pad);
                                REXLOG_INFO("profiles: player {} signed in as {}", pad + 1, on ? on->name : "?");
                            } else {
                                REXLOG_INFO("profiles: player {} can't sign in: {}", pad + 1, error);
                            }
                            return error;
                        },
                    .move =
                        [](int pad, uint64_t xuid) {
                            const int from = profiles::Live().PadOf(xuid);
                            std::string error = profiles::Live().Move(pad, xuid);
                            if (error.empty()) {
                                const auto on = profiles::Live().OnPad(pad);
                                REXLOG_INFO("profiles: {} moved from player {} to player {}", on ? on->name : "?",
                                            from + 1, pad + 1);
                            } else {
                                REXLOG_INFO("profiles: player {} can't take that profile: {}", pad + 1, error);
                            }
                            return error;
                        },
                    .playing = [this](int pad) { return host_.signin_playing && host_.signin_playing(pad); },
                    .sign_out =
                        [](int pad) {
                            std::string error = profiles::Live().SignOut(pad);
                            if (error.empty()) REXLOG_INFO("profiles: player {} signed out", pad + 1);
                            return error;
                        },
                    .create =
                        [](const std::string& name, uint64_t* xuid) {
                            std::string error = profiles::Live().Create(name, xuid);
                            if (error.empty()) REXLOG_INFO("profiles: made {} ({})", name, profiles::XuidText(*xuid));
                            return error;
                        },
                    .in_song = [] { return render::InSong(); },
                    .closed =
                        [this](bool changed) {
                            REXLOG_INFO("Profiles: closed{}", changed ? ", a sign-in changed" : "");
                            if (profiles_from_game_) {
                                if (host_.signin_closed) host_.signin_closed();
                                SetView(View::kClosed);
                            } else {
                                SetView(View::kPause);
                                pause_->Show();
                            }
                        },
                });
    calibration_ = std::make_unique<ui::CalibrationScreen>(
        *skin_, ui::CalibrationHost{
                    .game = [] { return calibration::Status(); },
                    .setup = [this] { return calibrations_.Now(); },
                    .presets = [this]() -> const calibration::Store& { return calibrations_.Presets(); },
                    .save = [this](calibration::Store next) { return calibrations_.Save(std::move(next)); },
                    .use =
                        [](const calibration::Preset& preset) {
                            REXLOG_INFO("Calibration: '{}' picked", preset.name);
                            calibration::Request(preset.name, preset.lag);
                        },
                    .cancel = [] { calibration::Cancel(); },
                    .renamed =
                        [](const std::string& from, const std::string& to) { calibration::RenameRequest(from, to); },
                    .back =
                        [this] {
                            SetView(View::kPause);
                            pause_->Show();
                        },
                });
    report_ = std::make_unique<ui::ReportScreen>(*skin_, MakeReportHost(bug_report::Opened::kInGame, "pause menu",
                                                                        [this] {
                                                                            SetView(View::kPause);
                                                                            pause_->Show();
                                                                        },
                                                                        [] { return std::string("Back"); }));
    rooms_ = std::make_unique<ui::RoomsScreen>(
        *skin_, ui::RoomsHost{
                    .status = [this] {
                        return host_.online.rooms_status ? host_.online.rooms_status() : rooms::Status{};
                    },
                    .liveless_port = [this] {
                        return host_.online.liveless_port ? host_.online.liveless_port() : 9103;
                    },
                    .join =
                        [this](const std::string& code) {
                            const std::string error =
                                host_.online.rooms_join ? host_.online.rooms_join(code) : "Rooms isn't running";
                            REXLOG_INFO("Rooms menu: joining {}{}", code, error.empty() ? "" : ": " + error);
                            rooms_banners_.Asked(code, error, banners_, ui::OnlineClock::now());
                            // the banner takes over; the game is where the join goes
                            if (rooms_from_pause_) {
                                Resume();
                            } else {
                                CloseRooms();
                            }
                        },
                    .reconnect = [this] {
                        return host_.online.rooms_reconnect ? host_.online.rooms_reconnect() : std::string();
                    },
                    .check_port = [this] {
                        return host_.online.rooms_check_port ? host_.online.rooms_check_port() : std::string();
                    },
                    .rooms_on = [this] { return host_.online.rooms_on && host_.online.rooms_on(); },
                    .lan_on = [this] { return host_.online.lan_on && host_.online.lan_on(); },
                    .lan_status = [this] {
                        return host_.online.lan_status ? host_.online.lan_status() : lan::Status{};
                    },
                    .lan_join =
                        [this](uint64_t session, const std::string& name) {
                            const std::string error =
                                host_.online.lan_join ? host_.online.lan_join(session) : "LAN Play isn't running";
                            REXLOG_INFO("Rooms menu: joining {} on the LAN{}", name,
                                        error.empty() ? "" : ": " + error);
                            lan_banners_.Asked(name, error,
                                               host_.online.join_wait ? host_.online.join_wait() : ui::JoinWait{},
                                               banners_, ui::OnlineClock::now());
                            // as a code's join: the banner takes over, the game is where it goes
                            if (rooms_from_pause_) {
                                Resume();
                            } else {
                                CloseRooms();
                            }
                        },
                    .go_online = [this] { return TakeOnlineForLan(ui::OnlineClock::now()); },
                    .back = [this] { CloseRooms(); },
                });
    text_entry_ = std::make_unique<ui::TextEntryScreen>(
        *skin_, [this](const std::optional<std::string>& text) {
            if (host_.text_entered) host_.text_entered(text);
            SetView(View::kClosed);
        });
}

// Not the blocker: the input system may be gone by then.
InGameSettingsDialog::~InGameSettingsDialog() = default;

void InGameSettingsDialog::TogglePause() {
    // a join request's box has the input first: the bind is its Decline
    if (request_box_) {
        box_back_requested_ = true;
        return;
    }
    if (drop_box_.Up()) {
        drop_box_.Back();
        return;
    }
    switch (view_) {
    case View::kClosed:
        OpenPause();
        break;
    case View::kPause:
    case View::kSettings:
    case View::kVideos:
    case View::kCharacters:
    case View::kPartyItems:
    case View::kCalibration:
    case View::kRooms:
    case View::kProfiles:
    case View::kReport:
    case View::kTextEntry:
        // the frame decides, so the Escape that closes a prompt doesn't also go back
        back_requested_ = true;
        break;
    }
}

void InGameSettingsDialog::ToggleRooms() {
    // the game waits for the text: that comes first
    if (view_ == View::kTextEntry) return;
    if (view_ == View::kRooms) {
        // closed all the way, a song paused under the pause menu resumed
        if (rooms_from_pause_) {
            Resume();
        } else {
            SetView(View::kClosed);
        }
        return;
    }
    // over a menu, Back goes to the pause menu
    OpenRooms(view_ != View::kClosed);
}

void InGameSettingsDialog::OpenRooms(bool from_pause) {
    if (screen_) screen_->CloseMeters();
    rooms_->Show(view_ == View::kClosed);
    rooms_from_pause_ = from_pause;
    SetView(View::kRooms);
    REXLOG_INFO("Rooms menu: opened");
}

bool InGameSettingsDialog::TakeOnlineForLan(ui::OnlineClock::time_point now) {
    const OnlineHost& online = host_.online;
    // as a join from the list goes online first: the overshell's Play Online,
    // which takes a moment, so the list's top line says it's on its way
    if (!online.game_online || online.game_online() || !online.go_online) return false;
    const std::string error = online.go_online();
    REXLOG_INFO("LAN Play: taking the game online{}", error.empty() ? "" : ": " + error);
    if (error.empty()) return true;
    banners_.Show({.key = "lan", .title = "LAN Play", .line = error, .error = true}, now);
    return false;
}

void InGameSettingsDialog::OpenLanPlay(ui::OnlineClock::time_point now, bool from_pause) {
    const OnlineHost& online = host_.online;
    if (!online.lan_on || !online.lan_on()) return;
    const bool going_online = TakeOnlineForLan(now);
    if (screen_) screen_->CloseMeters();
    rooms_->ShowLan(view_ == View::kClosed, going_online);
    rooms_from_pause_ = from_pause;
    SetView(View::kRooms);
    REXLOG_INFO("Rooms menu: opened on LAN games");
}

void InGameSettingsDialog::CloseRooms() {
    if (rooms_from_pause_) {
        SetView(View::kPause);
        pause_->Show();
    } else {
        SetView(View::kClosed);
    }
    REXLOG_INFO("Rooms menu: closed");
}

void InGameSettingsDialog::PollOnline(ui::OnlineClock::time_point now) {
    const OnlineHost& online = host_.online;
    std::optional<discord_join::Status> discord;
    if (online.discord_status) discord = online.discord_status();
    if (discord) {
        discord_banners_.Update(*discord, banners_, now);
        SyncRequestBox(*discord);
    } else {
        request_box_.reset();
        request_user_.clear();
    }
    // a LAN join's wait and error are its own banners' (asked before its
    // update, which may end it, so Rooms' don't show the error again)
    const bool lan_join = lan_banners_.Active();
    if (online.lan_on && online.lan_on() && online.join_wait) lan_banners_.Update(online.join_wait(), banners_, now);
    if (online.rooms_on && online.rooms_on() && online.rooms_status) {
        rooms_banners_.Update(online.rooms_status(), banners_, now, lan_join);
    }
    // the overshell's Invite Friends, pressed on the game thread
    if (online.rooms_requested && online.rooms_requested() && view_ != View::kRooms) OpenRooms(false);
}

void InGameSettingsDialog::SyncRequestBox(const discord_join::Status& status) {
    const auto waiting = [&](const std::string& user) {
        return std::any_of(status.requests.begin(), status.requests.end(),
                           [&](const discord_join::Request& r) { return r.user_id == user; });
    };
    // an answer the worker has taken (or a request run out) no longer hides
    // that friend's next request
    if (!answered_user_.empty() && !waiting(answered_user_)) answered_user_.clear();
    const discord_join::Request* request = nullptr;
    // one at a time: none while an accept is going online
    if (status.accepting_user.empty()) {
        for (const discord_join::Request& r : status.requests) {
            if (r.user_id != answered_user_) {
                request = &r;
                break;
            }
        }
    }
    if (!request) {
        request_box_.reset();
        request_user_.clear();
        return;
    }
    const auto left = std::chrono::duration_cast<std::chrono::seconds>(
        discord_join::kRequestLifetime - (discord_join::Clock::now() - request->received));
    const std::string countdown = "Accepting takes your game online. " +
                                  std::to_string(std::max<long long>(left.count(), 0)) + " s to answer.";
    if (request->user_id != request_user_ || !request_box_) {
        const std::string user = request->user_id;
        request_user_ = user;
        request_box_ = ui::Box{.title = "Join Request",
                               .lines = {request->name + " wants to join your band.", countdown},
                               .options = {"Accept", "Decline"},
                               .selected = 0,
                               .cancel = 1,
                               .chosen = [this, user](int choice) {
                                   answered_user_ = user;
                                   if (!host_.online.discord_answer) return;
                                   const std::string error = host_.online.discord_answer(user, choice == 0);
                                   if (!error.empty()) REXLOG_INFO("Join request: {}", error);
                               }};
        box_pads_ = ui::PadActions{};
        box_frame_ = ImGui::GetFrameCount();
        box_back_requested_ = false;
        REXLOG_INFO("Join request: {} asks to join", request->name);
        return;
    }
    request_box_->lines[1] = countdown;
}

bool InGameSettingsDialog::RequestBoxInput(std::span<const NavPad> pads) {
    std::vector<ui::Action> actions = box_pads_.Step(pads, ui::NowSeconds());
    if (!actions.empty()) box_keyboard_hints_ = false;
    // the frame it showed in: that frame's keys were for what was under it
    const bool first = ImGui::GetFrameCount() <= box_frame_ + 1;
    if (!first) {
        const std::vector<ui::Action> keys = ui::KeyboardActions();
        if (!keys.empty()) box_keyboard_hints_ = true;
        actions.insert(actions.end(), keys.begin(), keys.end());
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) actions.push_back(ui::Action::kBack);
    }
    // the bind, when it isn't Escape (which the keys above read)
    if (std::exchange(box_back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        actions.push_back(ui::Action::kBack);
    }
    for (const ui::Action action : actions) {
        if (!request_box_) break;
        if (const auto picked = ui::StepBox(*request_box_, action)) {
            const auto chosen = std::move(request_box_->chosen);
            request_box_.reset();
            if (chosen) chosen(*picked);
        }
    }
    return !first && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
}

void InGameSettingsDialog::DrawRequestBox(ImGuiIO& io, bool clicked) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin("band3##join_request", nullptr, flags)) {
        // over whatever screen drew this frame
        ImGui::BringWindowToDisplayFront(ImGui::FindWindowByName("band3##join_request"));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const int option = ui::DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *request_box_, *skin_);
        const ui::HelpItem help[] = {{ui::HelpButton::kA, "Select"}, {ui::HelpButton::kB, "Decline"}};
        const int hovered = ui::DrawHelpBar(dl, ImVec2(0, ui::PageFor(io).At(0, 664).y), io.DisplaySize, help,
                                            box_keyboard_hints_, false, *skin_);
        const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
        if (option >= 0 && moved) request_box_->selected = option;
        std::optional<ui::Action> action;
        if (option >= 0 && clicked) {
            request_box_->selected = option;
            action = ui::Action::kSelect;
        } else if (hovered >= 0 && clicked) {
            action = hovered == 0 ? ui::Action::kSelect : ui::Action::kBack;
        }
        if (action) {
            if (const auto picked = ui::StepBox(*request_box_, *action)) {
                const auto chosen = std::move(request_box_->chosen);
                request_box_.reset();
                if (chosen) chosen(*picked);
            }
        }
    }
    ImGui::End();
}

void InGameSettingsDialog::DrawBanners(ImGuiIO& io, std::span<const ui::Banner> banners) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_NoFocusOnAppearing;
    if (ImGui::Begin("band3##banners", nullptr, flags)) {
        ImGui::BringWindowToDisplayFront(ImGui::FindWindowByName("band3##banners"));
        ui::DrawBanners(ImGui::GetWindowDrawList(), io, banners, *skin_, host_.banner_icon);
    }
    ImGui::End();
}

void InGameSettingsDialog::SetView(View view) {
    view_ = view;
    // for Home Assistant's Resume, which leaves this menu's pause to it
    band3::song_pause::SetMenuOpen(view != View::kClosed);
    view_frame_ = ImGui::GetFrameCount();
    appearing_ = view != View::kClosed;
    back_requested_ = false;
}

void InGameSettingsDialog::OpenPause() {
    band3::song_pause::Pause();
    SetView(View::kPause);
    pause_->Show(true);
    REXLOG_INFO("Pause menu: opened");
}

void InGameSettingsDialog::Resume() {
    if (screen_) screen_->CloseMeters();
    band3::song_pause::Resume();
    SetView(View::kClosed);
    REXLOG_INFO("Pause menu: closed");
}

void InGameSettingsDialog::OpenSettings() {
    // back where they were left, as the session goes on
    EnsureModel();
    screen_->Show();
    SetView(View::kSettings);
    REXLOG_INFO("Settings: opened");
}

void InGameSettingsDialog::EnsureModel() {
    if (model_) return;
    const std::vector<RegistryCvar> registry = ReadRegistry();
    generated_ = std::make_unique<GeneratedRows>(registry, SettingTable());
    table_ = JoinTables(SettingTable(), generated_->Rows());
    config_path_ = host_.config_path ? host_.config_path() : std::filesystem::path();
    model_.emplace(table_,
                   ReadEnvironment(table_, host_.path_defaults ? host_.path_defaults() : PathDefaults{},
                                   host_.anchor ? host_.anchor() : std::filesystem::path(),
                                   Where::kInGame, config_path_),
                   store_);
    screen_ = std::make_unique<ui::SettingsScreen>(
        *model_, *skin_,
        ui::SettingsScreenHost{
            .where = Where::kInGame,
            .config_path = [this] { return config_path_; },
            .game_data_root = host_.game_data_root,
            .user_data_root = host_.user_data_root,
            .native_window = host_.native_window,
            .save = [this] { return Save(); },
            .left =
                [this] {
                    SetView(View::kPause);
                    pause_->Show();
                },
            .play = [this] { Resume(); },
            .videos_list =
                [this] {
                    videos_->Show();
                    SetView(View::kVideos);
                },
            .characters_list =
                [this] {
                    characters_->Show();
                    SetView(View::kCharacters);
                },
            .party_items =
                [this] {
                    party_items_->Show();
                    SetView(View::kPartyItems);
                },
            .restart = host_.restart,
            .on_songs_added =
                [](std::vector<std::filesystem::path> files) {
                    std::thread([files = std::move(files)] {
                        band3::content::AddLivePackages(files);
                    }).detach();
                },
        });
    videos_ = std::make_unique<ui::VideosScreen>(
        *skin_, ui::VideosHost{
                    .folders =
                        [this] {
                            std::vector<std::string> entries = paths::SplitList(model_->Value("music_videos_folder"));
                            if (entries.empty()) entries.push_back("videos");
                            std::vector<std::filesystem::path> folders;
                            for (const auto& entry : entries) {
                                folders.push_back(paths::Resolve(entry, model_->Env().anchor));
                            }
                            return folders;
                        },
                    .settings =
                        [this] {
                            screen_->Open(Category::kVideos);
                            screen_->Show();
                            SetView(View::kSettings);
                        },
                    .back =
                        [this] {
                            screen_->Show();
                            SetView(View::kSettings);
                        },
                });
    characters_ = std::make_unique<ui::CharactersScreen>(
        *skin_, ui::CharactersHost{
                    .hidden = [this] { return model_->Value("hidden_characters"); },
                    .set_hidden =
                        [this](const std::string& list) {
                            if (model_->Set("hidden_characters", list)) Save();
                        },
                    .favorites = [this] { return model_->Value("favorite_characters"); },
                    .set_favorites =
                        [this](const std::string& list) {
                            if (model_->Set("favorite_characters", list)) Save();
                        },
                    .game_data_root = host_.game_data_root,
                    .back =
                        [this] {
                            screen_->Show();
                            SetView(View::kSettings);
                        },
                });
    party_items_ = std::make_unique<ui::PartyItemsScreen>(
        *skin_, ui::PartyItemsHost{
                    .on = [this] { return AsBool(model_->Value("party_mode")); },
                    .set_on =
                        [this](bool on) {
                            if (model_->Set("party_mode", on ? "true" : "false")) Save();
                        },
                    .list = [this] { return model_->Value("party_hidden_items"); },
                    .set_list =
                        [this](const std::string& list) {
                            if (model_->Set("party_hidden_items", list)) Save();
                        },
                    .back =
                        [this] {
                            screen_->Show();
                            SetView(View::kSettings);
                        },
                });
    if (const auto problem = ConfigFileProblem(config_path_)) {
        screen_->ShowBox(ui::Box{.title = "band3.toml couldn't be read",
                                 .lines = {*problem,
                                           "Saving replaces it, and the old file is kept as "
                                           "band3.toml.bak."},
                                 .options = {"OK"},
                                 .cancel = 0});
    }
    REXLOG_INFO("Settings: {} rows, {} of them from the registry", table_.size(),
                generated_->Rows().size());
}

void InGameSettingsDialog::HoldInput(ImGuiIO& io, bool hold) {
    if (hold == input_held_) return;
    rex::input::InputSystem* system = input::GameInputSystem();
    if (hold) {
        // the game reads a neutral pad while any blocker is held; buttons
        // still held when the last goes stay masked until let go (the SDK)
        if (system) {
            input::AddGameInputBlocker(*system);
            blocker_taken_ = true;
        }
        caps_ = {};
        next_caps_ = {};
        input_held_ = true;
        return;
    }
    if (blocker_taken_ && system) input::RemoveGameInputBlocker(*system);
    blocker_taken_ = false;
    input_held_ = false;
}

InGameSettingsDialog::PadReading InGameSettingsDialog::ReadPads() {
    PadReading out;
    rex::input::InputSystem* system = input::GameInputSystem();
    if (!system) return out;
    // the UI thread doesn't wait for the game's threads: a frame the game has
    // the lock reads nothing, which navigation skips as no reading (not as
    // nothing held, or a button still down would be pressed again)
    std::unique_lock<std::recursive_mutex> lock(input::InputLock(), std::try_to_lock);
    if (!lock.owns_lock()) return out;
    using rex::X_RESULT;  // X_ERROR_SUCCESS names it unqualified
    const auto now = std::chrono::steady_clock::now();
    if (now >= next_caps_) {
        next_caps_ = now + std::chrono::seconds(2);
        // the keyboard navigates by itself, so a player only it plays
        // doesn't (it reads as a controller too)
        std::array<bool, 4> navigates{};
        for (const input::InputDevice& device : input::PlayerDevices()) {
            if (device.player >= 1 && device.player <= 4 && DrivesNavigation(device.kind)) {
                navigates[static_cast<size_t>(device.player - 1)] = true;
            }
        }
        for (uint32_t user = 0; user < caps_.size(); user++) {
            caps_[user].reset();
            if (!navigates[user]) continue;
            rex::input::X_INPUT_CAPABILITIES caps{};
            if (system->GetCapabilities(user, 0, &caps) == X_ERROR_SUCCESS) {
                caps_[user] = input::LoadCaps(caps);
            }
        }
    }
    for (uint32_t user = 0; user < caps_.size(); user++) {
        if (!caps_[user]) continue;
        rex::input::X_INPUT_STATE state{};
        if (system->GetStateForUI(user, &state) != X_ERROR_SUCCESS) continue;
        const input::Gamepad360 pad = input::LoadGamepad(state.gamepad);
        out.nav.push_back(NavFromReading(*caps_[user], pad));
        out.users.push_back(int(user));
        if (!input::IsRb3InstrumentSubtype(caps_[user]->sub_type)) out.chord_buttons |= pad.buttons;
    }
    return out;
}

const ui::Skin& InGameSettingsDialog::ReadySkin() {
    skin_->Load(host_.game_data_root ? host_.game_data_root() : std::filesystem::path());
    skin_->Poll();
    return *skin_;
}

void InGameSettingsDialog::OnDraw(ImGuiIO& io) {
    const ui::OnlineClock::time_point now = ui::OnlineClock::now();
    PollOnline(now);
    calibrations_.Poll();
    if (host_.notices) {
        for (ui::Banner& notice : host_.notices()) banners_.Show(std::move(notice), now);
    }
    // the overshell's PC Menu: the pause menu, unless something of band3's is
    // open already (the request's taken either way)
    const bool pc_menu = host_.pc_menu_requested && host_.pc_menu_requested();
    if (host_.drop_question) drop_box_.Sync(host_.drop_question());
    const bool asking = request_box_ || drop_box_.Up();
    if (pc_menu && view_ == View::kClosed && !asking) OpenPause();
    // the game's Sign In: band3's sign-in screen, once nothing else of band3's is open
    if (view_ == View::kClosed && !asking && host_.signin_requested && host_.signin_requested()) {
        profiles_from_game_ = true;
        profiles_->ShowSignIn();
        SetView(View::kProfiles);
        REXLOG_INFO("Profiles: sign-in screen opened");
    }
    // a name the game asks for, likewise
    if (view_ == View::kClosed && !asking && host_.text_requested) {
        if (auto entry = host_.text_requested()) {
            text_entry_->Show(std::move(*entry));
            SetView(View::kTextEntry);
        }
    }
    const bool box = request_box_.has_value();
    HoldInput(io, view_ != View::kClosed || asking);
    const std::vector<ui::Banner> banners = banners_.Showing(now);
    if (view_ == View::kClosed && !asking && banners.empty()) return;

    ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiStyle sdk_style = style;
    SetScale(ScaleFor(io.DisplaySize));
    ApplyStyle(style, Scale());
    {
        FontScope font(kBodySize);
        PadReading pads = input_held_ ? ReadPads() : PadReading{};
        ReadySkin();
        ui::SetLook(ui::LookFromSetting(REXCVAR_GET(launcher_style)));
        // a join request's box takes the input before the screen under it,
        // which then sees none: no pads, keys or mouse this frame
        bool box_clicked = false;
        const ImVec2 mouse = io.MousePos;
        if (box) {
            box_clicked = RequestBoxInput(pads.nav);
            pads.nav.clear();
            io.ClearInputKeys();
            io.ClearInputMouse();
        } else if (asking) {
            drop_box_.TakeInput(io, pads.nav);
            pads.nav.clear();
        } else {
            // the menu shortcut's chords, which the game can't see while it's
            // blocked; none while party mode hides PC Menu (Escape still works)
            const bool chord_allowed =
                party::ChordAllowed(party::Hidden(REXCVAR_GET(party_mode), REXCVAR_GET(party_hidden_items)));
            const input::MenuShortcutAction chord = shortcut_.Update(
                chord_allowed ? pads.chord_buttons : uint16_t(0), input::MenuShortcut::Clock::now());
            if (chord == input::MenuShortcutAction::kPauseMenu) {
                TogglePause();
            } else if (chord == input::MenuShortcutAction::kInstrumentLab && host_.open_instrument_lab) {
                host_.open_instrument_lab();
            }
        }
        if (view_ == View::kPause) {
            // the bind, when it isn't Escape (which the menu reads itself), goes back
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                pause_->Back();
            }
            if (view_ == View::kPause) pause_->Draw(io, pads.nav);
        } else if (view_ == View::kSettings) {
            // the bind, when it isn't Escape (which the screen reads itself), goes back
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                screen_->Back();
            }
            screen_->Draw(io, pads.nav, true);
        } else if (view_ == View::kVideos) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                videos_->Back();
            }
            if (view_ == View::kVideos) videos_->Draw(io, pads.nav, true);
        } else if (view_ == View::kCharacters) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                characters_->Back();
            }
            if (view_ == View::kCharacters) characters_->Draw(io, pads.nav, true);
        } else if (view_ == View::kPartyItems) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                party_items_->Back();
            }
            if (view_ == View::kPartyItems) party_items_->Draw(io, pads.nav, true);
        } else if (view_ == View::kCalibration) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                calibration_->Back();
            }
            if (view_ == View::kCalibration) calibration_->Draw(io, pads.nav);
        } else if (view_ == View::kRooms) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                rooms_->Back();
            }
            if (view_ == View::kRooms) rooms_->Draw(io, pads.nav);
        } else if (view_ == View::kProfiles) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                profiles_->Back();
            }
            if (view_ == View::kProfiles) profiles_->Draw(io, pads.nav, pads.users);
        } else if (view_ == View::kReport) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                report_->Back();
            }
            if (view_ == View::kReport) report_->Draw(io, pads.nav, true);
        } else if (view_ == View::kTextEntry) {
            if (std::exchange(back_requested_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
                ImGui::GetFrameCount() > view_frame_ + 1) {
                text_entry_->Back();
            }
            if (view_ == View::kTextEntry) text_entry_->Draw(io, pads.nav);
        }
        if (request_box_) {
            // the box's own mouse, which the screens under it didn't get
            io.MousePos = mouse;
            DrawRequestBox(io, box_clicked);
        } else if (asking && !box) {
            drop_box_.Draw(io, *skin_);
        }
        if (!banners.empty()) DrawBanners(io, banners);
    }
    style = sdk_style;
}

SaveResult InGameSettingsDialog::Save() {
    const SaveResult result = model_->Save(config_path_);
    if (!result.ok) {
        REXLOG_ERROR("Settings: couldn't save {}: {}", rex::string::PathToUTF8(config_path_), result.error);
        return result;
    }
    REXLOG_INFO("Settings: saved {}{}", rex::string::PathToUTF8(config_path_),
                result.backed_up ? " (the old file is kept as .bak)" : "");
    return result;
}

}
