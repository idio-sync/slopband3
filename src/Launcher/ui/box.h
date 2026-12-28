#pragma once
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <cstdint>
#include "motion.h"
#include "navigation.h"

// A box over a screen, as Rock Band 3's pause container asks things: a title
// in caps, a few lines, then its choices in a centred menu. It has the input
// until a choice is picked (widgets.h's DrawBox draws it).

namespace rex::ui {
class ImmediateTexture;
}

namespace band3::launcher::ui {

// a picture beside a box's choices
struct BoxPicture {
    // its texture (drawn through rex::ui::TextureRef); none: an empty frame,
    // with `note` in it
    const rex::ui::ImmediateTexture* texture = nullptr;
    // its width over its height
    float aspect = 16.0f / 9.0f;
    std::string note;
};

struct Box {
    std::string title;
    std::vector<std::string> lines;
    std::vector<std::string> options;
    // a smaller line under each choice, for choices told apart by more than
    // their names (a search's results); with any, the box is drawn wide and
    // its choices in plain text, left-aligned, over two lines if they need
    std::vector<std::string> details;
    // choices drawn muted, for ones that can be picked but won't do (the pick
    // says why); none or shorter than options: the rest aren't
    std::vector<bool> dimmed;
    int selected = 0;
    // the choice B picks; -1 when the box must be answered
    int cancel = -1;
    // called with the choice picked, after the box is closed
    std::function<void(int)> chosen;
    // the picture for the choice selected, asked as it's drawn (nullopt: none
    // for it); with one, the box is drawn wide, the picture right of its choices
    std::function<std::optional<BoxPicture>(int selected)> picture;
    // Y's, with the choice selected, the box left open; none without a label
    std::string secondary_label;
    std::function<void(int selected)> secondary;
    // optional 0..1 progress bar drawn between the body lines and the choices
    std::optional<float> progress;
    // the selection bar, gliding to the choice picked (drawing moves it)
    mutable Glide glide;
};

// moves the box's selection for `action`, wrapping; the choice A (or B, for
// its cancel) picks, if one is
std::optional<int> StepBox(Box& box, Action action);

}
