#include "launcher_dialog.h"
#include <imgui.h>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include "src/Audio/pw_audio_driver.h"
#include "src/config.h"
#include "src/Content/game_version.h"
#include "src/Content/live_content.h"
#include "src/Input/input_system.h"
#include "src/Input/instruments.h"
#include "src/Input/player_slots.h"
#include "src/Net/update_apply.h"
#include "src/Net/deluxe_check.h"
#include "src/Net/update_check.h"
#include "src/Net/update_download.h"
#include "src/Net/update_notice.h"
#include "src/Net/update_startup.h"
#include "src/Video/video_jobs.h"
#include "src/build_tag.h"
#include "src/game_writes.h"
#include "src/paths.h"
#include "src/settings.h"
#include "config_file.h"
#include "game_search.h"
#include "key_names.h"
#include "launcher_start.h"
#include "bug_report_host.h"
#include "launcher_style.h"
#include "setup_facts.h"
#include "ui/screen_kit.h"
#include "ui/widgets.h"

namespace band3::launcher {

namespace {

// the registry's rows the table doesn't have, made before the model that uses them
std::unique_ptr<GeneratedRows> MakeGenerated() {
    return std::make_unique<GeneratedRows>(ReadRegistry(), SettingTable());
}

// this build's commit, as update/state.toml names the build it replaces; ""
// when the build tag names none (Checks is then false, so nothing updates)
std::string OwnCommit() { return update::CommitOfBuildTag(BuildTag()).value_or(""); }

std::string Today() { return update::DateOf(std::chrono::system_clock::now()); }

// a swap that failed and couldn't undo itself either keeps its journal, for
// the next start to try again; its error lists every file, too long for a
// box, so the log has it
bool SwapLeftHalfDone(const std::filesystem::path& root) {
    std::error_code ec;
    return std::filesystem::exists(update::PathIn(root, "update/swap.toml"), ec);
}

// the box's lines for that
std::vector<std::string> HalfDoneLines(std::string_view what) {
    return {std::string(what) + " failed partway, and band3 couldn't put every file back. It tries again as it "
                                "next starts; if that fails too, unpack a nightly's zip over band3's folder by hand.",
            "The log lists every file and where it is now."};
}

}

struct LauncherDialog::UpdateJob {
    update::Release release;
    std::atomic<bool> cancel{false};
    std::atomic<int64_t> received{0};
    std::atomic<int64_t> total{0};
    // downloaded: it's unpacking and moving files, which isn't cancelled
    std::atomic<bool> installing{false};
    std::atomic<bool> done{false};
    // once done: "" when it's installed, otherwise why not
    std::string error;
    // the box showing installing, once it does
    bool installing_shown = false;
};

namespace {

// the thread an update runs on: the download, then, unless it was cancelled,
// the unpacking and the swap. `job` is shared, so the launcher may go first.
void RunUpdate(std::shared_ptr<LauncherDialog::UpdateJob> job, std::filesystem::path root, std::string own) {
    const update::Release& release = job->release;
    std::string error = update::Download(
        *release.asset, root,
        [&job](int64_t received, int64_t total) {
            job->received = received;
            job->total = total;
            return true;
        },
        &job->cancel);
    // the last checks before files move: Cancel isn't offered once they do,
    // and another band3 may have started from this folder since the hub looked
    if (error.empty() && job->cancel) error = "the download was cancelled";
    if (error.empty() && !update::OnlyBand3Here()) error = "another band3 is running from this folder";
    if (error.empty()) {
        job->installing = true;
        const update::Unpacked unpacked = update::UnpackDownload(root, release.commit);
        error = unpacked.error;
        if (error.empty()) {
            const update::SwapPlan plan = update::PlanInstall(root, unpacked.files);
            error = update::Swap(root, plan,
                                 update::State{.previous = own, .current = release.commit, .date = Today(),
                                               .complete = true});
        }
    }
    job->error = std::move(error);
    job->done.store(true, std::memory_order_release);
}

}

LauncherDialog::LauncherDialog(rex::ui::ImGuiDrawer* imgui_drawer, LauncherHost host)
    : rex::ui::ImGuiDialog(imgui_drawer),
      host_(std::move(host)),
      generated_(MakeGenerated()),
      table_(JoinTables(SettingTable(), generated_->Rows())),
      model_(table_,
             ReadEnvironment(table_, host_.path_defaults, host_.anchor, Where::kLauncher, host_.config_path),
             store_) {
    skin_ = std::make_unique<ui::Skin>(host_.immediate_drawer);
    hub_ = std::make_unique<ui::HubScreen>(
        *skin_, ui::HubHost{
                    .pick = [this](ui::HubItem item) { Pick(item); },
                    .game_data_root = host_.game_data_root,
                    .game_found = [this] { return screen_->GameData(false).ok; },
                    .game_problem = [this] { return screen_->GameData(false).problem; },
                    .play_ok = [this] { return !install_broken_; },
                    .controllers =
                        [this] {
                            std::vector<ui::HubController> out;
                            for (const DevicePanel::Entry& e : device_panel_.Entries()) {
                                // what plays: not the keyboard, the stand-in or SDL's copies
                                if (!e.testable || e.player <= 0) continue;
                                out.push_back({.sub_type = e.sub_type,
                                               .midi_drums = e.kind == input::DeviceKind::kMidiDrums,
                                               .midi_keys = e.kind == input::DeviceKind::kMidiKeys});
                            }
                            return out;
                        },
                    .user_data_root = [] { return UserDataRoot(); },
                    .update = [this] { return UpdateForHub(); },
                    .newer_deluxe = [this](std::string_view commit) { return NewerDeluxe(commit); },
                });
    screen_ = std::make_unique<ui::SettingsScreen>(
        model_, *skin_,
        ui::SettingsScreenHost{
            .where = Where::kLauncher,
            .config_path = [this] { return host_.config_path; },
            .game_data_root = host_.game_data_root,
            .user_data_root = host_.user_data_root,
            .native_window = host_.native_window,
            .save = [this] { return Save(); },
            .left = [this] { Back(View::kSettings); },
            .back_label = [this] { return BackLabel(View::kSettings); },
            .play = [this] { Play(); },
            .test_controllers = [this] { Pick(ui::HubItem::kTestControllers); },
            .videos_list = [this] { Pick(ui::HubItem::kMusicVideos); },
            .characters_list = [this] { Open(View::kCharacters); },
            .party_items = [this] { Open(View::kPartyItems); },
            .find_game = [this] { Open(View::kFindGame); },
            .game_version = [this] { Open(View::kGameVersion); },
            .go_back_commit = [this] { return go_back_commit_; },
            .go_back = [this] { AskGoBack(); },
            .steam_value = [this] { return steam_->Value(); },
            .add_to_steam = [this] { AddToSteam(); },
        });
    find_ = std::make_unique<ui::FindGameScreen>(
        *skin_, ui::FindGameHost{
                    .use = [this](const std::filesystem::path& picked) { return UseCopy(picked); },
                    .back = [this] { Back(View::kFindGame); },
                    .back_label = [this] { return BackLabel(View::kFindGame); },
                    .steps = [this] { return Steps(View::kFindGame); },
                });
    version_ = std::make_unique<ui::GameVersionScreen>(
        *skin_, ui::GameVersionHost{
                    .game_data_root = host_.game_data_root,
                    .choose = [this](const std::string& version) { return UseVersion(version); },
                    .back = [this] { Back(View::kGameVersion); },
                    .back_label = [this] { return BackLabel(View::kGameVersion); },
                    .newer_deluxe = [this](std::string_view commit) { return NewerDeluxe(commit); },
                    .steps = [this] { return Steps(View::kGameVersion); },
                });
    play_with_ = std::make_unique<ui::PlayWithScreen>(
        *skin_, ui::PlayWithHost{
                    .settings = {.value = [this](std::string_view setting) { return model_.Value(setting); },
                                 .changed = [this](std::string_view setting) { return model_.IsChanged(setting); }},
                    .label =
                        [this](std::string_view setting, const std::string& value) {
                            const Setting* found = model_.Find(setting);
                            if (!found || found->choices.empty()) return KeyListLabel(value);
                            for (const Choice& c : found->choices) {
                                if (c.value == value) return std::string(c.label);
                            }
                            return value;
                        },
                    .gamepad = [this] { return HasGamepad(); },
                    .first = [this] { return !changing_ && !controls_chosen_; },
                    .done =
                        [this](const std::vector<std::pair<std::string, std::string>>& settings) {
                            for (const auto& [setting, value] : settings) {
                                if (!model_.Set(setting, value)) {
                                    REXLOG_WARN("Launcher: setup couldn't set {} to {}", setting, value);
                                }
                            }
                            Save();
                            controls_chosen_ = true;
                            Show(View::kReady);
                        },
                    .back = [this] { Back(View::kPlayWith); },
                    .back_label = [this] { return BackLabel(View::kPlayWith); },
                    .steps = [this] { return Steps(View::kPlayWith); },
                });
    ready_ = std::make_unique<ui::ReadyScreen>(
        *skin_, ui::ReadyHost{
                    .rows = [this] { return ReadyRows(); },
                    .problem =
                        [this] {
                            return save_failed_ ? std::string("band3.toml couldn't be saved, so you'll have to do this "
                                                              "again next time.")
                                                : std::string();
                        },
                    .play = [this] { Play(); },
                    .menu = [this] { ShowHub(); },
                    .steps = [this] { return Steps(View::kReady); },
                });
    steam_ = std::make_unique<ui::SteamFlow>(ui::SteamFlowHost{
        .executable = update::RunningExecutableName().empty()
                          ? std::filesystem::path()
                          : (update::InstallFolder() / rex::string::to_path(update::RunningExecutableName()))
                                .make_preferred(),
        .scratch = host_.user_data_root ? host_.user_data_root() / "steam_artwork" : std::filesystem::path(),
        .show_box =
            [this](ui::Box box) {
                if (steam_on_ready_) ready_->ShowBox(std::move(box));
                else screen_->ShowBox(std::move(box));
            },
        .current_box = [this] { return steam_on_ready_ ? ready_->CurrentBox() : screen_->CurrentBox(); },
        .close_box =
            [this] {
                if (steam_on_ready_) ready_->CloseBox();
                else screen_->CloseBox();
            },
        .changed = [this] { ready_->Reread(); },
    });
    songs_ = std::make_unique<ui::SongsScreen>(
        *skin_, ui::SongsScreenHost{
                    .import = {.where = Where::kLauncher,
                               .user_data_root = host_.user_data_root,
                               .game_data_root = host_.game_data_root,
                               .legacy_imports_folder = [this] { return model_.Env().imports_folder; },
                               .content_folders =
                                   [this] { return content::ContentFolders(model_.Value("content_folders")); },
                               .changed = [this] { screen_->RereadImports(); }},
                    .open_songs = [this] { return screen_->OpenSongs(); },
                    .add_folder = [this](const std::filesystem::path& folder) { return AddSongFolder(folder); },
                    .search = [this] { find_->SearchOnce(); },
                    .searching = [this] { return find_->Searching(); },
                    .older = [this] { return find_->Older(); },
                    .back = [this] { Back(View::kSongs); },
                    .play = [this] { Play(); },
                    .steps = [this] { return Steps(View::kSongs); },
                });
    controllers_ = std::make_unique<ui::ControllersScreen>(
        *skin_, device_panel_,
        ui::ControllersHost{
            .settings = [this](Category category) { Open(View::kSettings, category); },
            .back = [this] { Back(View::kTestControllers); },
            .back_label = [this] { return BackLabel(View::kTestControllers); },
            .play = [this] { Play(); },
            .toggle_left_out =
                [this](const std::string& key) {
                    const std::string list =
                        input::ToggleLeftOut(model_.Value("left_out_controllers"), key);
                    // the input system assigns the players again next frame
                    // (input::ApplyInputSettings)
                    if (model_.Set("left_out_controllers", list)) Save();
                },
        });
    videos_ = std::make_unique<ui::VideosScreen>(
        *skin_, ui::VideosHost{
                    .folders =
                        [this] {
                            std::vector<std::string> entries = paths::SplitList(model_.Value("music_videos_folder"));
                            if (entries.empty()) entries.push_back("videos");
                            std::vector<std::filesystem::path> folders;
                            for (const auto& entry : entries) {
                                folders.push_back(paths::Resolve(entry, model_.Env().anchor));
                            }
                            return folders;
                        },
                    .settings = [this] { Open(View::kSettings, Category::kVideos); },
                    .back = [this] { Back(View::kVideos); },
                    .back_label = [this] { return BackLabel(View::kVideos); },
                    .play = [this] { Play(); },
                });
    characters_ = std::make_unique<ui::CharactersScreen>(
        *skin_, ui::CharactersHost{
                    .hidden = [this] { return model_.Value("hidden_characters"); },
                    .set_hidden =
                        [this](const std::string& list) {
                            if (model_.Set("hidden_characters", list)) Save();
                        },
                    .favorites = [this] { return model_.Value("favorite_characters"); },
                    .set_favorites =
                        [this](const std::string& list) {
                            if (model_.Set("favorite_characters", list)) Save();
                        },
                    .game_data_root = host_.game_data_root,
                    .back = [this] { Back(View::kCharacters); },
                    .back_label = [this] { return BackLabel(View::kCharacters); },
                    .play = [this] { Play(); },
                });
    party_items_ = std::make_unique<ui::PartyItemsScreen>(
        *skin_, ui::PartyItemsHost{
                    .on = [this] { return AsBool(model_.Value("party_mode")); },
                    .set_on =
                        [this](bool on) {
                            if (model_.Set("party_mode", on ? "true" : "false")) Save();
                        },
                    .list = [this] { return model_.Value("party_hidden_items"); },
                    .set_list =
                        [this](const std::string& list) {
                            if (model_.Set("party_hidden_items", list)) Save();
                        },
                    .back = [this] { Back(View::kPartyItems); },
                    .back_label = [this] { return BackLabel(View::kPartyItems); },
                    .play = [this] { Play(); },
                });
    report_ = std::make_unique<ui::ReportScreen>(
        *skin_, MakeReportHost(bug_report::Opened::kLauncher, "launcher", [this] { Back(View::kReport); },
                               [this] { return BackLabel(View::kReport); }));
    gallery_ = std::make_unique<ui::WidgetGallery>(*skin_);
    // 1 for the gallery, plain for it in the look drawn without the game's textures,
    // simple for it in the Simple look
    if (const char* gallery = std::getenv("BAND3_LAUNCHER_GALLERY")) {
        const std::string_view which(gallery);
        show_gallery_ = which == "1" || which == "plain" || which == "simple";
        if (which == "plain") gallery_->SetShown(ui::WidgetGallery::Shown::kPlain);
        if (which == "simple") gallery_->SetShown(ui::WidgetGallery::Shown::kSimple);
    }
    hub_->Show();
    const auto problem = ConfigFileProblem(host_.config_path);
    if (problem) {
        REXLOG_WARN("Launcher: {} couldn't be read: {}", rex::string::PathToUTF8(host_.config_path), *problem);
        hub_->ShowBox(ui::Box{.title = "band3.toml couldn't be read",
                              .lines = {*problem,
                                        "Saving replaces it, and the old file is kept as band3.toml.bak."},
                              .options = {"OK"},
                              .cancel = 0});
    }
    // a start that couldn't undo an update leaves its notice too, and every
    // start tries again, so it holds until one manages (RecoverAtStart)
    install_broken_ = update::SwapUnfinished(update::InstallFolder());
    // what the last update (or a start that undid one) has to say, once: not
    // over the problem's box, so it waits for the next start then
    std::optional<std::string> notice;
    if (!problem) notice = update::TakeNotice(update::InstallFolder());
    if (notice) {
        REXLOG_INFO("Launcher: {}", *notice);
        hub_->ShowBox(ui::Box{.title = "band3 update", .lines = {*notice}, .options = {"OK"}, .cancel = 0});
    }
    // Settings' Go back, while there's a build to go back to, and band3 is
    // under its own name (a renamed one isn't in either build's files)
    if (update::Checks() && update::NamedRight() && !install_broken_) {
        const auto state = update::ReadInstalledState(update::InstallFolder());
        if (update::CanGoBack(state)) go_back_commit_ = update::ShortCommit(state->previous);
    }
    ApplyVersionSettings();
    // nothing to play yet: setup, unless a box has something to say first
    const bool report = !host_.report_crash.empty();
    const bool set_up =
        !problem && !notice && !install_broken_ && !show_gallery_ && !report && !screen_->GameData(true).ok;
    // asked about only with no box up already
    StartUpdateCheck(!problem && !notice && !set_up && !report);
    if (report) {
        ask_updates_later_ = true;
        Open(View::kReport);
    }
    if (set_up) {
        ask_updates_later_ = true;
        SetUp();
    }
    REXLOG_INFO("Launcher: {} rows, {} of them from the registry", table_.size(), generated_->Rows().size());
    // the music videos' check of old downloads runs only now, never in game
    video::SetLauncherShown(true);
}

LauncherDialog::~LauncherDialog() {
    video::SetLauncherShown(false);
    screen_->CloseMeters();
}

std::optional<ui::HubUpdate> LauncherDialog::UpdateForHub() {
    const auto newer = update::Newer();
    if (!newer) return std::nullopt;
    if (!hub_update_ || hub_update_tag_ != newer->tag) {
        // Writable only once the rest holds: it makes update/ to try it
        std::string folder_error;
        ui::InstallFacts facts{.confirmed = newer->confirmed,
                               .asset = newer->asset.has_value(),
                               .may_install = update::MayInstallHere(),
                               .named_right = update::NamedRight(),
                               .only_instance = update::OnlyBand3Here()};
        facts.writable = facts.confirmed && facts.asset && facts.may_install && facts.named_right &&
                         facts.only_instance && update::Writable(update::InstallFolder(), &folder_error);
        const std::string why = ui::WhyNoInstall(facts);
        hub_update_ = ui::HubUpdate{.date = newer->date,
                                    .offer = why.empty() ? ui::UpdateOffer::kInstall : ui::UpdateOffer::kPage,
                                    .why_not = why};
        hub_update_tag_ = newer->tag;
        if (why.empty()) {
            REXLOG_INFO("Launcher: {} can be installed in place", newer->tag);
        } else {
            REXLOG_INFO("Launcher: {} can't be installed in place: {}{}", newer->tag, why,
                        folder_error.empty() ? "" : " (" + folder_error + ")");
        }
    }
    return hub_update_;
}

void LauncherDialog::UpdateNow() {
    if (update_job_) return;
    if (install_broken_) {
        ShowInstallBroken();
        return;
    }
    const auto release = update::Newer();
    const auto offer = UpdateForHub();
    if (!release || !release->asset || !offer || offer->offer != ui::UpdateOffer::kInstall) {
        update::OpenPage();
        return;
    }
    // the restart reads band3.toml, so what isn't saved yet is saved first
    if (model_.HasUnsavedChanges()) {
        const SaveResult saved = Save();
        if (!saved.ok) {
            hub_->ShowBox(ui::Box{.title = "Settings not saved",
                                  .lines = {"band3.toml couldn't be saved: " + saved.error,
                                            "Updating restarts band3, and your changes would be lost."},
                                  .options = {"Update anyway", "Cancel"},
                                  .selected = 1,
                                  .cancel = 1,
                                  .chosen = [this, release = *release](int choice) {
                                      if (choice == 0) BeginUpdate(release);
                                  }});
            return;
        }
    }
    BeginUpdate(*release);
}

void LauncherDialog::BeginUpdate(const update::Release& release) {
    if (update_job_ || !release.asset) return;
    auto job = std::make_shared<UpdateJob>();
    job->release = release;
    job->total = release.asset->size;
    update_job_ = job;
    REXLOG_INFO("Launcher: updating to {}: downloading {} ({} bytes)", release.tag, release.asset->name,
                release.asset->size);
    ShowHub();
    hub_->ShowBox(ui::Box{.title = "Updating band3",
                          .lines = {ui::DownloadingLine(release.date, 0, release.asset->size),
                                    "band3 restarts on this menu once it's installed."},
                          .options = {"Cancel"},
                          .cancel = 0,
                          .chosen = [this, job](int) {
                              job->cancel = true;
                              // until the thread stops: then PollUpdate closes it
                              hub_->ShowBox(ui::Box{.title = "Updating band3",
                                                    .lines = {"Cancelling\xE2\x80\xA6"}});
                          }});
    std::thread(RunUpdate, job, update::InstallFolder(), OwnCommit()).detach();
}

bool LauncherDialog::IsInstalling() const {
    if (steam_ && steam_->MustFinish()) return true;
    return update_job_ && update_job_->installing && !update_job_->done.load(std::memory_order_acquire);
}

void LauncherDialog::PollUpdate() {
    if (!update_job_) return;
    UpdateJob& job = *update_job_;
    if (!job.done.load(std::memory_order_acquire)) {
        // installing first: a Cancel that came too late doesn't stop it, and
        // the box says so once files move
        if (job.installing && !job.installing_shown) {
            job.installing_shown = true;
            REXLOG_INFO("Launcher: downloaded {}; installing it", job.release.tag);
            // no choices: it can't be stopped once files move
            ShowHub();
            hub_->ShowBox(ui::Box{.title = "Updating band3",
                                  .lines = {"Installing the " + job.release.date + " nightly",
                                            "band3 restarts on this menu once it's done."}});
        } else if (!job.installing && !job.cancel) {
            if (ui::Box* box = hub_->CurrentBox(); box && !box->lines.empty()) {
                box->lines[0] = ui::DownloadingLine(job.release.date, job.received, job.total);
            }
        }
        return;
    }
    const std::shared_ptr<UpdateJob> done = std::move(update_job_);
    const std::filesystem::path& root = update::InstallFolder();
    if (done->error.empty()) {
        REXLOG_INFO("Launcher: installed {}; restarting into it", done->release.tag);
        if (!update::WriteNotice(root, update::UpdatedNotice(done->release.commit))) {
            REXLOG_WARN("Launcher: couldn't write the update's notice");
        }
        RestartInstalled(false);
        return;
    }
    // what was downloaded isn't kept for the next start to clear
    update::DeleteDownload(root);
    // cancelled while it downloaded: the Cancelling box goes
    if (done->cancel && !done->installing) {
        REXLOG_INFO("Launcher: the update to {} was cancelled", done->release.tag);
        hub_->CloseBox();
        return;
    }
    REXLOG_ERROR("Launcher: couldn't update to {}: {}", done->release.tag, done->error);
    ShowHub();
    const bool half_done = SwapLeftHalfDone(root);
    hub_->ShowBox(ui::Box{.title = "Couldn't update",
                          .lines = half_done ? HalfDoneLines("The update")
                                             : std::vector<std::string>{ui::AsSentence(done->error),
                                                                        done->installing ? "band3 is as it was."
                                                                                         : "Nothing was installed."},
                          .options = {"Open release page", "Close"},
                          .cancel = 1,
                          .chosen = [](int choice) {
                              if (choice == 0) update::OpenPage();
                          }});
}

void LauncherDialog::ShowInstallBroken() {
    ShowHub();
    hub_->ShowBox(ui::Box{.title = "Can't play yet",
                          .lines = {update::UnrecoveredNotice(),
                                    "The log lists every file of the update and where it is now."},
                          .options = {"OK"},
                          .cancel = 0});
}

void LauncherDialog::AskGoBack() {
    if (go_back_commit_.empty() || update_job_) return;
    std::vector<std::string> lines = {
        "band3 puts back the build it had before its last update, then restarts on it. The build you "
        "have now is kept, so you can switch back to it from here."};
    if (model_.HasUnsavedChanges()) lines.push_back("Your settings are saved first.");
    screen_->ShowBox(ui::Box{.title = "Go back to " + go_back_commit_ + "?",
                             .lines = std::move(lines),
                             .options = {"Go back", "Cancel"},
                             .selected = 1,
                             .cancel = 1,
                             .chosen = [this](int choice) {
                                 if (choice == 0) GoBackNow();
                             }});
}

void LauncherDialog::GoBackNow() {
    const std::filesystem::path& root = update::InstallFolder();
    if (model_.HasUnsavedChanges()) {
        const SaveResult saved = Save();
        if (!saved.ok) {
            screen_->ShowBox(ui::Box{.title = "Settings not saved",
                                     .lines = {"band3.toml couldn't be saved: " + saved.error,
                                               "Going back restarts band3, and your changes would be lost."},
                                     .options = {"OK"},
                                     .cancel = 0});
            return;
        }
    }
    if (!update::OnlyBand3Here()) {
        REXLOG_WARN("Launcher: not going back: another band3 is running from this folder");
        screen_->ShowBox(ui::Box{.title = "Couldn't go back",
                                 .lines = {"Another band3 is running from this folder. Close it, then try again."},
                                 .options = {"OK"},
                                 .cancel = 0});
        return;
    }
    const auto before = update::ReadInstalledState(root);
    REXLOG_INFO("Launcher: going back to {}", before ? before->previous : std::string("(none)"));
    const std::string error = update::GoBack(root, Today());
    if (!error.empty()) {
        REXLOG_ERROR("Launcher: couldn't go back: {}", error);
        screen_->ShowBox(ui::Box{.title = "Couldn't go back",
                                 .lines = SwapLeftHalfDone(root)
                                              ? HalfDoneLines("Going back")
                                              : std::vector<std::string>{ui::AsSentence(error), "band3 is as it was."},
                                 .options = {"OK"},
                                 .cancel = 0});
        return;
    }
    if (!update::WriteNotice(root, update::BackNotice(before ? before->previous : ""))) {
        REXLOG_WARN("Launcher: couldn't write the notice for going back");
    }
    RestartInstalled(true);
}

void LauncherDialog::AddToSteam() {
    steam_on_ready_ = view_ == View::kReady;
    steam_->Pick();
}

void LauncherDialog::RestartInstalled(bool from_settings) {
    if (update::StartInstalled()) {
        // no unsaved-changes question: they were saved before anything moved
        if (host_.quit) host_.quit();
        return;
    }
    REXLOG_ERROR("Launcher: couldn't restart band3 into the build installed");
    ui::Box box{.title = "Start band3 again",
                .lines = {"The build is installed, but band3 couldn't restart itself. Quit, then start "
                          "band3 again."},
                .options = {"Quit"},
                .cancel = 0,
                .chosen = [this](int) {
                    if (host_.quit) host_.quit();
                }};
    if (from_settings) screen_->ShowBox(std::move(box));
    else hub_->ShowBox(std::move(box));
}

void LauncherDialog::StartUpdateCheck(bool may_ask) {
    // a test run asks nothing of GitHub, and has no one to answer the box
    if (REXCVAR_GET(test_port) != 0) return;
    const std::string choice = model_.Value("update_check");
    if (choice == "on") update::Start();
    const bool deluxe = !hub_->DeluxeCommit().empty();
    if (choice != "ask" || !may_ask || !(update::Checks() || deluxe)) return;
    // a build that isn't a nightly looks for a newer Deluxe alone
    hub_->ShowBox(ui::Box{
        .title = "Check for updates?",
        .lines = {update::Checks()
                      ? "band3 can ask GitHub for a newer nightly each time the launcher opens, and "
                        "offer Update now here when there is one. Nothing is downloaded until you pick it. "
                        "If you use Rock Band 3 Deluxe, it also says when yours is out of date."
                      : "band3 can ask GitHub each time the launcher opens whether your Rock Band 3 Deluxe is "
                        "out of date, and say so here. Nothing is downloaded.",
                  "You can change this in Settings > Game."},
        .options = {"Check for updates", "Don't check"},
        .cancel = 1,
        .chosen = [this](int choice) {
            model_.Set("update_check", choice == 0 ? "on" : "off");
            Save();
            if (choice == 0) update::Start();
        }});
}

std::optional<update::DeluxeNews> LauncherDialog::NewerDeluxe(std::string_view commit) const {
    if (REXCVAR_GET(test_port) != 0 || model_.Value("update_check") != "on") return std::nullopt;
    return update::NewerDeluxe(commit);
}

bool LauncherDialog::HasUnsavedChanges() const { return model_.HasUnsavedChanges(); }

void LauncherDialog::ShowHub() { Show(View::kHub); }

void LauncherDialog::Show(View view, std::optional<Category> category) {
    if (view != View::kTestControllers) device_panel_.EndTest();
    if (view != View::kSettings) screen_->CloseMeters();
    if (view == View::kHub || view == View::kSettings) setting_up_ = false;
    if (view == View::kReady) setting_up_ = true;
    if (view == View::kHub || view == View::kSettings || view == View::kReady) changing_ = false;
    switch (view) {
    case View::kHub: hub_->Show(); break;
    case View::kSettings:
        steam_->Refresh();
        if (category) screen_->Open(*category);
        screen_->Show();
        break;
    case View::kFindGame: find_->Show(); break;
    case View::kGameVersion: version_->Show(); break;
    case View::kPlayWith: play_with_->Show(); break;
    case View::kReady:
        steam_->Refresh();
        ready_->Show();
        break;
    case View::kSongs: songs_->Show(); break;
    case View::kTestControllers: controllers_->Show(); break;
    case View::kVideos: videos_->Show(); break;
    case View::kCharacters: characters_->Show(); break;
    case View::kPartyItems: party_items_->Show(); break;
    case View::kReport: report_->Show(std::exchange(host_.report_crash, {})); break;
    }
    view_ = view;
}

void LauncherDialog::Open(View to, std::optional<Category> category) {
    const View from = view_;
    const auto it = opened_from_.find(from);
    const bool going_back = it != opened_from_.end() && it->second == to;
    if (to != from && !going_back) opened_from_[to] = from;
    Show(to, category);
}

void LauncherDialog::Back(View from) {
    const auto it = opened_from_.find(from);
    Show(it == opened_from_.end() ? View::kHub : it->second);
}

std::string LauncherDialog::BackLabel(View from) const {
    const auto it = opened_from_.find(from);
    switch (it == opened_from_.end() ? View::kHub : it->second) {
    case View::kSettings: return "Back to Settings";
    case View::kVideos: return "Back to Music Videos";
    case View::kCharacters: return "Back to Characters";
    case View::kPartyItems: return "Back to Party mode items";
    case View::kTestControllers: return "Back to Test Controllers";
    case View::kFindGame: return "Back to your copy";
    case View::kGameVersion: return "Back to Game version";
    case View::kPlayWith: return "Back to your controls";
    case View::kReady:
    case View::kSongs: return "Back";
    // nothing opens from it
    case View::kReport:
    case View::kHub: break;
    }
    return "Back to menu";
}

void LauncherDialog::Pick(ui::HubItem item) {
    // only the update box's own choices while an update runs
    if (update_job_) return;
    switch (item) {
    case ui::HubItem::kFindGame: SetUp(); break;
    case ui::HubItem::kPlay: Play(); break;
    case ui::HubItem::kSettings: Open(View::kSettings); break;
    case ui::HubItem::kMusicVideos: Open(View::kVideos); break;
    case ui::HubItem::kTestControllers: Open(View::kTestControllers); break;
    case ui::HubItem::kGetUpdate:
    case ui::HubItem::kOpenReleasePage: update::OpenPage(); break;
    case ui::HubItem::kUpdateNow: UpdateNow(); break;
    case ui::HubItem::kReportBug:
        Open(View::kReport);
        break;
    case ui::HubItem::kQuit: Quit(); break;
    }
}

void LauncherDialog::SetUp() {
    const GameDataCheck check = screen_->GameData(true);
    const bool version =
        check.problem == GameDataProblem::kXexWrongVersion || check.problem == GameDataProblem::kVersionMissing;
    Open(version ? View::kGameVersion : View::kFindGame);
    // a copy was set, and it's that one something's wrong with
    if (!version && !check.ok && model_.IsChanged("game_data_root")) {
        find_->Say(model_.Value("game_data_root") + ": " + DescribeCheck(check));
    }
    setting_up_ = true;
    controls_step_ = AsksControls();
}

void LauncherDialog::ApplyVersionSettings() {
    if (!host_.user_data_root) return;
    content::SetVersionSettings(
        {GameVersionsFolder(host_.user_data_root()), content::VersionChoiceFrom(REXCVAR_GET(game_version))});
}

std::string LauncherDialog::UseCopy(const std::filesystem::path& picked) {
    if (model_.IsLocked("game_data_root")) {
        return std::string("The game copy can't be changed here: ") + LockReason(model_.LockOf("game_data_root")) + ".";
    }
    const PickedCopy copy = LookAtCopy(picked, content::CurrentVersionSettings());
    if (!copy.problem.empty()) return copy.problem;
    if (copy.own != content::GameVersion::kDeluxe) {
        KeepCopy(copy.path, copy.choice.game_version);
        return "";
    }
    // Deluxe is in it already: its notice, as for every way to it
    find_->ShowBox(ui::Box{.title = content::VersionName(content::GameVersion::kDeluxe),
                           .lines = ui::DeluxeNotice(),
                           .options = {"I understand", "Back"},
                           .cancel = 1,
                           .chosen = [this, copy](int choice) {
                               if (choice == 0) KeepCopy(copy.path, copy.choice.game_version);
                           }});
    return "";
}

void LauncherDialog::KeepCopy(const std::filesystem::path& copy, const std::string& version) {
    model_.Set("game_data_root", rex::string::PathToUTF8(copy));
    model_.Set("game_version", version);
    Save();
    ApplyVersionSettings();
    REXLOG_INFO("Launcher: the game is now {}, version {}", rex::string::PathToUTF8(copy), version);
    if (screen_->GameData(true).ok) {
        AfterGame();
    } else {
        // the version's step
        SetUp();
    }
}

std::string LauncherDialog::UseVersion(const std::string& version) {
    if (!model_.Set("game_version", version)) {
        return std::string("The game version can't be changed here: ") + LockReason(model_.LockOf("game_version")) + ".";
    }
    Save();
    ApplyVersionSettings();
    REXLOG_INFO("Launcher: the game version is now {}", version);
    const GameDataCheck check = screen_->GameData(true);
    if (!check.ok) return DescribeCheck(check);
    if (setting_up_) AfterGame();
    return "";
}

bool LauncherDialog::HasGamepad() const {
    return std::ranges::any_of(device_panel_.Entries(), [](const DevicePanel::Entry& e) {
        return e.kind == input::DeviceKind::kPad && !(e.sub_type && input::IsRb3InstrumentSubtype(*e.sub_type));
    });
}

bool LauncherDialog::HasInstrument() const {
    return std::ranges::any_of(device_panel_.Entries(), [](const DevicePanel::Entry& e) {
        switch (e.kind) {
        case input::DeviceKind::kPad: return e.sub_type && input::IsRb3InstrumentSubtype(*e.sub_type);
        case input::DeviceKind::kHidInstrument:
        case input::DeviceKind::kMidiDrums:
        case input::DeviceKind::kMidiKeys:
        case input::DeviceKind::kMidiGuitar: return true;
        default: return false;
        }
    });
}

bool LauncherDialog::AsksControls() const {
    if (HasInstrument()) return false;
    // the profiles are made as the game first starts
    std::error_code ec;
    return !host_.user_data_root || !std::filesystem::exists(host_.user_data_root() / "profiles.toml", ec);
}

std::optional<ui::SetupSteps> LauncherDialog::Steps(View now) const {
    if (!setting_up_) return std::nullopt;
    ui::SetupSteps steps{.names = {"Your copy", "Version"}};
    if (controls_step_) steps.names.push_back("Controls");
    steps.names.push_back("Ready");
    switch (now) {
    case View::kFindGame: steps.now = 0; break;
    case View::kGameVersion: steps.now = 1; break;
    case View::kPlayWith: steps.now = 2; break;
    default: steps.now = int(steps.names.size()) - 1; break;
    }
    return steps;
}

void LauncherDialog::AfterGame() {
    if (!setting_up_) {
        Back(View::kFindGame);
        return;
    }
    if (changing_) {
        Show(View::kReady);
        return;
    }
    controls_step_ = AsksControls();
    if (controls_step_) Open(View::kPlayWith);
    else Show(View::kReady);
}

void LauncherDialog::Change(View step) {
    changing_ = true;
    if (step == View::kPlayWith) controls_step_ = true;
    Open(step);
}

std::vector<ui::ReadyRow> LauncherDialog::ReadyRows() {
    const std::filesystem::path root = host_.game_data_root ? host_.game_data_root() : std::filesystem::path();
    std::vector<ui::ReadyRow> rows;
    // a Games on Demand copy's folder is named by numbers
    rows.push_back({"Game",
                    HoldsGamesOnDemand(root) ? std::string("Rock Band 3 (Games on Demand)")
                                             : rex::string::PathToUTF8(root.filename()),
                    "Change", [this] { Change(View::kFindGame); }});
    rows.push_back({"Version", ui::InUseText(ReadVersionFacts(root, content::CurrentVersionSettings())), "Change",
                    [this] { Change(View::kGameVersion); }});
    if (HasInstrument()) {
        rows.push_back({"Controls", "Instrument connected", "Test", [this] { Open(View::kTestControllers); }});
    } else {
        std::string with(ui::PlayWithName(ui::PlayWithNow(
            {.value = [this](std::string_view setting) { return model_.Value(setting); },
             .changed = [this](std::string_view setting) { return model_.IsChanged(setting); }},
            HasGamepad())));
        if (AsBool(model_.Value("gamepad_auto_strum"))) with += ", auto-strum";
        rows.push_back({"Controls", with, "Change", [this] { Change(View::kPlayWith); }});
    }
    rows.push_back({"Songs",
                    ui::SongsText(songs_->Imported("rb1"), songs_->Imported("rb2"), model_.IsChanged("content_folders")),
                    "Add songs", [this] { Open(View::kSongs); }});
    // until it's there
    if (steam_->Wanted()) {
        rows.push_back({"Steam", steam_->Value() == "Update" ? "Starts band3 from its old folder" : "Not in your library",
                        steam_->Value(), [this] { AddToSteam(); }});
    }
    return rows;
}

std::string LauncherDialog::AddSongFolder(const std::filesystem::path& folder) {
    if (model_.IsLocked("content_folders")) {
        return std::string("The song folders can't be changed here: ") + LockReason(model_.LockOf("content_folders")) +
               ".";
    }
    std::string list = model_.Value("content_folders");
    for (const std::filesystem::path& has : content::ContentFolders(list)) {
        std::error_code ec;
        if (std::filesystem::equivalent(has, folder, ec)) return "band3 already uses this folder.";
    }
    if (!paths::SplitList(list).empty()) list += '|';
    if (!model_.Set("content_folders", list + rex::string::PathToUTF8(folder))) return "The folder couldn't be added.";
    Save();
    return "";
}

void LauncherDialog::Quit() {
    // band3's files are moving: it quits (restarting) once they're in place
    if (IsInstalling()) return;
    if (!HasUnsavedChanges()) {
        if (host_.quit) host_.quit();
        return;
    }
    ShowHub();
    hub_->ShowBox(ui::Box{.title = "Quit without saving?",
                          .lines = {"Your changes haven't been saved."},
                          .options = {"Save and quit", "Quit without saving", "Cancel"},
                          .selected = 2,
                          .cancel = 2,
                          .chosen = [this](int choice) {
                              if (choice == 0 && Save().ok && host_.quit) host_.quit();
                              if (choice == 1 && host_.quit) host_.quit();
                          }});
}

void LauncherDialog::RequestQuit() {
    if (stage_ != Stage::kEditing) return;
    Quit();
}

void LauncherDialog::Pace() {
    using Clock = std::chrono::steady_clock;
    Clock::time_point now = Clock::now();
    if (now >= next_refresh_query_) {
        const double hz = host_.refresh_rate ? host_.refresh_rate() : 0.0;
        refresh_hz_ = hz >= 24.0 ? std::min(hz, 360.0) : 60.0;
        next_refresh_query_ = now + std::chrono::seconds(1);
    }
    const auto period = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>(1.0 / refresh_hz_));
    const Clock::time_point due = last_frame_ + period;
    if (now < due) {
        std::this_thread::sleep_until(due);
        // from when it was due, so oversleeping doesn't slow the next frame
        last_frame_ = due;
    } else {
        last_frame_ = now;
    }
}

