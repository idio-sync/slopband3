#include "onscreen_keyboard.h"
#include <algorithm>
#include <cctype>
#include <span>
#include <utility>

namespace band3::launcher::ui {

namespace {

// the character keys, a full row each
constexpr std::string_view kTextRows[] = {
    "abcdefg", "hijklmn", "opqrstu", "vwxyz'-", "1234567", "890.:/_", ",=@?&+#",
};
// a Rooms code's: letters and digits, upper case
constexpr std::string_view kCodeRows[] = {
    "ABCDEF", "GHIJKL", "MNOPQR", "STUVWX", "YZ0123", "456789",
};

// the bottom row's keys, after the characters
struct WideKey {
    const char* label;
    int column;
    int span;
};
constexpr WideKey kTextBottom[] = {{"abc/ABC", 0, 2}, {"Space", 2, 3}, {"Done", 5, 2}};
constexpr WideKey kCodeBottom[] = {{"Delete", 0, 3}, {"Done", 3, 3}};

std::span<const std::string_view> Rows(OnScreenKeyboard::Mode mode) {
    if (mode == OnScreenKeyboard::Mode::kCode) return kCodeRows;
    return kTextRows;
}

std::span<const WideKey> Bottom(OnScreenKeyboard::Mode mode) {
    if (mode == OnScreenKeyboard::Mode::kCode) return kCodeBottom;
    return kTextBottom;
}

bool Continuation(unsigned char c) { return (c & 0xC0) == 0x80; }

size_t Characters(std::string_view text) {
    size_t count = 0;
    for (const char c : text) count += !Continuation(static_cast<unsigned char>(c));
    return count;
}

}

void OnScreenKeyboard::Open(std::string text, size_t max_length, Mode mode) {
    mode_ = mode;
    max_length_ = max_length;
    all_selected_ = false;
    upper_ = mode == Mode::kCode;
    selected_ = 0;
    column_ = 0;
    if (mode == Mode::kCode) {
        text_.clear();
        Type(text);
    } else {
        text_ = std::move(text);
    }
}

int OnScreenKeyboard::Columns() const { return static_cast<int>(Rows(mode_).front().size()); }

int OnScreenKeyboard::CharRows() const { return static_cast<int>(Rows(mode_).size()); }

int OnScreenKeyboard::CharKeys() const { return CharRows() * Columns(); }

int OnScreenKeyboard::KeyCount() const { return CharKeys() + static_cast<int>(Bottom(mode_).size()); }

int OnScreenKeyboard::RowCount() const { return CharRows() + 1; }

OnScreenKeyboard::KeyInfo OnScreenKeyboard::Key(int index) const {
    const int columns = Columns();
    if (index < CharKeys()) {
        char c = Rows(mode_)[static_cast<size_t>(index / columns)][static_cast<size_t>(index % columns)];
        if (upper_) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return {.label = std::string(1, c), .row = index / columns, .column = index % columns};
    }
    const WideKey& key = Bottom(mode_)[static_cast<size_t>(index - CharKeys())];
    return {.label = key.label, .row = CharRows(), .column = key.column, .span = key.span};
}

int OnScreenKeyboard::KeyAt(int row, int column) const {
    if (row < CharRows()) return row * Columns() + column;
    const auto bottom = Bottom(mode_);
    for (size_t i = 0; i < bottom.size(); i++) {
        if (column < bottom[i].column + bottom[i].span) return CharKeys() + static_cast<int>(i);
    }
    return KeyCount() - 1;
}

void OnScreenKeyboard::Select(int index) {
    if (index < 0 || index >= KeyCount()) return;
    selected_ = index;
    column_ = Key(index).column;
}

OnScreenKeyboard::Result OnScreenKeyboard::Handle(Action action) {
    const KeyInfo key = Key(selected_);
    const int columns = Columns();
    switch (action) {
    case Action::kUp:
    case Action::kDown: {
        const int rows = RowCount();
        const int row = (key.row + (action == Action::kUp ? rows - 1 : 1)) % rows;
        selected_ = KeyAt(row, column_);
        break;
    }
    case Action::kLeft:
    case Action::kRight: {
        const int step = action == Action::kLeft ? -1 : 1;
        if (key.row < CharRows()) {
            Select(key.row * columns + (key.column + step + columns) % columns);
        } else {
            const int count = static_cast<int>(Bottom(mode_).size());
            Select(CharKeys() + (selected_ - CharKeys() + step + count) % count);
        }
        break;
    }
    case Action::kSelect: return Press(selected_);
    case Action::kSecondary: Backspace(); break;
    // a code has no spaces
    case Action::kReset:
        if (mode_ == Mode::kText) Type(" ");
        break;
    case Action::kBack: return Result::kCancelled;
    case Action::kPlay: return Result::kDone;
    default: break;
    }
    return Result::kNone;
}

OnScreenKeyboard::Result OnScreenKeyboard::Press(int index) {
    if (index < 0 || index >= KeyCount()) return Result::kNone;
    selected_ = index;
    if (index < CharKeys()) {
        Type(Key(index).label);
        return Result::kNone;
    }
    const std::string_view label = Bottom(mode_)[static_cast<size_t>(index - CharKeys())].label;
    if (label == "abc/ABC") {
        upper_ = !upper_;
    } else if (label == "Space") {
        Type(" ");
    } else if (label == "Delete") {
        Backspace();
    } else if (label == "Done") {
        return Result::kDone;
    }
    return Result::kNone;
}

void OnScreenKeyboard::Type(std::string_view text) {
    // over a selected text, once there's a character to type
    const auto control = [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; };
    if (all_selected_ && !std::ranges::all_of(text, control)) {
        text_.clear();
        all_selected_ = false;
    }
    size_t count = Characters(text_);
    for (size_t i = 0; i < text.size();) {
        // one character: its lead byte and what continues it
        size_t end = i + 1;
        while (end < text.size() && Continuation(static_cast<unsigned char>(text[end]))) end++;
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        const std::string_view character = text.substr(i, end - i);
        i = end;
        if (max_length_ != 0 && count >= max_length_) continue;
        if (mode_ == Mode::kCode) {
            // ASCII letters and digits only
            if (character.size() != 1 || lead >= 0x80 || !std::isalnum(lead)) continue;
            text_ += static_cast<char>(std::toupper(lead));
            count++;
            continue;
        }
        if (lead < 0x20 || lead == 0x7F) continue;
        text_.append(character);
        count++;
    }
}

void OnScreenKeyboard::Backspace() {
    if (std::exchange(all_selected_, false)) {
        text_.clear();
        return;
    }
    while (!text_.empty() && Continuation(static_cast<unsigned char>(text_.back()))) {
        text_.pop_back();
    }
    if (!text_.empty()) text_.pop_back();
}

}
