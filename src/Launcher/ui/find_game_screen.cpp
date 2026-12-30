#include "find_game_screen.h"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <SDL3/SDL_filesystem.h>
#include "src/sdk_compat/filesystem.h"
#include "src/Content/version_install.h"
#include "src/Launcher/game_search.h"
#include "src/Launcher/launcher_style.h"
#include "hub_model.h"
#include "setup_model.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace fs = std::filesystem;

struct FindGameScreen::Search {
    std::atomic<bool> stop{false};
    // how many folders it has looked in so far
    std::atomic<size_t> looked_in{0};
    std::mutex mutex;
    bool done = false;
    FoundCopies found;
};

namespace {

using Kind = ListItem::Kind;

ListItem Band(std::string label) { return {.kind = Kind::kBand, .label = std::move(label)}; }
ListItem Note(std::string label) { return {.kind = Kind::kNote, .label = std::move(label)}; }
ListItem Opens(std::string label) { return {.label = std::move(label), .value = "Open", .action = true}; }
ListItem Found(std::string label, const char* what) { return {.label = std::move(label), .value = what, .on = true}; }

constexpr const char* kImage = "Disc image";
constexpr const char* kOnDemand = "Games on Demand";
constexpr const char* kExtracted = "Extracted";
constexpr const char* kUnzip = "Unzip first";

// the page: the copies found on the left, the other ways to one on the right
constexpr float kLeft = 40, kMiddle = 620, kSecond = 660, kRight = 1240;
constexpr float kHeads = 194, kTop = 226, kBottom = 650;

fs::path FromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

fs::path DownloadsFolder() {
    const char* folder = SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS);
    return folder ? FromUtf8(folder) : fs::path();
}

// a path in a row or a heading: its last folders, and the file, when it's too long
std::string RowPath(const fs::path& path) {
    return ShortPath(ShownPath(path), Px(600), [](std::string_view s) { return TextWidth(kPlain(text::kRow), s); });
}

std::string Count(size_t n, const char* one, const char* more) {
    return Thousands(n) + " " + (n == 1 ? one : more);
}

}

FindGameScreen::FindGameScreen(Skin& skin, FindGameHost host) : skin_(skin), host_(std::move(host)) {}

FindGameScreen::~FindGameScreen() {
    if (search_) search_->stop = true;
}

void FindGameScreen::Show(FindMode mode, std::string title) {
    input_.Show();
    box_.Close();
    mode_ = mode;
    title_ = std::move(title);
    problem_.clear();
    drives_ = false;
    board_.Reset();
    roots_ = SearchRoots();
    root_names_.clear();
    for (const fs::path& root : roots_) root_names_.push_back(DescribeRoot(root));
    downloads_ = DownloadsFolder();
    Open(std::nullopt);
    if (mode_ == FindMode::kCopy || mode_ == FindMode::kFolder) StartSearch();
}

void FindGameScreen::SearchOnce() {
    if (search_) return;
    if (roots_.empty()) roots_ = SearchRoots();
    StartSearch();
}

bool FindGameScreen::Searching() const {
    if (!search_) return false;
    std::lock_guard lock(search_->mutex);
    return !search_->done;
}

std::vector<OlderCopy> FindGameScreen::Older() const {
    if (!search_) return {};
    std::lock_guard lock(search_->mutex);
    return search_->found.older;
}

void FindGameScreen::StartSearch() {
    if (search_) search_->stop = true;
    search_ = std::make_shared<Search>();
    std::thread([search = search_, roots = roots_] {
        FoundCopies found;
        // a throw on a detached thread ends the whole program, with no log
        try {
            found = FindGameCopies(roots, SearchLimits{}, &search->stop, &search->looked_in);
        } catch (const std::exception&) {
        }
        std::lock_guard lock(search->mutex);
        search->found = std::move(found);
        search->done = true;
    }).detach();
}

