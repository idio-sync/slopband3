#include "game_version_screen.h"
#include <chrono>
#include <utility>
#include <SDL3/SDL_misc.h>
#include <rex/logging/logger.h>
#include "src/Content/game_version.h"
#include "src/Launcher/launcher_style.h"
#include "src/Launcher/setup_facts.h"
#include "src/Net/tu5_download.h"
#include "src/Net/update_notice.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace fs = std::filesystem;
using content::GameVersion;
using content::VersionCandidate;

namespace {

std::string Today() { return update::DateOf(std::chrono::system_clock::now()); }

fs::path VersionsFolder() { return content::CurrentVersionSettings().folder; }

}

GameVersionScreen::GameVersionScreen(Skin& skin, GameVersionHost host)
    : skin_(skin),
      host_(std::move(host)),
      files_(skin, FindGameHost{.use = [this](const fs::path& picked) { return UseFiles(picked); },
                                .back =
                                    [this] {
                                        picking_ = false;
                                        input_.Show();
                                    },
                                .back_label = [] { return std::string("Back to Game version"); }}) {}

void GameVersionScreen::Show() {
    input_.Show();
    picking_ = false;
    // one still adding keeps its box
    if (!job_) box_.Close();
    list_.Reset();
    facts_read_ = false;
}

void GameVersionScreen::RefreshFacts() {
    const fs::path root = host_.game_data_root ? host_.game_data_root() : fs::path();
    const uint64_t revision = content::VersionRevision();
    if (facts_read_ && root == facts_root_ && revision == facts_revision_) return;
    facts_ = ReadVersionFacts(root, content::CurrentVersionSettings());
    facts_root_ = root;
    facts_revision_ = revision;
    facts_read_ = true;
}

void GameVersionScreen::Activate(VersionAction action) {
    if (action == VersionAction::kNone || job_) return;
    if (!ShowsDeluxeNotice(action, facts_.own)) {
        Run(action);
        return;
    }
    box_.Show(Box{.title = content::VersionName(GameVersion::kDeluxe),
                  .lines = DeluxeNotice(),
                  .options = {"I understand", "Back"},
                  .cancel = 1,
                  .chosen = [this, action](int choice) {
                      if (choice == 0) Run(action);
                  }});
}

void GameVersionScreen::Run(VersionAction action) {
    switch (action) {
    case VersionAction::kUseTu5: Choose(content::VersionKey(GameVersion::kTu5)); break;
    case VersionAction::kUseDeluxe: Choose(content::VersionKey(GameVersion::kDeluxe)); break;
    case VersionAction::kUseOwn: Choose("copy"); break;
    case VersionAction::kAddTu5: PickFiles(GameVersion::kTu5); break;
    case VersionAction::kAddDeluxe: PickFiles(GameVersion::kDeluxe); break;
    case VersionAction::kDownloadTu5:
        REXLOG_INFO("Launcher: downloading Title Update 5");
        Start(VersionJob::DownloadAndAdd(update::DownloadTu5, VersionsFolder(), Today()), true);
        break;
    case VersionAction::kDeluxePage:
        if (!SDL_OpenURL(std::string(kDeluxePage).c_str())) {
            box_.Show(Box{.title = "Couldn't open your browser",
                          .lines = {"Deluxe's downloads are at " + std::string(kDeluxePage)},
                          .options = {"OK"},
                          .cancel = 0});
        }
        break;
    case VersionAction::kGoBackDeluxe: {
        const std::string error = content::GoBackToPreviousDeluxe(VersionsFolder());
        if (error.empty()) {
            Choose(content::VersionKey(GameVersion::kDeluxe));
        } else {
            box_.Show(Box{.title = "Couldn't go back", .lines = {error}, .options = {"OK"}, .cancel = 0});
        }
        break;
    }
    case VersionAction::kNone: break;
    }
}

void GameVersionScreen::PickFiles(GameVersion version) {
    asked_ = version;
    picking_ = true;
    files_.Show(FindMode::kVersion, version == GameVersion::kTu5 ? "Title Update 5" : "RB3 Deluxe");
}

std::string GameVersionScreen::UseFiles(const fs::path& picked) {
    const VersionCandidate candidate = content::InspectVersion(picked);
    if (!candidate.error.empty()) return candidate.error;
    picking_ = false;
    input_.Show();
    Consider(candidate);
    return "";
}

