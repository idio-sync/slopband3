#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <imgui.h>
#include "board_model.h"
#include "motion.h"
#include "screen_kit.h"
#include "skin.h"

// What setup's screens are made of: cards placed on the page, one of them
// under the yellow cursor, and the grey strip naming setup's steps. Positions
// are on the 1280x720 page.

namespace band3::launcher::ui {

struct Card {
    enum class Look {
        kCard,    // framed
        kLine,    // no frame, a hairline under it
        kButton,  // one line of caps
        kBig,     // Play
        kLink,    // one quiet line
        kRow,     // a name, what it is now, and what picking it does
    };
    // what the cursor stays on while the cards around it change
    std::string id;
    Look look = Look::kCard;
    Rect at;
    std::string title;
    // under the title, wrapped; then where it is, its start cut when it's too long
    std::string text, path;
    // what picking it does, in caps
    std::string action;
    // at the title's right, in green; grey when it says something's off
    std::string mark;
    bool mark_off = false;
    // framed in green: the one chosen
    bool chosen = false;
    // the guitar's frets, green first: each one's button
    std::vector<std::string> frets;
    // in the board's scrolling list
    bool scrolls = false;
};

class Board {
public:
    // the cursor on `id`, or on the first card
    void Reset(std::string id = {});
    // the card under the cursor; -1 when there are none
    int Selected(const std::vector<Card>& cards) const;
    void Move(const std::vector<Card>& cards, Action direction);
    // the cards with `scrolls` show only here, and scroll when they don't fit
    void SetList(std::optional<Rect> area) { list_ = area; }
    // draws them; the card clicked, or -1. `mouse`: false while a box is over them
    int Draw(ImDrawList* dl, const Page& page, const ImGuiIO& io, const ScreenInput& input, const Skin& skin,
             const std::vector<Card>& cards, bool mouse);

private:
    // empty until the player moves: the first card, whichever that is by then
    std::string selected_;
    std::optional<Rect> list_;
    float scroll_ = 0;
    bool reveal_ = true;
    Glide glide_;
};

// setup's steps on the strip: which one is showing, and those before it done
struct SetupSteps {
    std::vector<std::string> names;
    int now = 0;
};
// a setup screen's title and strip, which ends at `right`: the steps, or
// `text` outside setup
void DrawSetupHeader(ImDrawList* dl, const Page& page, const Skin& skin, std::string_view title,
                     const std::optional<SetupSteps>& steps, std::string_view text = {}, float right = 1280);
// a line of plain text on the page, wrapped to `width`; returns the height it took
float DrawPageText(ImDrawList* dl, const Page& page, float x, float y, float width, std::string_view text, ImU32 color,
                   float size = text::kBody);

}