void LauncherDialog::OnDraw(ImGuiIO& io) {
    // before the game runs nothing else holds the frame rate down: the SDK
    // waits for the display's vblank only once it presents the game, and not
    // at all without a display (a disconnected remote session)
    Pace();

    ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiStyle sdk_style = style;
    SetScale(ScaleFor(io.DisplaySize));
    ApplyStyle(style, Scale());
    // before anything reads the game this frame: a setting changed here counts at once
    ApplyVersionSettings();
    skin_->Load(host_.game_data_root ? host_.game_data_root() : std::filesystem::path());
    skin_->Poll();
    ui::SetLook(ui::LookFromSetting(REXCVAR_GET(launcher_style)));
    {
        FontScope font(kBodySize);
        if (stage_ == Stage::kEditing && ImGui::IsKeyPressed(ImGuiKey_G, false) && io.KeyCtrl &&
            io.KeyShift) {
            show_gallery_ = !show_gallery_;
        }
        if (stage_ == Stage::kEditing && show_gallery_) {
            device_panel_.Poll(false);
            gallery_->Draw(io, device_panel_.NavPads());
        } else if (stage_ == Stage::kEditing) {
            // the instrument settings restart band3's drivers as they change
            input::ApplyInputSettings();
            // the devices are read only until Play: then they're the game's
            device_panel_.Poll(view_ == View::kTestControllers);
            PollUpdate();
            steam_->Poll();
            if (ask_updates_later_ && view_ == View::kHub && !hub_->CurrentBox()) {
                ask_updates_later_ = false;
                if (model_.Value("update_check") == "ask") StartUpdateCheck(true);
            }
            // the nightlies asked as the launcher opened; another build has
            // something to ask about once the card has found a Deluxe
            if (!update::Checks() && view_ == View::kHub && !hub_->CurrentBox() &&
                model_.Value("update_check") == "ask") {
                StartUpdateCheck(true);
            }
            std::vector<NavPad> pads = device_panel_.NavPads();
            // not over the button test, where the pads' buttons are only shown
            drop_box_.Sync(view_ == View::kTestControllers ? std::nullopt : content::drop::Pending(),
                           [this](const std::vector<std::filesystem::path>& folders) {
                               std::string problem;
                               for (const auto& folder : folders) {
                                   if (std::string why = AddSongFolder(folder); problem.empty()) problem = why;
                               }
                               return problem;
                           });
            const bool asking = drop_box_.Up();
            if (asking) {
                drop_box_.TakeInput(io, pads);
                pads.clear();
            }
            switch (view_) {
            case View::kHub: hub_->Draw(io, pads); break;
            case View::kSettings: screen_->Draw(io, pads, false); break;
            case View::kFindGame: find_->Draw(io, pads); break;
            case View::kGameVersion: version_->Draw(io, pads); break;
            case View::kPlayWith: play_with_->Draw(io, pads); break;
            case View::kReady: ready_->Draw(io, pads); break;
            case View::kSongs: songs_->Draw(io, pads); break;
            case View::kTestControllers: controllers_->Draw(io, pads); break;
            case View::kVideos: videos_->Draw(io, pads, false); break;
            case View::kCharacters: characters_->Draw(io, pads, false); break;
            case View::kPartyItems: party_items_->Draw(io, pads, false); break;
            case View::kReport: report_->Draw(io, pads, false); break;
            }
            if (asking) drop_box_.Draw(io, *skin_);
        } else {
            // nothing of the launcher's records once Play is pressed: the
            // game's own capture opens the microphones
            screen_->CloseMeters();
            device_panel_.StopTest();
            DrawStarting(io);
        }
    }
    style = sdk_style;

    // the frame just drawn shows "Starting" while the runtime is built, which
    // holds up the UI thread for a while; the next one starts the game
    if (stage_ == Stage::kStarting && ++starting_frames_ > 1) {
        stage_ = Stage::kStarted;
        if (host_.start_game) host_.start_game(restart_);
    }
}