void FindGameScreen::Open(std::optional<fs::path> folder) {
    folder_ = std::move(folder);
    listing_.clear();
    list_.Reset();
    if (!folder_) return;
    const bool version = mode_ == FindMode::kVersion;
    if (mode_ == FindMode::kSongs) {
        for (fs::path& child : ListFolders(*folder_)) {
            listing_.push_back({Item::kOpen, Opens(rex::string::PathToUTF8(child.filename())), std::move(child)});
        }
        return;
    }
    for (fs::path& child : ListFolders(*folder_)) {
        const std::string name = rex::string::PathToUTF8(child.filename());
        if (version && HoldsVersion(child)) {
            listing_.push_back({Item::kUse, Found(name, "Game version"), std::move(child)});
        } else if (!version && HoldsGamesOnDemand(child)) {
            listing_.push_back({Item::kUse, Found(name, kOnDemand), std::move(child)});
        } else if (!version && HoldsGame(child)) {
            listing_.push_back({Item::kUse, Found(name, kExtracted), std::move(child)});
        } else {
            listing_.push_back({Item::kOpen, Opens(name), std::move(child)});
        }
    }
    // an extracted folder's list has the .iso files too: it's as good a copy
    for (fs::path& file : ListFiles(*folder_, version ? ".zip" : ".iso")) {
        const std::string name = rex::string::PathToUTF8(file.filename());
        listing_.push_back({Item::kUse,
                            {.label = name, .value = version ? "Zip" : kImage, .on = version || NamedLikeRockBand3(file)},
                            std::move(file)});
    }
    if (version) {
        for (fs::path& file : content::TitleUpdatesIn(*folder_)) {
            const std::string name = rex::string::PathToUTF8(file.filename());
            listing_.push_back({Item::kUse, Found(name, "Title update"), std::move(file)});
        }
        return;
    }
    for (fs::path& file : ListPacked(*folder_)) {
        listing_.push_back({Item::kPacked,
                            {.label = rex::string::PathToUTF8(file.filename()), .value = kUnzip},
                            std::move(file)});
    }
}

void FindGameScreen::AddFolder(std::vector<Item>& out) const {
    out.push_back({Item::kText, Band(RowPath(*folder_))});
    if (mode_ == FindMode::kSongs) {
        out.push_back({Item::kUse, {.label = "Use this folder", .value = "Use", .action = true}, *folder_});
    }
    out.push_back({Item::kUp, {.label = "Up a level"}});
    out.insert(out.end(), listing_.begin(), listing_.end());
    if (listing_.empty() && mode_ != FindMode::kSongs) {
        out.push_back({Item::kText, Note(mode_ == FindMode::kVersion ? "No folders or .zip files in here"
                                                                     : "No folders or .iso files in here")});
    }
}

void FindGameScreen::AddTop(std::vector<Item>& out) const {
    if (ShowsCards()) {
        size_t extracted = 0;
        if (search_) {
            std::lock_guard lock(search_->mutex);
            const FoundCopies& found = search_->found;
            for (const fs::path& path : found.disc_images) out.push_back({Item::kUse, Found("", kImage), path});
            for (const fs::path& path : found.on_demand) out.push_back({Item::kUse, Found("", kOnDemand), path});
            for (const fs::path& path : found.packed) out.push_back({Item::kPacked, {.value = kUnzip}, path});
            extracted = found.folders.size();
        }
        out.push_back({Item::kBrowse, {.label = "Browse this PC"}});
        out.push_back({Item::kChooseFile, {.label = "Choose a file"}});
        out.push_back({Item::kAdvanced,
                       {.label = "Use an extracted folder", .value = extracted ? Thousands(extracted) + " found" : ""}});
        return;
    }
    if (mode_ == FindMode::kFolder && search_) {
        std::lock_guard lock(search_->mutex);
        const FoundCopies& found = search_->found;
        out.push_back({Item::kText, Band(search_->done ? "Found on this PC" : "Searching this PC...")});
        const auto list = [&](const std::vector<fs::path>& copies, const char* what) {
            for (const fs::path& path : copies) out.push_back({Item::kUse, Found(RowPath(path), what), path});
        };
        list(found.folders, kExtracted);
        for (const fs::path& path : found.packed) {
            out.push_back({Item::kPacked, {.label = RowPath(path), .value = kUnzip}, path});
        }
        if (search_->done && out.size() == 1) {
            out.push_back({Item::kText, Note("Nothing found. Open the drive it's on, or choose the folder in a window.")});
        }
    }
    out.push_back({Item::kText, Band("Browse")});
    if (mode_ == FindMode::kVersion && !downloads_.empty()) out.push_back({Item::kOpen, Opens("Downloads"), downloads_});
    for (size_t i = 0; i < roots_.size(); i++) out.push_back({Item::kOpen, Opens(root_names_[i]), roots_[i]});
    if (mode_ == FindMode::kCopy || mode_ == FindMode::kVersion) {
        out.push_back({Item::kChooseFile, Opens(mode_ == FindMode::kCopy ? "Choose an .iso in a window..."
                                                                         : "Choose a .zip in a window...")});
    }
    if (mode_ != FindMode::kCopy) out.push_back({Item::kChooseFolder, Opens("Choose a folder in a window...")});
}

