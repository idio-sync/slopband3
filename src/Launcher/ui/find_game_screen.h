#pragma once
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "box_layer.h"
#include "item_list.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Launcher/folder_pick.h"

// Setup's first step: where the player picks their copy of the game. It
// searches this PC's drives as it opens (game_search.h) and lists the disc
// images and Games on Demand copies it finds, then the drives to browse folder
// by folder from a controller. A folder the game was extracted to is under
// Advanced, a list of its own. The system's file window is a row of its own,
// for the mouse and keyboard. The Game version screen picks a version's files
// with the same screen, without the search.

namespace band3::launcher::ui {

enum class FindMode {
    kCopy,     // an .iso or a Games on Demand copy
    kFolder,   // a folder it was extracted to
    kVersion,  // a game version's .zip or folder
};

struct FindGameHost {
    // one was picked: "" when it's used, or why it can't be, for the player
    std::function<std::string(const std::filesystem::path&)> use;
    std::function<void()> back;
    // B's name in the help bar ("Back" without one)
    std::function<std::string()> back_label;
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
    void Say(std::string problem) { problem_ = std::move(problem); }
    void ShowBox(Box box) { box_.Show(std::move(box)); }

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
            kAdvanced,    // to the extracted folders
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
    std::string StripText() const;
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
    ItemList list_;
    std::string problem_;
};

}
