#pragma once
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <imgui.h>
#include "board.h"
#include "box_layer.h"
#include "content_import_flow.h"
#include "find_game_screen.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Launcher/folder_pick.h"
#include "src/Launcher/game_search.h"

// More songs, from setup's last step: the folder DLC and custom songs go in, a
// folder that already has some, and the songs of the player's own copies of
// Rock Band 1 and 2, imported as Settings' Content Import does. The rest that
// Content Import brings over (venues, characters, sounds) stays there.

namespace band3::launcher::ui {

struct SongsScreenHost {
    // the import's folders; the screen adds its own boxes and windows to them
    ContentImportHost import;
    // opens the songs folder; "" or why not
    std::function<std::string()> open_songs;
    // adds a folder of songs; "" or why not
    std::function<std::string(const std::filesystem::path&)> add_folder;
    // looks for the copies of Rock Band 1 and 2, and what it has found so far
    std::function<void()> search;
    std::function<bool()> searching;
    std::function<std::vector<OlderCopy>()> older;
    std::function<void()> back;
    std::function<void()> play;
    std::function<std::optional<SetupSteps>()> steps;
};

class SongsScreen {
public:
    SongsScreen(Skin& skin, SongsScreenHost host);

    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    // the game's ("rb1") songs have been imported
    bool Imported(std::string_view game);

private:
    ContentImportHost ImportHost();
    // the first copy found of each game
    std::vector<OlderCopy> Copies() const;
    std::vector<Card> Cards(const std::vector<OlderCopy>& copies);
    void Activate(const std::string& id);
    void Handle(Action action);
    void TakeWindowPick();
    void Note(std::string text, bool good);

    Skin& skin_;
    SongsScreenHost host_;
    ScreenInput input_;
    BoxLayer box_;
    Board board_;
    FolderPicker picker_;
    // picking a folder of songs, over this screen
    FindGameScreen folders_;
    bool picking_ = false;
    ContentImportFlow import_;
    std::string note_;
    bool note_good_ = true;
};

}