void GameVersionScreen::Consider(const VersionCandidate& candidate) {
    if (candidate.version == asked_) {
        WarnUnknown(candidate);
        return;
    }
    // the files say which version they are, not the row picked
    const bool deluxe = candidate.version == GameVersion::kDeluxe;
    std::vector<std::string> lines = {"These files are " + std::string(content::VersionName(candidate.version)) +
                                      "'s, not " + content::VersionName(asked_) + "'s."};
    if (deluxe) {
        for (std::string& line : DeluxeNotice()) lines.push_back(std::move(line));
    }
    box_.Show(Box{.title = content::VersionName(candidate.version),
                  .lines = std::move(lines),
                  .options = {deluxe ? "I understand, use it" : "Use it", "Back"},
                  .selected = 1,
                  .cancel = 1,
                  .chosen = [this, candidate](int choice) {
                      if (choice == 0) WarnUnknown(candidate);
                  }});
}

void GameVersionScreen::WarnUnknown(const VersionCandidate& candidate) {
    if (candidate.known_xex) {
        Start(VersionJob::Add(candidate, VersionsFolder(), Today()), false);
        return;
    }
    box_.Show(Box{.title = "A Deluxe band3 doesn't know",
                  .lines = {"This Deluxe has changed in a way this band3 doesn't know. Look for a newer band3 first."},
                  .options = {"Keep what I have", "Use it anyway"},
                  .cancel = 0,
                  .chosen = [this, candidate](int choice) {
                      if (choice == 1) Start(VersionJob::Add(candidate, VersionsFolder(), Today()), false);
                  }});
}

void GameVersionScreen::Start(std::unique_ptr<VersionJob> job, bool download) {
    job_ = std::move(job);
    downloading_ = download;
    box_.Show(Box{.title = download ? "Downloading Title Update 5" : "Adding the game version",
                  .lines = {download ? "From archive.org" : "Copying its files"},
                  .options = {"Cancel"},
                  .cancel = 0,
                  .chosen =
                      [this](int) {
                          if (job_) job_->Cancel();
                          // until its thread stops: then PollJob closes it
                          box_.Show(Box{.title = "Cancelling\xE2\x80\xA6"});
                      },
                  .progress = 0.0f});
}

void GameVersionScreen::PollJob() {
    if (!job_) return;
    if (!job_->Done()) {
        Box* box = box_.Current();
        if (!box || job_->Cancelled()) return;
        const int64_t total = job_->Total(), bytes = job_->Bytes();
        const bool adding = job_->At() == VersionJob::Stage::kAdding;
        box->lines = {(adding ? "Adding its files: " : "From archive.org: ") + ProgressText(bytes, total)};
        box->progress = total > 0 ? float(double(bytes) / double(total)) : 0.0f;
        return;
    }
    const std::unique_ptr<VersionJob> done = std::move(job_);
    box_.Close();
    if (done->Error().empty()) {
        REXLOG_INFO("Launcher: added {}", content::VersionName(done->Version()));
        Choose(content::VersionKey(done->Version()));
        return;
    }
    if (done->Cancelled()) return;
    REXLOG_WARN("Launcher: couldn't add a game version: {}", done->Error());
    if (downloading_) {
        box_.Show(Box{.title = "Couldn't download it",
                      .lines = {done->Error()},
                      .options = {"Try again", "Use a .zip or folder I have", "Cancel"},
                      .cancel = 2,
                      .chosen = [this](int choice) {
                          if (choice == 0) Run(VersionAction::kDownloadTu5);
                          if (choice == 1) Run(VersionAction::kAddTu5);
                      }});
    } else {
        box_.Show(Box{.title = "Couldn't add it",
                      .lines = {done->Error(), "What you had is as it was."},
                      .options = {"OK"},
                      .cancel = 0});
    }
}

void GameVersionScreen::Choose(const std::string& value) {
    const std::string problem = host_.choose ? host_.choose(value) : std::string();
    if (problem.empty()) return;
    box_.Show(Box{.title = "Not ready to play yet", .lines = {problem}, .options = {"OK"}, .cancel = 0});
}

void GameVersionScreen::Handle(Action action) {
    if (box_.Up()) {
        box_.Handle(action);
        return;
    }
    const std::vector<VersionRow> rows = VersionRows(facts_);
    std::vector<ListItem> items;
    for (const VersionRow& r : rows) {
        items.push_back({.kind = r.action == VersionAction::kNone ? ListItem::Kind::kBand : ListItem::Kind::kRow});
    }
    switch (action) {
    case Action::kUp:
    case Action::kDown: list_.Move(items, action == Action::kUp ? -1 : 1); break;
    case Action::kSelect:
        if (const int at = list_.Selected(items); at >= 0) Activate(rows[size_t(at)].action);
        break;
    case Action::kBack:
        if (host_.back) host_.back();
        break;
    default: break;
    }
}

