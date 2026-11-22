#pragma once
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <imgui.h>
#include <rex/ui/immediate_drawer.h>
#include "box.h"
#include "motion.h"
#include "onscreen_keyboard.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Content/character_list.h"
#include "src/Content/character_sections.h"
#include "src/Launcher/launcher_settings.h"
#include "src/Net/album_art.h"

// The Characters screen, laid out as Music Videos: the game's characters
// (character_list.h) under a band for each section of the overshell's list
// (character_sections.h), each shown or hidden and maybe a favorite, with rows
// at the top to search them, show only some, and hide or show every character
// listed. The panel has the character picked, with its portrait. A hides or
// shows a character at once, X makes it a favorite or not, and both save; A on
// a section's band does either for the whole section.

namespace band3::launcher::ui {

struct CharactersHost {
    // hidden_characters, as set now
    std::function<std::string()> hidden;
    // sets it and saves
    std::function<void(const std::string&)> set_hidden;
    // favorite_characters, as set now
    std::function<std::string()> favorites;
    // sets it and saves
    std::function<void(const std::string&)> set_favorites;
    // the game data folder, for the portraits
    std::function<std::filesystem::path()> game_data_root;
    std::function<void()> back;
    // B's name in the help bar ("Back" without one)
    std::function<std::string()> back_label;
    // Start: the launcher plays; none in game
    std::function<void()> play;
};

class CharactersScreen {
public:
    CharactersScreen(Skin& skin, CharactersHost host);
    ~CharactersScreen();

    // the characters read again: the game may have listed them since
    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game);
    // B or Escape, from elsewhere (the pause menu's bind when it isn't Escape)
    void Back() { Handle(Action::kBack); }

private:
    enum class Filter { kAll, kShown, kHidden, kFavorites };
    struct Item {
        enum Kind { kSearch, kFilter, kHideListed, kShowListed, kBand, kCharacter, kEmpty } kind;
        std::string label;
        // into characters_
        int index = -1;
        // a band's count
        std::string right;
        // a band's characters, into characters_
        std::vector<int> members;
    };
    static bool Pickable(Item::Kind kind) { return kind != Item::kEmpty; }
    std::vector<Item> Items() const;
    // into characters_: those the search and the filter leave
    std::vector<int> Listed() const;
    bool IsHidden(const std::string& name) const;
    bool IsFavorite(const std::string& name) const;
    void Handle(Action action);
    void Activate(const Item& item);
    void Step(const Item& item, int delta);
    void SetListed(bool hide);
    void SetHidden(const std::vector<int>& which, bool hide);
    void SetFavorite(const std::vector<int>& which, bool favorite);
    // the band of the section a character is in
    std::string SectionOf(int index) const;
    void ShowBox(Box box);
    void DrawPanel(ImDrawList* dl, const Page& page, const Item* item);

    // reads portraits on a thread of its own, one at a time, the last asked first
    void PortraitThread();
    const rex::ui::ImmediateTexture* Portrait(const content::ListedCharacter& character);
    void PollPortraits();

    Skin& skin_;
    CharactersHost host_;
    std::vector<content::ListedCharacter> characters_;
    content::SectionRules rules_;
    ScreenInput input_;
    Filter filter_ = Filter::kAll;
    std::string search_;
    int selected_ = 0;
    Glide glide_;
    float scroll_ = 0;
    bool reveal_ = false;
    std::optional<Box> box_;
    int box_frame_ = -1;
    bool typing_ = false;
    OnScreenKeyboard keyboard_;
    bool over_game_ = false;

    struct PortraitJob {
        std::string name;
        bool custom = false;
    };
    // a character's texture, null for one with no portrait; there once it's been read
    std::map<std::string, std::unique_ptr<rex::ui::ImmediateTexture>> portraits_;
    std::mutex portrait_mutex_;
    std::condition_variable portrait_wake_;
    std::optional<PortraitJob> portrait_wanted_;
    std::vector<std::pair<std::string, std::optional<http::Image>>> portraits_read_;
    bool portrait_stop_ = false;
    std::filesystem::path portrait_root_;
    std::thread portrait_thread_;
};

}
