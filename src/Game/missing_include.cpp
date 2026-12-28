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
    text += ", so it can't go on.\n\nThe game data folder";
    if (!game_data.empty()) {
        text += " (";
        text += game_data;
        text += ")";
    }
    text +=
        " is missing some of its files, as when an extraction or a copy stopped partway, or a "
        "mod's files were only partly copied in. Extract the whole disc image into it again, then "
        "copy Title Update 5's files or Rock Band 3 Deluxe's over it again.\n\nband3 will close "
        "now. Its log says the same.";
    return text;
}

}  // namespace band3::missing_include
