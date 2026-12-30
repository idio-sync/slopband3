#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include "navigation.h"

// The on-screen keyboard, after Rock Band 3's name entry: a grid of keys a
// controller moves over (letters, digits and the marks paths, addresses and
// lists need), then the case key, Space and Done. A types the key, X deletes,
// Y types a space, B gives up, Done or Start finishes; a plugged-in keyboard
// types straight in. Only the keys and the text: the Settings screen draws
// it in its detail panel.
//
// Its code mode is for a Liveless Rooms code: the 26 letters and 10 digits in
// a 6x6 grid, upper case only, then Delete and Done. Anything else, typed on
// it or on a plugged-in keyboard, is left out, and letters go upper case.

namespace band3::launcher::ui {

class OnScreenKeyboard {
public:
    enum class Result { kNone, kDone, kCancelled };
    enum class Mode { kText, kCode };

    struct KeyInfo {
        // as drawn: the letter in the current case, or the key's name
        std::string label;
        int row = 0;
        int column = 0;
        // columns it covers
        int span = 1;
    };

    // starts over with `text`, on the first key; `max_length` characters at
    // most (0: no limit). In code mode, what `text` has that a code can't is
    // dropped.
    void Open(std::string text, size_t max_length = 0, Mode mode = Mode::kText);

    // the whole text selected, as a suggestion to type over: what's typed next
    // replaces it, and deleting clears it
    void SelectAll() { all_selected_ = !text_.empty(); }
    bool AllSelected() const { return all_selected_; }

    // a controller's (or the keyboard's) action
    Result Handle(Action action);
    // the mouse's click on key `index`
    Result Press(int index);
    // text from a plugged-in keyboard (UTF-8); control characters are dropped
    void Type(std::string_view text);
    // deletes the last character
    void Backspace();

    const std::string& Text() const { return text_; }
    bool Upper() const { return upper_; }
    Mode GetMode() const { return mode_; }
    int Selected() const { return selected_; }
    void Select(int index);
    int KeyCount() const;
    KeyInfo Key(int index) const;
    // the grid: columns across, and rows down, the bottom row's wide keys included
    int Columns() const;
    int RowCount() const;

private:
    // the key in `row` that covers `column`
    int KeyAt(int row, int column) const;
    int CharRows() const;
    int CharKeys() const;

    Mode mode_ = Mode::kText;
    std::string text_;
    size_t max_length_ = 0;
    bool upper_ = false;
    bool all_selected_ = false;
    int selected_ = 0;
    // the column up and down keep, as a wide key covers several
    int column_ = 0;
};

}
