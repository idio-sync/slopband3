#include "steam_flow.h"
#include <utility>
#include <SDL3/SDL_misc.h>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include "hub_model.h"
#include "setup_model.h"
#include "src/Net/update_download.h"

namespace band3::launcher::ui {

namespace {

constexpr const char* kAdding = "Adding Rock Band 3 to Steam";
constexpr const char* kSteamsWindow = "steam://open/addnonsteamgame";

}

SteamFlow::SteamFlow(SteamFlowHost host) : host_(std::move(host)) { Refresh(); }

void SteamFlow::Refresh() {
    if (job_) return;
    client_.reset();
    library_.reset();
    if (host_.executable.empty() || steam::InGameMode()) return;
    client_ = steam::FindClient();
    if (!client_) return;
    library_ = steam::OpenLibrary(client_->root, steam::SignedInAccount(), host_.executable);
    if (library_) standing_ = steam::LookAt(*library_);
}

std::string SteamFlow::Value() const {
    if (!library_) return "";
    switch (standing_.shelf) {
    case steam::Shelf::kAdded: return "In your library";
    case steam::Shelf::kMoved: return "Update";
    case steam::Shelf::kUnreadable:
    case steam::Shelf::kNotAdded: break;
    }
    return "Add";
}

bool SteamFlow::Wanted() const {
    return library_ && (standing_.shelf == steam::Shelf::kNotAdded || standing_.shelf == steam::Shelf::kMoved);
}

void SteamFlow::ShowByHand(std::string title, std::vector<std::string> lines) {
    lines.push_back("You can add it manually in Steam: click Browse and select " +
                    rex::string::PathToUTF8(host_.executable) + ".");
    host_.show_box(Box{.title = std::move(title),
                       .lines = std::move(lines),
                       .options = {"Open Steam", "Close"},
                       .selected = 1,
                       .cancel = 1,
                       .chosen = [](int choice) {
                           if (choice == 0) SDL_OpenURL(kSteamsWindow);
                       }});
}

void SteamFlow::Pick() {
    if (job_) return;
    Refresh();
    if (!library_) return;
    if (standing_.shelf == steam::Shelf::kUnreadable) {
        ShowByHand("Couldn't add to Steam",
                   {"Couldn't read Steam's non-Steam games list (" + standing_.problem + "), so nothing was changed."});
        return;
    }
    const bool added = standing_.shelf == steam::Shelf::kAdded;
    const bool moved = standing_.shelf == steam::Shelf::kMoved;
    const bool running = steam::ClientRunning();
    const bool from_steam = running && steam::StartedFromSteam();
    if (added && (from_steam || !standing_.art_missing)) {
        host_.show_box(Box{.title = "In your Steam library",
                           .lines = {"Rock Band 3 is in your Steam library. Manage its name, artwork, or removal "
                                     "directly in Steam."},
                           .options = {"OK"},
                           .cancel = 0});
        return;
    }
    if (from_steam) {
        ShowByHand("Start band3 outside Steam",
                   {"Steam must close to update shortcuts, which may also close band3. Launch band3 directly from "
                    "its folder instead."});
        return;
    }

    Box box{.selected = 1, .cancel = 1};
    std::string verb = "Add";
    const std::string whose = library_->account.empty() ? "your library" : library_->account + "'s library";
    if (added) {
        verb = "Download artwork";
        box.title = "Download Steam artwork?";
        box.lines = {"Rock Band 3 is in " + whose + " but is missing some artwork. band3 can download it from "
                     "SteamGridDB without replacing custom artwork."};
    } else if (moved) {
        verb = "Update";
        box.title = "Update Steam shortcut?";
        box.lines = {"Steam currently points to " + standing_.old_path + ", which no longer exists. Update it to "
                     "launch this band3?"};
    } else {
        box.title = "Add Rock Band 3 to Steam?";
        box.lines = {"Adds Rock Band 3 to " + whose + " with SteamGridDB artwork (~6 MB)."};
    }
    if (running) {
        box.lines.push_back("Steam will restart (active downloads and Steam-launched games will close).");
        verb += " and restart Steam";
    }
    box.options = {verb, "Cancel"};
    box.chosen = [this](int choice) {
        if (choice == 0) Begin();
    };
    host_.show_box(std::move(box));
}

void SteamFlow::Begin() {
    if (job_ || !library_ || !client_) return;
    was_running_ = steam::ClientRunning();
    shown_.reset();
    REXLOG_INFO("Launcher: adding band3 to Steam ({}, Steam {})", rex::string::PathToUTF8(library_->List()),
                was_running_ ? "running" : "closed");
    job_ = std::make_unique<steam::AddJob>(*library_,
                                           steam::AddJob::System{
                                               .download = update::DownloadFile,
                                               .steam_running = steam::ClientRunning,
                                               .close_steam = [client = *client_] { return steam::CloseClient(client); },
                                               .start_steam = [client = *client_] { return steam::StartClient(client); },
                                           },
                                           host_.scratch);
    host_.show_box(Box{.title = kAdding,
                       .lines = {"Downloading artwork"},
                       .options = {"Cancel"},
                       .cancel = 0,
                       .chosen =
                           [this](int) {
                               if (job_) job_->Cancel();
                               // until the thread stops: then Poll closes it
                               host_.show_box(Box{.title = kAdding, .lines = {"Canceling..."}});
                           },
                       .progress = 0.0f});
}

bool SteamFlow::MustFinish() const {
    return job_ && !job_->Done() && job_->At() != steam::AddJob::Stage::kDownloading;
}

void SteamFlow::Poll() {
    if (!job_) return;
    if (!job_->Done()) {
        const steam::AddJob::Stage at = job_->At();
        if (at == steam::AddJob::Stage::kDownloading) {
            Box* box = host_.current_box();
            if (box && box->progress && job_->Total() > 0) {
                box->lines = {"Downloading artwork: " + ProgressText(job_->Bytes(), job_->Total())};
                box->progress = float(double(job_->Bytes()) / double(job_->Total()));
            }
        } else if (shown_ != at) {
            // no choices: Steam is to start again, whatever happens
            host_.show_box(Box{.title = kAdding,
                               .lines = {at == steam::AddJob::Stage::kClosing ? "Waiting for Steam to close"
                                                                              : "Adding to library"}});
        }
        shown_ = at;
        return;
    }
    const steam::AddJob::Result result = job_->Outcome();
    job_.reset();
    Refresh();
    if (host_.changed) host_.changed();
    ShowResult(result);
}

void SteamFlow::ShowResult(const steam::AddJob::Result& result) {
    if (result.cancelled) {
        REXLOG_INFO("Launcher: adding band3 to Steam was cancelled");
        host_.close_box();
        return;
    }
    std::vector<std::string> lines;
    if (!result.error.empty()) {
        REXLOG_WARN("Launcher: couldn't add band3 to Steam: {}", result.error);
        lines = {AsSentence(result.error), "Your Steam library wasn't changed."};
    } else {
        REXLOG_INFO("Launcher: band3 is in the Steam library{}", result.art_missing ? ", without all its artwork" : "");
        lines = {was_running_ ? "Steam is restarting. Look for Rock Band 3 in your library."
                              : "Look for Rock Band 3 in your library when you start Steam."};
        if (result.art_missing) {
            lines.push_back("Some artwork couldn't be downloaded. Retry anytime in Settings > Game > Add to Steam.");
        }
    }
    if (result.start_steam_by_hand) {
        if (result.error.empty()) lines.erase(lines.begin());
        lines.push_back("Steam didn't restart automatically; please reopen it.");
    }
    if (!result.error.empty()) {
        ShowByHand("Couldn't add to Steam", std::move(lines));
        return;
    }
    host_.show_box(Box{.title = "In your Steam library", .lines = std::move(lines), .options = {"OK"}, .cancel = 0});
}

}
