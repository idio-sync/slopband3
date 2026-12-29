#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "board.h"
#include "box_layer.h"
#include "item_list.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Launcher/folder_pick.h"
#include "src/Launcher/game_search.h"

// Setup's first step: where the player picks their copy of the game. It
// searches this PC's drives as it opens (game_search.h) and shows the disc
// images and Games on Demand copies it finds as cards, beside the other ways to
// one: the drives, browsed folder by folder from a controller, the system's
// file window, and a list of folders the game was extracted to. The Game
// version screen picks a version's files with the same screen, and More songs a
// folder of songs, both without the search.

namespace band3::launcher::ui {

enum class FindMode {
    kCopy,     // an .iso or a Games on Demand copy
    kFolder,   // a folder it was extracted to
    kVersion,  // a game version's .zip or folder
    kSongs,    // any folder, for songs
};

struct FindGameHost {
    // one was picked: "" when it's used, or why it can't be, for the player
    std::function<std::string(const std::filesystem::path&)> use;
    std::function<void()> back;
    // B's name in the help bar ("Back" without one)
    std::function<std::string()> back_label;
    // setup's steps, while it's setup showing the screen
    std::function<std::optional<SetupSteps>()> steps;
};

class FindGameScreen {
public:
    FindGameScreen(Skin& skin, FindGameHost host);
    ~FindGameScreen();

    // shown: searches this PC again (for a copy), and starts at the top.
    // `title`: a version's ("Add Title Update 5")
    void Show(FindMode mode = FindMode::kCopy, std::string title = {});
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    // what's wrong with the copy as it is, in the panel until something's picked
    void Say(std::string problem) {
        problem_ = std::move(problem);
        problem_at_.reset();
    }
    void ShowBox(Box box) { box_.Show(std::move(box)); }
    // searches this PC if it hasn't yet, without showing the screen
    void SearchOnce();
    bool Searching() const;
    // the copies of Rock Band 1 and 2 the search came across
    std::vector<OlderCopy> Older() const;

    // what the search shares with its thread, which may outlive the screen
    struct Search;

private:
    struct Item {
        enum Kind {
            kText,        // a heading or a note
            kUse,         // a copy, or a version's files
            kOpen,        // a folder or a drive
            kUp,
            kChooseFile,  // the system's windows
            kChooseFolder,
            kBrowse,      // to the drives
            kAdvanced,    // to the extracted folders
            kPacked,      // an archive the game may still be in: unpacked first
        } kind = kText;
        ListItem row;
        std::filesystem::path path;
    };
    void Handle(Action action);
    void Activate(const Item& item);
    void Use(const std::filesystem::path& path);
    void Open(std::optional<std::filesystem::path> folder);
    void StartSearch();
    void TakeWindowPick();
    std::vector<Item> Items() const;
    void AddTop(std::vector<Item>& out) const;
    void AddFolder(std::vector<Item>& out) const;
    // the copies found and the other ways to choose one, as cards
    bool ShowsCards() const { return mode_ == FindMode::kCopy && !folder_ && !drives_; }
    std::vector<Card> Cards(const std::vector<Item>& items) const;
    void DrawCards(ImDrawList* dl, const Page& page, const std::vector<Item>& items) const;
    std::string StripText() const;
    // the problem is about the row selected, or about none
    bool ShowsProblem(const Item* current) const;
    // a file's size, read once
    uint64_t SizeOf(const std::filesystem::path& file) const;
    void DrawPanelText(ImDrawList* dl, const Page& page, const Item* current) const;

    Skin& skin_;
    FindGameHost host_;
    ScreenInput input_;
    FolderPicker picker_;
    BoxLayer box_;
    FindMode mode_ = FindMode::kCopy;
    std::string title_;
    std::shared_ptr<Search> search_;
    // the folder being browsed; none at the top (what was found, and the drives)
    std::optional<std::filesystem::path> folder_;
    // what's in it, as listed when it was opened
    std::vector<Item> listing_;
    std::vector<std::filesystem::path> roots_;
    // each root as listed: its name and size (DescribeRoot)
    std::vector<std::string> root_names_;
    std::filesystem::path downloads_;
    mutable std::map<std::filesystem::path, uint64_t> sizes_;
    // the drives are listed, in place of the cards
    bool drives_ = false;
    ItemList list_;
    Board board_;
    std::string problem_;
    // the row problem_ is about, which shows it only while it's selected
    std::optional<std::filesystem::path> problem_at_;
};

}