std::vector<FindGameScreen::Item> FindGameScreen::Items() const {
    std::vector<Item> out;
    if (folder_) AddFolder(out);
    else AddTop(out);
    return out;
}

void FindGameScreen::Use(const fs::path& path) {
    problem_ = host_.use ? host_.use(path) : std::string();
}

void FindGameScreen::Activate(const Item& item) {
    problem_.clear();
    problem_at_.reset();
    switch (item.kind) {
    case Item::kUse:
        Use(item.path);
        problem_at_ = item.path;
        break;
    case Item::kOpen: Open(item.path); break;
    case Item::kUp: {
        const fs::path parent = folder_->parent_path();
        // a drive's root is its own parent: back to the top
        if (parent == *folder_ || std::ranges::find(roots_, *folder_) != roots_.end()) {
            Open(std::nullopt);
        } else {
            Open(parent);
        }
        break;
    }
    case Item::kChooseFile: picker_.StartFile("file"); break;
    case Item::kChooseFolder: picker_.Start("folder", folder_ ? rex::string::PathToUTF8(*folder_) : std::string()); break;
    case Item::kBrowse:
        drives_ = true;
        Open(std::nullopt);
        break;
    case Item::kAdvanced:
        // the search it has goes on: the folders are in it too
        mode_ = FindMode::kFolder;
        Open(std::nullopt);
        break;
    case Item::kPacked:
        // to unpack it there
        OpenFolder(item.path.parent_path());
        break;
    case Item::kText: break;
    }
}

void FindGameScreen::Handle(Action action) {
    if (box_.Up()) {
        box_.Handle(action);
        return;
    }
    const std::vector<Item> items = Items();
    std::vector<ListItem> rows;
    for (const Item& i : items) rows.push_back(i.row);
    const bool cards = ShowsCards();
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        if (cards) board_.Move(Cards(items), action);
        else list_.Move(rows, action == Action::kUp ? -1 : 1);
        break;
    case Action::kLeft:
    case Action::kRight:
        if (cards) board_.Move(Cards(items), action);
        break;
    case Action::kSelect:
        if (const int at = cards ? board_.Selected(Cards(items)) : list_.Selected(rows); at >= 0) Activate(items[size_t(at)]);
        break;
    case Action::kBack:
        if (folder_) {
            Activate(Item{Item::kUp});
        } else if (drives_) {
            drives_ = false;
            problem_.clear();
        } else if (mode_ == FindMode::kFolder) {
            mode_ = FindMode::kCopy;
            problem_.clear();
            Open(std::nullopt);
        } else if (host_.back) {
            host_.back();
        }
        break;
    case Action::kReset:
        if (mode_ == FindMode::kVersion || mode_ == FindMode::kSongs) break;
        drives_ = false;
        board_.Reset();
        Open(std::nullopt);
        StartSearch();
        break;
    default: break;
    }
}

void FindGameScreen::TakeWindowPick() {
    const auto answer = picker_.Take();
    if (!answer) return;
    if (!answer->error.empty()) {
        problem_ = "The window didn't open: " + answer->error;
    } else if (answer->folder) {
        const fs::path picked = FromUtf8(*answer->folder);
        Use(picked);
        // not it: from there by hand
        std::error_code ec;
        if (!problem_.empty() && fs::is_directory(picked, ec)) Open(picked);
    }
}

std::string FindGameScreen::StripText() const {
    if (folder_) return "Looking in " + ShownPath(*folder_);
    if (mode_ == FindMode::kVersion) return "Choose the .zip, or the folder you unzipped it to";
    if (mode_ == FindMode::kSongs) return "Open the folder your songs are in";
    if (drives_ || !search_) return "Browse this PC";
    std::lock_guard lock(search_->mutex);
    if (!search_->done) return "Searching this PC... " + Count(search_->looked_in.load(), "folder", "folders");
    const FoundCopies& found = search_->found;
    const size_t copies = mode_ == FindMode::kFolder ? found.folders.size()
                                                     : found.disc_images.size() + found.on_demand.size();
    if (copies == 0) return "Searched " + Count(roots_.size(), "drive", "drives") + ". No copy found.";
    return Count(copies, "copy found", "copies found");
}

