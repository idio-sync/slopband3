#include "game_version_screen.h"
#include <algorithm>
#include <chrono>
#include <utility>
#include <SDL3/SDL_misc.h>
#include <rex/logging/logger.h>
#include "src/Content/game_copy.h"
#include "src/Content/game_version.h"
#include "src/Content/tu5_xex.h"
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

using Downloads = std::vector<VersionJob::Downloader>;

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
                                .back_label = [] { return std::string("Back"); }}) {}

void GameVersionScreen::Show() {
    input_.Show();
    picking_ = false;
    // one still adding keeps its box
    if (!job_) box_.Close();
    board_.Reset();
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
        Start(VersionJob::DownloadAndAdd(facts_.disc_xex ? Downloads{update::DownloadTu5Package, update::DownloadTu5}
                                                         : Downloads{update::DownloadTu5},
                                         VersionsFolder(), Today(), Base()),
              true);
        break;
    case VersionAction::kDeluxePage:
        if (!SDL_OpenURL(std::string(kDeluxePage).c_str())) {
            box_.Show(Box{.title = "Couldn't open browser",
                          .lines = {"Download Rock Band 3 Deluxe at " + std::string(kDeluxePage)},
                          .options = {"OK"},
                          .cancel = 0});
        }
        break;
    case VersionAction::kGoBackDeluxe: {
        const std::string error = content::GoBackToPreviousDeluxe(VersionsFolder());
        if (error.empty()) {
            Choose(content::VersionKey(GameVersion::kDeluxe));
        } else {
            box_.Show(Box{.title = "Couldn't restore previous version", .lines = {error}, .options = {"OK"}, .cancel = 0});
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

content::UpdateBase GameVersionScreen::Base() const {
    const fs::path root = host_.game_data_root ? host_.game_data_root() : fs::path();
    return {content::OpenGameCopy(root).files, content::MakeTu5Xex};
}

std::string GameVersionScreen::UseFiles(const fs::path& picked) {
    const VersionCandidate candidate = content::InspectVersion(picked, Base());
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
    std::vector<std::string> lines = {"These files are for " + std::string(content::VersionName(candidate.version)) +
                                      ", not " + content::VersionName(asked_) + "."};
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
    box_.Show(Box{.title = "Unrecognized Deluxe build",
                  .lines = {"This build is newer than what band3 was tested with and may not work. "
                            "Check for a band3 update first."},
                  .options = {"Keep current", "Use anyway"},
                  .cancel = 0,
                  .chosen = [this, candidate](int choice) {
                      if (choice == 1) Start(VersionJob::Add(candidate, VersionsFolder(), Today()), false);
                  }});
}

void GameVersionScreen::Start(std::unique_ptr<VersionJob> job, bool download) {
    job_ = std::move(job);
    downloading_ = download;
    box_.Show(Box{.title = download ? "Downloading Title Update 5" : "Adding game version",
                  .lines = {download ? "From archive.org" : "Copying files"},
                  .options = {"Cancel"},
                  .cancel = 0,
                  .chosen =
                      [this](int) {
                          if (job_) job_->Cancel();
                          // until its thread stops: then PollJob closes it
                          box_.Show(Box{.title = "Canceling..."});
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
        box->lines = {(adding ? "Adding files: " : "From archive.org: ") + ProgressText(bytes, total)};
        box->progress = total > 0 ? float(double(bytes) / double(total)) : 0.0f;
        return;
    }
    const std::unique_ptr<VersionJob> done = std::move(job_);
    box_.Close();
    for (const std::string& why : done->PassedOver()) REXLOG_WARN("Launcher: used the other download: {}", why);
    if (done->Error().empty()) {
        REXLOG_INFO("Launcher: added {}", content::VersionName(done->Version()));
        Choose(content::VersionKey(done->Version()));
        return;
    }
    if (done->Cancelled()) return;
    REXLOG_WARN("Launcher: couldn't add a game version: {}", done->Error());
    if (downloading_) {
        box_.Show(Box{.title = "Download failed",
                      .lines = {done->Error()},
                      .options = {"Try again", "Use existing files", "Cancel"},
                      .cancel = 2,
                      .chosen = [this](int choice) {
                          if (choice == 0) Run(VersionAction::kDownloadTu5);
                          if (choice == 1) Run(VersionAction::kAddTu5);
                      }});
    } else {
        box_.Show(Box{.title = "Couldn't add version",
                      .lines = {done->Error(), "Nothing was changed."},
                      .options = {"OK"},
                      .cancel = 0});
    }
}

void GameVersionScreen::Choose(const std::string& value) {
    const std::string problem = host_.choose ? host_.choose(value) : std::string();
    if (problem.empty()) return;
    box_.Show(Box{.title = "Not ready to play yet", .lines = {problem}, .options = {"OK"}, .cancel = 0});
}

namespace {

struct Panel {
    Rect at;
    std::string title, status;
    GameVersion version = GameVersion::kTu5;
    bool own = false;
};
struct Layout {
    std::vector<Panel> panels;
    std::vector<Card> cards;
    std::vector<VersionAction> actions;  // each card's
};

// a panel each for the versions, side by side, and one under them for the
// copy's own files: the first thing to do in each is its button, the rest
// links. Getting Deluxe takes two, its page and then the file: both buttons.
Layout LayOut(const std::vector<VersionRow>& rows) {
    constexpr float kTop = 196, kWide = 580, kFoot = 18;
    Layout out;
    float y = 0, bottom = kTop;
    bool first = false;
    VersionAction before = VersionAction::kNone;
    for (const VersionRow& r : rows) {
        if (r.action == VersionAction::kNone) {
            const size_t n = out.panels.size();
            Panel p{.title = r.label, .status = r.status};
            const float x = n == 1 ? 660.0f : 40.0f;
            if (n == 1) p.version = GameVersion::kDeluxe;
            p.own = n == 2;
            p.at = {x, p.own ? bottom + 14 : kTop, x + kWide, p.own ? bottom + 14 + 52 : bottom};
            y = p.at.y0 + (p.own ? 50 : 146);
            first = !p.own;
            out.panels.push_back(std::move(p));
            continue;
        }
        const Rect in = out.panels.back().at;
        const bool button = first || (r.action == VersionAction::kAddDeluxe && before == VersionAction::kDeluxePage);
        const float height = button ? 52.0f : 36.0f;
        out.cards.push_back({.id = std::to_string(int(r.action)),
                             .look = button ? Card::Look::kButton : Card::Look::kLink,
                             .at = button ? Rect{in.x0 + 20, y, in.x1 - 20, y + height}
                                         : Rect{in.x0 + 12, y, in.x0 + 372, y + height},
                             .title = r.label});
        out.actions.push_back(r.action);
        // as tall as what's in them, the versions' the same
        if (out.panels.back().own) {
            out.panels.back().at.y1 = y + height + kFoot;
        } else {
            bottom = std::max(bottom, y + height + kFoot);
            for (Panel& p : out.panels) p.at.y1 = bottom;
        }
        y += height + (button ? 10 : 2);
        first = false;
        before = r.action;
    }
    return out;
}

}

void GameVersionScreen::Handle(Action action) {
    if (box_.Up()) {
        box_.Handle(action);
        return;
    }
    const Layout layout = LayOut(VersionRows(facts_));
    switch (action) {
    case Action::kUp:
    case Action::kDown:
    case Action::kLeft:
    case Action::kRight: board_.Move(layout.cards, action); break;
    case Action::kSelect:
        if (const int at = board_.Selected(layout.cards); at >= 0) Activate(layout.actions[size_t(at)]);
        break;
    case Action::kBack:
        if (host_.back) host_.back();
        break;
    default: break;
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

    const Layout layout = LayOut(VersionRows(facts_));
    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##game_version", io, skin_);
    DrawSetupHeader(dl, page, skin_, "Game version", host_.steps ? host_.steps() : std::nullopt,
                    "In use: " + InUseText(facts_));
    DrawPageText(dl, page, 40, 152, 1200,
                 facts_.in_use ? "You can add both versions and switch between them here."
                               : "Your copy needs an update before band3 can run it. Pick one below (you can switch "
                                 "anytime in Settings).",
                 color::kBody);
    for (const Panel& p : layout.panels) {
        const ImVec2 min = page.At(p.at.x0, p.at.y0), max = page.At(p.at.x1, p.at.y1);
        DrawPanel(dl, min, max, skin_);
        const float x = p.at.x0 + 22, width = p.at.x1 - p.at.x0 - 44;
        const float status = TextWidth(kPlain(text::kBody), p.status);
        PaintText(dl, page.At(x, p.at.y0 + 18), kCaps(text::kPanelHeading), color::kText, p.title,
                  Px(width) - status - Px(12));
        const auto& added = p.version == GameVersion::kDeluxe ? facts_.deluxe : facts_.tu5;
        const bool broken = !p.own && added && !added->problem.empty();
        PaintText(dl, ImVec2(max.x - Px(22) - status, page.At(0, p.at.y0 + 22).y), kPlain(text::kBody),
                  broken ? color::kBad : color::kGood, p.status);
        if (p.own) continue;
        const bool deluxe = p.version == GameVersion::kDeluxe;
        const auto news = deluxe && !broken && host_.newer_deluxe ? host_.newer_deluxe(DeluxeCommit(facts_)) : std::nullopt;
        DrawPageText(dl, page, x, p.at.y0 + 58, width,
                     broken ? "Can't be used: " + added->problem + " Add it again to replace it."
                     : news ? DeluxeNewsText(*news) + " Download " + std::string(kDeluxeFile) +
                                  " from their page, then add it here."
                     : !deluxe
                         ? "Final official update from Harmonix, downloaded automatically from archive.org."
                         : "Community mod by MiloHax. Download " + std::string(kDeluxeFile) +
                               " from their page, then add it here (no need to unzip).",
                     broken ? color::kBad : color::kBody);
    }
    const int clicked = board_.Draw(dl, page, io, input_, skin_, layout.cards, !box_.Up());

    const HelpItem help[] = {{HelpButton::kA, "Select"},
                             {HelpButton::kB, box_.Up()          ? std::string("Cancel")
                                              : host_.back_label ? host_.back_label()
                                                                 : std::string("Back")}};
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false,
                                    skin_);
    if (box_.Up()) {
        box_.Draw(dl, io, skin_, input_, hovered);
    } else if (clicked >= 0) {
        Activate(layout.actions[size_t(clicked)]);
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

}
