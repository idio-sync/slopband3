#include "src/Game/missing_include.h"

namespace band3::missing_include {

std::string Message(std::string_view included, std::string_view including, std::string_view game_data) {
    std::string text = "Rock Band 3 couldn't read ";
    text += included.empty() ? std::string_view("a data file") : included;
    if (!including.empty()) {
        text += ", which ";
        text += including;
        text += " includes";
    }
    text += ", so it can't go on.\n\nYour copy of the game";
    if (!game_data.empty()) {
        text += " (";
        text += game_data;
        text += ")";
    }
    text +=
        " is missing some of its files, as when a copy or an extraction stopped partway, or a mod's "
        "files were only partly copied in. If it's on another drive, check it's still connected. "
        "Otherwise copy it again, or extract the whole disc again if you play from a folder. If you "
        "added Title Update 5 or Rock Band 3 Deluxe, add it again under Settings > Game > Game "
        "version in the launcher.\n\nband3 will close now. Its log says the same.";
    return text;
}

}  // namespace band3::missing_include