void GameVersionScreen::DrawPanelText(ImDrawList* dl, const Page& page, VersionAction action) const {
    PanelText panel(dl, page, skin_);
    const ImU32 body = color::kBody, muted = color::kMuted;
    const auto problem = [&](const std::optional<VersionFacts::Added>& added) {
        if (!added || added->problem.empty()) return;
        panel.Gap(10);
        panel.Para("The one you added can't be used. " + added->problem + " Add it again to replace it.", color::kBad);
    };
    switch (action) {
    case VersionAction::kUseTu5:
    case VersionAction::kDownloadTu5:
    case VersionAction::kAddTu5:
        panel.Heading("Title Update 5");
        panel.Para("Rock Band 3 as Harmonix last updated it.", body);
        panel.Gap(10);
        if (action == VersionAction::kDownloadTu5) {
            panel.Para("Downloads 17 MB from archive.org, checks it, and adds it.", body);
        } else if (action == VersionAction::kAddTu5) {
            panel.Para("A .zip or a folder with its three files: default.xex, and patch_xbox.hdr and patch_xbox_0.ark "
                       "in a folder named gen.",
                       body);
        }
        problem(facts_.tu5);
        break;
    case VersionAction::kUseDeluxe:
    case VersionAction::kAddDeluxe:
    case VersionAction::kDeluxePage:
    case VersionAction::kGoBackDeluxe:
        panel.Heading("Rock Band 3 Deluxe");
        panel.Para("A mod of Rock Band 3 by MiloHax. You download it yourself.", body);
        panel.Gap(10);
        if (action == VersionAction::kAddDeluxe) {
            panel.Para("Pick " + std::string(kDeluxeFile) + " as you downloaded it, or a folder it was unpacked to.", body);
            if (facts_.deluxe) {
                panel.Gap(8);
                panel.Para("The Deluxe you have now is kept, so you can go back to it.", muted);
            }
        } else if (action == VersionAction::kDeluxePage) {
            panel.Para("Opens its releases in your browser. The file to get is " + std::string(kDeluxeFile) + ".", body);
        } else if (action == VersionAction::kGoBackDeluxe) {
            panel.Para("Puts back the Deluxe you had before the last one you added. The two change places.", body);
        }
        problem(facts_.deluxe);
        break;
    case VersionAction::kUseOwn:
        panel.Heading("Your copy's own files");
        panel.Para("Your copy already has a version band3 can run in it: play that one, with nothing over it.", body);
        break;
    case VersionAction::kNone: break;
    }
}

void GameVersionScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    if (picking_) {
        files_.Draw(io, pads);
        return;
    }
    PollJob();
    RefreshFacts();
    for (const Action a : input_.Read(pads)) Handle(a);
    RefreshFacts();

    const std::vector<VersionRow> rows = VersionRows(facts_);
    std::vector<ListItem> items;
    for (const VersionRow& r : rows) {
        const bool band = r.action == VersionAction::kNone;
        const bool use = r.action == VersionAction::kUseTu5 || r.action == VersionAction::kUseDeluxe ||
                         r.action == VersionAction::kUseOwn;
        items.push_back({.kind = band ? ListItem::Kind::kBand : ListItem::Kind::kRow,
                         .label = r.label,
                         .value = band                                      ? r.status
                                  : use                                     ? "Use"
                                  : r.action == VersionAction::kDownloadTu5 ? "Download"
                                  : r.action == VersionAction::kGoBackDeluxe ? "Go back"
                                                                             : "Open",
                         .action = !band});
    }
    const int at = list_.Selected(items);

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##game_version", io, skin_);
    DrawTitle(dl, page.At(70, 14), "Game version");
    DrawStrip(dl, page.At(0, 96), page.At(890, 132), skin_);
    PaintText(dl, page.At(40, 100), kCaps(text::kStrip), color::kStripText,
              facts_.in_use ? "In use: " + InUseText(facts_)
                            : std::string("band3 needs one of these to play your copy"),
              Px(840));
    const int clicked = list_.Draw(dl, page, io, input_, skin_, items, !box_.Up());
    DrawPanelText(dl, page, at < 0 ? VersionAction::kNone : rows[size_t(at)].action);

    const HelpItem help[] = {{HelpButton::kA, "Select"},
                             {HelpButton::kB, box_.Up()          ? std::string("Cancel")
                                              : host_.back_label ? host_.back_label()
                                                                 : std::string("Back")}};
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false,
                                    skin_);
    if (box_.Up()) {
        box_.Draw(dl, io, skin_, input_, hovered);
    } else if (clicked >= 0) {
        Activate(rows[size_t(clicked)].action);
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

}
