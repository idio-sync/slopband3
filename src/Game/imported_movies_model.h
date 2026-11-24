#pragma once
// Rock Band 1 and 2's intro and end credits movies, played in place of Rock
// Band 3's (or Deluxe's) when the intro_movie / credits_movie settings say so.
// Pure logic, tested in tests/imported_movies_test.cpp; src/Hooks/imported_movies.cpp
// swaps the file MoviePanel::PlayMovie opens (videos/<file>).
//
// The old movies sit in the game folder at videos/rb1/ and videos/rb2/, new
// paths, as the RB1/RB2 discs name them. A setting is one of:
//   game    the movie the game picked (Deluxe's, which band3 has it pick)
//   rb3     Rock Band 3's, which band3 has Deluxe pick (deluxe_settings.h)
//   none    none, which band3 has Deluxe pick
//   rb2     Rock Band 2's, when it's there
//   rb1     Rock Band 1's, when it's there
//   random  one of the game's and those there, at random

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace band3::imported_movies {

enum class Slot { kNone, kIntro, kCredits };

inline bool SameText(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

// Which of the movies the settings cover a file under videos/ is
inline Slot SlotOf(std::string_view file) {
    for (std::string_view intro : {std::string_view("rb3_intro_cinematic.bik"),
                                   std::string_view("dx_intro_movie.bik"),
                                   std::string_view("dx_intro_movie_wii.bik")})
        if (SameText(file, intro)) return Slot::kIntro;
    if (SameText(file, "rb3_end_credits.bik")) return Slot::kCredits;
    return Slot::kNone;
}

// The old game's movie for a slot, under videos/; empty for none
inline std::string_view OldFile(Slot slot, std::string_view game) {
    if (slot == Slot::kIntro) {
        if (game == "rb1") return "rb1/rb_cinematic.bik";
        if (game == "rb2") return "rb2/rb2_cinematic.bik";
    } else if (slot == Slot::kCredits) {
        if (game == "rb1") return "rb1/rb_endcredits.bik";
        if (game == "rb2") return "rb2/rb2_endcredits.bik";
    }
    return {};
}

// The file to play instead, or empty to keep the game's. have(file) says
// whether a file under videos/ is in the game folder; roll is in [0, 1).
template <typename Have>
std::string Pick(Slot slot, std::string_view choice, Have&& have, double roll) {
    if (slot == Slot::kNone || choice.empty() || choice == "game") return {};
    if (choice == "rb1" || choice == "rb2") {
        std::string_view f = OldFile(slot, choice);
        return !f.empty() && have(f) ? std::string(f) : std::string();
    }
    if (choice != "random") return {};
    std::vector<std::string> options{std::string()};  // the game's
    for (std::string_view g : {std::string_view("rb2"), std::string_view("rb1")}) {
        std::string_view f = OldFile(slot, g);
        if (!f.empty() && have(f)) options.emplace_back(f);
    }
    size_t i = roll <= 0 ? 0 : static_cast<size_t>(roll * static_cast<double>(options.size()));
    return options[i < options.size() ? i : options.size() - 1];
}

}  // namespace band3::imported_movies
