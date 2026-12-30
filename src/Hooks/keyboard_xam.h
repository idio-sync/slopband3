#pragma once
#include <cstddef>
#include <optional>
#include <string>

// The game asking for text (XShowKeyboardUI): naming the band, a character, a
// setlist, a battle. The SDK would show a box of its own; band3 shows its
// on-screen keyboard over the game (src/Launcher/ui/text_entry_screen.h).

namespace band3::keyboard_xam {

struct Request {
    // UTF-8, as the game words them
    std::string title;
    std::string description;
    // the text to start from
    std::string text;
    // shown selected, so typing replaces it
    bool selected = false;
    // the most characters (UTF-16 units) the game has room for
    size_t max_length = 0;
};

// Whether something shows the requests (the in-game overlay, from its start to
// its end). Without it the SDK's box shows. Going off cancels a waiting one.
void SetShown(bool shown);
// What the game asked for since last asked; the game waits for Finish.
std::optional<Request> TakeRequest();
// The entry is done: its text (UTF-8), or nothing as the player gave up.
void Finish(const std::optional<std::string>& text);

}  // namespace band3::keyboard_xam
