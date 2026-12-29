#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include <imgui.h>
#include "motion.h"
#include "screen_kit.h"
#include "skin.h"

// What the setup screens (Find Rock Band 3, Game version) share: a scrolling
// list of rows under headings on the left, and a panel of text on the right.

namespace band3::launcher::ui {

struct ListItem {
    enum class Kind {
        kBand,  // a heading
        kNote,  // a line of text, not picked
        kRow,
    };
    Kind kind = Kind::kRow;
    std::string label;
    // at the row's right (a heading's too)
    std::string value;
    // the value is what picking the row does, drawn as a button
    bool action = false;
    // the value in the yellow-green of something found
    bool on = false;
};

class ItemList {
public:
    // back to the first row
    void Reset();
    // the row selected, as an index into `items`; -1 when there are none
    int Selected(const std::vector<ListItem>& items) const;
    void Move(const std::vector<ListItem>& items, int delta);
    // draws it between the strip and the help bar; the row clicked, or -1.
    // `mouse`: false while a box is over it
    int Draw(ImDrawList* dl, const Page& page, const ImGuiIO& io, const ScreenInput& input, const Skin& skin,
             const std::vector<ListItem>& items, bool mouse);

private:
    // among the rows that can be picked
    int selected_ = 0;
    // the selection bar, gliding to the row picked
    Glide glide_;
    float scroll_ = 0;
    // scroll so the row selected shows
    bool reveal_ = false;
};

// the panel at the right, written from the top down
class PanelText {
public:
    PanelText(ImDrawList* dl, const Page& page, const Skin& skin);
    void Heading(std::string_view text);
    void Para(std::string_view text, ImU32 color);
    void Gap(float height) { y_ += height; }

private:
    ImDrawList* dl_;
    const Page& page_;
    const Skin& skin_;
    float y_ = 56;
};

// a path as this system writes it
std::string ShownPath(const std::filesystem::path& path);

}
