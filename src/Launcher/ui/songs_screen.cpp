#include "songs_screen.h"
#include <algorithm>
#include <utility>
#include "src/sdk_compat/filesystem.h"
#include "src/Launcher/launcher_style.h"
#include "setup_model.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

constexpr const char* kOpen = "open";
constexpr const char* kFolder = "folder";
constexpr const char* kChoose = "choose";
constexpr const char* kDone = "done";

constexpr float kLeft = 40, kMiddle = 620, kSecond = 660, kRight = 1240;
constexpr float kHeads = 194, kTop = 226, kTall = 134, kGap = 10;

std::string GameId(int game) { return "rb" + std::to_string(game); }

}

SongsScreen::SongsScreen(Skin& skin, SongsScreenHost host)
    : skin_(skin),
      host_(std::move(host)),
      folders_(skin, FindGameHost{
                         .use =
                             [this](const std::filesystem::path& folder) {
                                 std::string problem = host_.add_folder ? host_.add_folder(folder) : std::string();
                                 if (problem.empty()) {
                                     picking_ = false;
                                     input_.Show();
                                     Note("Added " + ShownPath(folder), true);
                                 }
                                 return problem;
                             },
                         .back =
                             [this] {
                                 picking_ = false;
                                 input_.Show();
                             },
                         .steps = [this] { return host_.steps ? host_.steps() : std::nullopt; },
                     }),
      import_(ImportHost()) {}

ContentImportHost SongsScreen::ImportHost() {
    ContentImportHost import = host_.import;
    import.songs_only = true;
    import.show_box = [this](Box box) { box_.Show(std::move(box)); };
    import.current_box = [this] { return box_.Current(); };
    import.close_box = [this] { box_.Close(); };
    import.note = [this](std::string text, bool good) { Note(std::move(text), good); };
    import.pick_folder = [this] { picker_.Start("folder", ""); };
    import.pick_file = [this] { picker_.StartFile("file"); };
    import.open_log = [](const std::filesystem::path& path) { OpenFolder(path); };
    return import;
}

void SongsScreen::Show() {
    input_.Show();
    board_.Reset();
    picking_ = false;
    note_.clear();
    // Settings may have imported something since
    import_.Reread();
    if (host_.search) host_.search();
}

bool SongsScreen::Imported(std::string_view game) {
    import_.Reread();
    import_.Refresh();
    return import_.HasSongs(game);
}

void SongsScreen::Note(std::string text, bool good) {
    note_ = std::move(text);
    note_good_ = good;
}

std::vector<OlderCopy> SongsScreen::Copies() const {
    std::vector<OlderCopy> copies;
    for (OlderCopy& copy : host_.older ? host_.older() : std::vector<OlderCopy>()) {
        if (std::ranges::find(copies, copy.game, &OlderCopy::game) == copies.end()) copies.push_back(std::move(copy));
    }
    std::ranges::sort(copies, {}, &OlderCopy::game);
    return copies;
}

std::vector<Card> SongsScreen::Cards(const std::vector<OlderCopy>& copies) {
    std::vector<Card> cards;
    cards.push_back({.id = kOpen,
                     .at = {kLeft, kTop, kMiddle, kTop + kTall},
                     .title = "Songs folder",
                     .text = "Copy your DLC and custom songs into this folder.",
                     .action = "Open folder"});
    cards.push_back({.id = kFolder,
                     .at = {kLeft, kTop + kTall + kGap, kMiddle, kTop + kTall * 2 + kGap},
                     .title = "Another folder",
                     .text = "Use a folder that already has your songs in it.",
                     .action = "Choose folder"});
    float y = kTop;
    for (const OlderCopy& copy : copies) {
        std::error_code ec;
        const bool imported = import_.HasSongs(GameId(copy.game));
        cards.push_back({.id = GameId(copy.game),
                         .at = {kSecond, y, kRight, y + kTall},
                         .title = "Rock Band " + std::to_string(copy.game),
                         .text = std::filesystem::is_directory(copy.path, ec) ? "Games on Demand" : "Disc image",
                         .path = ShownPath(copy.path),
                         .action = imported ? "" : "Import songs",
                         .mark = imported ? "Imported" : ""});
        y += kTall + kGap;
    }
    cards.push_back({.id = kChoose,
                     .look = Card::Look::kLine,
                     .at = {kSecond, y, kRight, y + 74},
                     .title = copies.empty() ? "Choose a copy" : "Choose another copy",
                     .text = "An .iso, a Games on Demand copy or an extracted folder"});
    cards.push_back(
        {.id = kDone, .look = Card::Look::kButton, .at = {kSecond, 598, kRight, 650}, .title = "Done"});
    return cards;
}

