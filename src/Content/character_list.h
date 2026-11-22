#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// The game's characters as it last listed them: its own 19 and those Rock
// Band 3 Deluxe and the custom characters folder add, which a player can hide
// (hidden_characters). Kept in the user data root as band3_characters.json so
// the launcher knows them before the game boots
// (src/Hooks/hidden_characters.cpp writes it as the game starts):
// {"version": 1, "characters": [{"name":, "title":, "source":}]}.

namespace band3::content {

struct ListedCharacter {
    std::string name;   // the prefab's: prefab_fn_fry
    std::string title;  // as the game shows it
    std::string source;  // kSourceStock, kSourceDeluxe or kSourceCustom
};
// the game's own (can't be hidden; older files don't list them)
inline constexpr std::string_view kSourceStock = "stock";
inline constexpr std::string_view kSourceDeluxe = "deluxe";
inline constexpr std::string_view kSourceCustom = "custom";

std::string FormatCharacterList(const std::vector<ListedCharacter>& characters);
// what can't be read is left out; another version's file gives none
std::vector<ListedCharacter> ParseCharacterList(std::string_view json);

// one of the 19 the game has itself, which can't be hidden: they make sure
// the game can always fill its slots
bool IsStockCharacter(std::string_view name);

// a prefab with no name of its own in the game's text: "prefab_gtasa_bigsmoke"
// as "Gtasa Bigsmoke"
std::string TidyCharacterName(std::string_view name);
// a name from the game's text as the launcher can show it: UTF-8, without the
// joiners Deluxe marks its strings with
std::string CleanCharacterTitle(std::string_view title);

// hidden_characters' names, separated by ';', in order and without repeats;
// stock characters are left out
std::vector<std::string> SplitHiddenCharacters(std::string_view list);
// the names as hidden_characters holds them: sorted, so saves don't reorder it
std::string JoinHiddenCharacters(std::vector<std::string> names);
std::string ToggleHiddenCharacter(std::string_view list, std::string_view name);

// which of `count` others stands in for a hidden character: the same one
// whenever the list is the same
size_t StandInIndex(std::string_view name, size_t count);

// The characters as last listed (the snapshot file); none before the game has
// run. Any thread.
std::vector<ListedCharacter> LastCharacters();
// writes the snapshot
void KeepCharacters(const std::vector<ListedCharacter>& characters);

}