void LauncherDialog::DrawStarting(ImGuiIO& io) {
    using namespace ui;
    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##launcher_starting", io, *skin_);
    const auto centred = [&](float y, const TextStyle& style, ImU32 color, std::string_view text) {
        const float w = TextWidth(style, text);
        PaintText(dl, ImVec2(io.DisplaySize.x * 0.5f - w * 0.5f, page.At(0, y).y), style, color, text);
    };
    centred(296, kCaps(64), color::kText, restart_ ? "Restarting band3" : "Starting Rock Band 3");
    const bool kept = save_failed_ || model_.HasUnsavedChanges();
    centred(378, kCaps(22), kept ? color::kWarn : color::kGood,
            kept ? "Playing with unsaved settings" : "Settings saved");
    // a bar: the next frame holds the UI thread while the game is built, so it can't move
    dl->AddRectFilled(page.At(440, 420), page.At(840, 426), IM_COL32(255, 255, 255, 31), Px(3));
    dl->AddRectFilled(page.At(440, 420), page.At(592, 426), color::kYellow, Px(3));
    EndScreen();
}

void LauncherDialog::Play() {
    if (update_job_) return;
    if (install_broken_) {
        ShowInstallBroken();
        return;
    }
    // the folder may have changed since the last check
    const GameDataCheck& check = screen_->GameData(true);
    if (check.ok) {
        Begin();
        return;
    }
    const std::filesystem::path root = host_.game_data_root ? host_.game_data_root() : std::filesystem::path();
    ShowHub();
    hub_->ShowBox(ui::Box{
        .title = ProblemTitle(check.problem),
        .lines = {"Game copy: " + (root.empty() ? std::string("none set") : rex::string::PathToUTF8(root)),
                  DescribeCheck(check)},
        // no Play anyway: without the game it can't run
        .options = {"Set Up Rock Band 3", "Cancel"},
        .cancel = 1,
        .chosen = [this](int choice) {
            if (choice == 0) Pick(ui::HubItem::kFindGame);
        }});
}