uint64_t FindGameScreen::SizeOf(const fs::path& file) const {
    const auto it = sizes_.find(file);
    if (it != sizes_.end()) return it->second;
    std::error_code ec;
    const uint64_t size = fs::is_regular_file(file, ec) ? fs::file_size(file, ec) : 0;
    return sizes_[file] = ec ? 0 : size;
}

std::vector<Card> FindGameScreen::Cards(const std::vector<Item>& items) const {
    constexpr float kHeight = 134, kLine = 74, kGap = 10;
    std::vector<Card> cards;
    float left = kTop, right = kTop;
    for (const Item& item : items) {
        Card c;
        if (item.kind == Item::kUse || item.kind == Item::kPacked) {
            const std::string size = SizeText(SizeOf(item.path));
            c.id = rex::string::PathToUTF8(item.path);
            c.at = {kLeft, left, kMiddle, left + kHeight};
            left += kHeight + kGap;
            c.scrolls = true;
            // a Games on Demand copy's folder is named by numbers
            c.title = item.row.value == kOnDemand ? "Rock Band 3" : rex::string::PathToUTF8(item.path.filename());
            if (item.kind == Item::kPacked) {
                c.text = "Zipped. Unzip it, then search again.";
                c.action = "Open folder";
            } else {
                c.text = item.row.value + (size.empty() ? "" : ", " + size);
                c.action = "Use this copy";
            }
            c.path = ShownPath(item.row.value == kOnDemand ? item.path : item.path.parent_path());
        } else {
            c.id = item.row.label;
            c.look = Card::Look::kLine;
            c.at = {kSecond, right, kRight, right + kLine};
            right += kLine;
            c.title = item.row.label;
            c.mark = item.row.value;
            c.text = item.kind == Item::kBrowse       ? "Look through your drives"
                     : item.kind == Item::kChooseFile ? "Pick it in a file window"
                                                      : "For a disc you've already extracted";
        }
        cards.push_back(std::move(c));
    }
    return cards;
}

void FindGameScreen::DrawCards(ImDrawList* dl, const Page& page, const std::vector<Item>& items) const {
    DrawPageText(dl, page, kLeft, 152, kRight - kLeft,
                 "Choose your Xbox 360 copy of Rock Band 3. band3 plays it from where it is, so don't move or delete it.",
                 color::kBody);
    const size_t found = size_t(std::ranges::count_if(
        items, [](const Item& i) { return i.kind == Item::kUse || i.kind == Item::kPacked; }));
    const bool searching = Searching();
    std::string head = searching ? "Searching this PC..." : "On this PC";
    if (!searching && found > 3) head += " (" + std::to_string(found) + ")";
    DrawPageText(dl, page, kLeft, kHeads, kMiddle - kLeft, head, color::kMuted);
    DrawPageText(dl, page, kSecond, kHeads, kRight - kSecond, found ? "Not listed?" : "Find it yourself", color::kMuted);
    if (!found && !searching) {
        DrawPageText(dl, page, kLeft, kTop + 8, kMiddle - kLeft,
                     "No copy found. If yours is on another drive, plug it in and search again.", color::kBody);
    }
}

