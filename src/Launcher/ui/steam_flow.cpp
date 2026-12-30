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
    lines.push_back("You can add it in Steam's own window: choose Browse there, then " +
                    rex::string::PathToUTF8(host_.executable) + ".");
    host_.show_box(Box{.title = std::move(title),
                       .lines = std::move(lines),
                       .options = {"Open Steam's window", "Close"},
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
        ShowByHand("Can't add it to Steam",
                   {"band3 can't read Steam's list of added games (" + standing_.problem + "), so it won't change it."});
        return;
    }
    const bool added = standing_.shelf == steam::Shelf::kAdded;
    const bool moved = standing_.shelf == steam::Shelf::kMoved;
    const bool running = steam::ClientRunning();
    const bool from_steam = running && steam::StartedFromSteam();
    if (added && (from_steam || !standing_.art_missing)) {
        host_.show_box(Box{.title = "In your Steam library",
                           .lines = {"Steam lists this band3 as Rock Band 3. To take it out, or change its name or "
                                     "artwork, use Steam."},
                           .options = {"OK"},
                           .cancel = 0});
        return;
    }
    if (from_steam) {
        ShowByHand("Start band3 outside Steam", {"Steam has to be closed for this, and that could close band3 too, as "
                                                 "Steam started it. Start band3 from its folder instead."});
        return;
    }

    Box box{.selected = 1, .cancel = 1};
    std::string verb = "Add";
    const std::string whose = library_->account.empty() ? "your library" : library_->account + "'s library";
    if (added) {
        verb = "Get artwork";
        box.title = "Get its artwork?";
        box.lines = {"Rock Band 3 is in " + whose + ", without some of its artwork. band3 downloads that from "
                     "SteamGridDB. Artwork you've chosen stays."};
    } else if (moved) {
        verb = "Update";
        box.title = "Update it in Steam?";
        box.lines = {"Steam starts Rock Band 3 from " + standing_.old_path + ", which is gone. It will start this "
                     "band3 instead."};
    } else {
        box.title = "Add Rock Band 3 to Steam?";
        box.lines = {"It's added to " + whose + ", with artwork downloaded from SteamGridDB (about 6 MB)."};
    }
    if (running) {
        box.lines.push_back("Steam has to restart, which stops its downloads and closes games started from it.");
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
                       .lines = {"Downloading the artwork"},
                       .options = {"Cancel"},
                       .cancel = 0,
                       .chosen =
                           [this](int) {
                               if (job_) job_->Cancel();
                               // until the thread stops: then Poll closes it
                               host_.show_box(Box{.title = kAdding, .lines = {"Cancelling\xE2\x80\xA6"}});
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
                box->lines = {"Downloading the artwork: " + ProgressText(job_->Bytes(), job_->Total())};
                box->progress = float(double(job_->Bytes()) / double(job_->Total()));
            }
        } else if (shown_ != at) {
            // no choices: Steam is to start again, whatever happens
            host_.show_box(Box{.title = kAdding,
                               .lines = {at == steam::AddJob::Stage::kClosing ? "Waiting for Steam to close"
                                                                              : "Adding it to your library"}});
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
        lines = {AsSentence(result.error), "Your Steam library is as it was."};
    } else {
        REXLOG_INFO("Launcher: band3 is in the Steam library{}", result.art_missing ? ", without all its artwork" : "");
        lines = {was_running_ ? "Steam is starting again. Look for Rock Band 3 in your library."
                              : "Look for Rock Band 3 in your library when you start Steam."};
        if (result.art_missing) {
            lines.push_back("Some of its artwork couldn't be downloaded. Settings > Game > Add to Steam gets it later.");
        }
    }
    if (result.start_steam_by_hand) {
        if (result.error.empty()) lines.erase(lines.begin());
        lines.push_back("Steam didn't start again by itself, so start it yourself.");
    }
    if (!result.error.empty()) {
        ShowByHand("Couldn't add it to Steam", std::move(lines));
        return;
    }
    host_.show_box(Box{.title = "In your Steam library", .lines = std::move(lines), .options = {"OK"}, .cancel = 0});
}

}