void LauncherDialog::Begin() {
    if (stage_ != Stage::kEditing || update_job_ || install_broken_) return;
    // what wasn't saved yet (a game folder found, the startup box) is saved
    // now; a restart reads band3.toml, so a failed save keeps band3 from one
    if (model_.HasUnsavedChanges() && !Save().ok) save_failed_ = true;
    const bool gpu_changed = model_.RendererNeedsRestart();
    const bool audio_changed = audio::OutputChanged();
    restart_ = RestartsForInput({
        .backend_changed = input::InputBackendChanged(),
        .saved = !save_failed_,
        .test_port = REXCVAR_GET(test_port) != 0,
        .gpu_changed = gpu_changed,
        .audio_changed = audio_changed,
    });
    REXLOG_INFO("Launcher: Play{}{}", save_failed_ ? ", without saving" : "",
                !restart_       ? ""
                : gpu_changed   ? ", restarting band3 for the new renderer"
                : audio_changed ? ", restarting band3 for the new audio output"
                                : ", restarting band3 for the new input backend");
    device_panel_.EndTest();
    // the game's starting: the music videos' check stops
    video::SetLauncherShown(false);
    stage_ = Stage::kStarting;
    starting_frames_ = 0;
}

SaveResult LauncherDialog::Save() {
    const SaveResult result = model_.Save(host_.config_path);
    save_failed_ = !result.ok;
    if (!result.ok) {
        REXLOG_ERROR("Launcher: couldn't save {}: {}", rex::string::PathToUTF8(host_.config_path), result.error);
        return result;
    }
    REXLOG_INFO("Launcher: saved {}{}", rex::string::PathToUTF8(host_.config_path),
                result.backed_up ? " (the old file is kept as .bak)" : "");
    return result;
}

}