void FindGameScreen::DrawPanelText(ImDrawList* dl, const Page& page, const Item* current) const {
    PanelText panel(dl, page, skin_);
    const ImU32 body = color::kBody, muted = color::kMuted;
    const bool version = mode_ == FindMode::kVersion, songs = mode_ == FindMode::kSongs;
    const Item::Kind kind = current ? current->kind : Item::kText;
    if (kind == Item::kUse) {
        panel.Heading(version ? "Use these files" : songs ? "Use this folder" : current->row.value);
        panel.Para(ShownPath(current->path), muted);
        panel.Gap(10);
        panel.Para(version ? "band3 makes its own copy, so you can delete these files afterwards."
                   : songs ? "The game lists every song in here and in the folders inside it."
                           : "band3 plays it from here, so don't move or delete it.",
                   body);
    } else if (kind == Item::kPacked) {
        panel.Heading("Zipped");
        panel.Para(ShownPath(current->path), muted);
        panel.Gap(10);
        panel.Para("band3 can't play a zipped copy. Unzip it, then search again.", body);
    } else if (kind == Item::kUp) {
        panel.Heading("Up a level");
    } else if (kind == Item::kChooseFile || kind == Item::kChooseFolder) {
        panel.Heading(kind == Item::kChooseFile ? "Choose a file" : "Choose a folder");
        panel.Para("Opens a window where you can pick it with the mouse.", body);
    } else if (kind == Item::kOpen) {
        panel.Heading(current->row.label);
        panel.Para(version ? "Look for the .zip, or a folder marked Game version."
                   : songs ? "Look for the folder your songs are in."
                   : mode_ == FindMode::kFolder
                       ? "Look for a folder marked Extracted."
                       : "Look for your .iso, or a folder marked Games on Demand.",
                   body);
    } else if (mode_ == FindMode::kFolder) {
        panel.Heading("Extracted folder");
        panel.Para("The folder needs default.xex and a gen folder in it.", body);
    }
    if (ShowsProblem(current)) {
        panel.Gap(12);
        panel.Para(problem_, color::kBad);
    }
}

bool FindGameScreen::ShowsProblem(const Item* current) const {
    return !problem_.empty() && (!problem_at_ || (current && current->path == *problem_at_));
}

void FindGameScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    if (!search_ && (mode_ == FindMode::kCopy || mode_ == FindMode::kFolder)) Show(mode_);
    TakeWindowPick();
    for (const Action a : input_.Read(pads)) Handle(a);

    const std::vector<Item> items = Items();
    std::vector<ListItem> rows;
    for (const Item& i : items) rows.push_back(i.row);
    const bool as_cards = ShowsCards();
    const std::vector<Card> cards = as_cards ? Cards(items) : std::vector<Card>();
    const int at = as_cards ? board_.Selected(cards) : list_.Selected(rows);
    const Item* current = at < 0 ? nullptr : &items[size_t(at)];

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##find_game", io, skin_);
    const std::string title = !title_.empty()              ? title_
                              : mode_ == FindMode::kFolder ? "Extracted folder"
                              : mode_ == FindMode::kSongs  ? "Song folder"
                                                           : "Your Rock Band 3";
    DrawSetupHeader(dl, page, skin_, title, host_.steps ? host_.steps() : std::nullopt, StripText(),
                    as_cards ? 1280.0f : 890.0f);
    int clicked = -1;
    if (as_cards) {
        DrawCards(dl, page, items);
        float bottom = kBottom;
        if (ShowsProblem(current)) {
            bottom = kBottom - 88;
            dl->AddRectFilled(page.At(kLeft, bottom + 12), page.At(kLeft + 4, kBottom), color::kBad);
            DrawPageText(dl, page, kLeft + 16, bottom + 12, kRight - kLeft - 16, problem_, color::kBad);
        }
        board_.SetList(Rect{kLeft, kTop, kMiddle, bottom});
        clicked = board_.Draw(dl, page, io, input_, skin_, cards, !box_.Up());
    } else {
        clicked = list_.Draw(dl, page, io, input_, skin_, rows, !box_.Up());
        DrawPanelText(dl, page, current);
    }

    std::vector<HelpItem> help = {
        {HelpButton::kA, box_.Up()                                   ? "Select"
                         : current && current->kind == Item::kUse    ? "Use this"
                         : current && current->kind == Item::kPacked ? "Open folder"
                                                                     : "Open"},
        {HelpButton::kB, box_.Up()                                 ? std::string("Cancel")
                         : folder_                                 ? std::string("Up a level")
                         : drives_ || mode_ == FindMode::kFolder   ? std::string("Back")
                         : host_.back_label                        ? host_.back_label()
                                                                   : std::string("Back")}};
    const bool searches = mode_ == FindMode::kCopy || mode_ == FindMode::kFolder;
    if (searches && !box_.Up()) help.push_back({HelpButton::kY, "Search again"});
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false,
                                    skin_);
    if (box_.Up()) {
        box_.Draw(dl, io, skin_, input_, hovered);
    } else if (clicked >= 0) {
        Activate(items[size_t(clicked)]);
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : hovered == 1 ? Action::kBack : Action::kReset);
    }
    EndScreen();
}

}