void SongsScreen::Activate(const std::string& id) {
    if (id == kDone) {
        import_.ConfirmLeaveWhileRunning([this] {
            if (host_.back) host_.back();
        });
        return;
    }
    note_.clear();
    if (id == kOpen) {
        const std::string problem = host_.open_songs ? host_.open_songs() : std::string();
        if (!problem.empty()) Note(problem, false);
    } else if (id == kFolder) {
        picking_ = true;
        folders_.Show(FindMode::kSongs);
    } else if (import_.IsRunning()) {
        // its progress
        import_.AddCopy();
    } else if (id == kChoose) {
        import_.AddCopy();
    } else {
        for (const OlderCopy& copy : Copies()) {
            if (GameId(copy.game) == id) import_.Picked(copy.path);
        }
    }
}

void SongsScreen::Handle(Action action) {
    if (box_.Up()) {
        box_.Handle(action);
        return;
    }
    const std::vector<Card> cards = Cards(Copies());
    switch (action) {
    case Action::kUp:
    case Action::kDown:
    case Action::kLeft:
    case Action::kRight: board_.Move(cards, action); break;
    case Action::kSelect:
        if (const int at = board_.Selected(cards); at >= 0) Activate(cards[size_t(at)].id);
        break;
    case Action::kBack: Activate(kDone); break;
    case Action::kPlay:
        import_.ConfirmLeaveWhileRunning([this] {
            if (host_.play) host_.play();
        });
        break;
    default: break;
    }
}

void SongsScreen::TakeWindowPick() {
    const auto answer = picker_.Take();
    if (!answer) return;
    if (!answer->error.empty()) Note("The window didn't open: " + answer->error, false);
    else if (answer->folder) import_.Picked(rex::string::to_path(*answer->folder));
}

void SongsScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    import_.Refresh();
    if (picking_) {
        folders_.Draw(io, pads);
        return;
    }
    TakeWindowPick();
    for (const Action a : input_.Read(pads)) Handle(a);

    const std::vector<Card> cards = Cards(Copies());
    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##songs", io, skin_);
    DrawSetupHeader(dl, page, skin_, "More songs", host_.steps ? host_.steps() : std::nullopt);
    DrawPageText(dl, page, kLeft, 152, kRight - kLeft, "You can skip this and add songs later in Settings.",
                 color::kBody);
    DrawPageText(dl, page, kLeft, kHeads, kMiddle - kLeft, "DLC and custom songs", color::kMuted);
    DrawPageText(dl, page, kSecond, kHeads, kRight - kSecond,
                 host_.searching && host_.searching() ? "Rock Band 1 and 2 (searching this PC...)" : "Rock Band 1 and 2",
                 color::kMuted);
    const int clicked = board_.Draw(dl, page, io, input_, skin_, cards, !box_.Up());
    const bool running = import_.IsRunning();
    const std::string note = running ? import_.ProgressSummary() : note_;
    if (!note.empty()) {
        DrawPageText(dl, page, kLeft, 520, kMiddle - kLeft, note,
                     running ? color::kText : note_good_ ? color::kGood : color::kBad);
    }
    DrawPageText(dl, page, kLeft, 600, kMiddle - kLeft,
                 "Settings > Content Import can also bring over venues, characters and sounds.", color::kMuted);

    const HelpItem help[] = {{HelpButton::kA, "Select"}, {HelpButton::kB, box_.Up() ? "Cancel" : "Back"}};
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false,
                                    skin_);
    if (box_.Up()) {
        box_.Draw(dl, io, skin_, input_, hovered);
    } else if (clicked >= 0) {
        Activate(cards[size_t(clicked)].id);
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

}
