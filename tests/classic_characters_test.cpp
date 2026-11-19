// Checks the classic characters' file names and saved names
// (src/Game/classic_characters_model.h).

#include <ostream>  // doctest prints std::string with it
#include <doctest/doctest.h>
#include <cstdint>
#include <string>
#include <vector>
#include "src/Game/classic_characters_model.h"

using namespace band3::classic_characters;

namespace {

void U32(std::vector<uint8_t>& b, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(uint8_t(v >> s));
}

void Str(std::vector<uint8_t>& b, const std::string& s) {
    U32(b, uint32_t(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}

std::vector<uint8_t> Saved(const std::string& note, uint32_t rev = 0x11) {
    std::vector<uint8_t> b;
    U32(b, rev);
    U32(b, 2);
    Str(b, "");
    b.push_back(0);
    Str(b, note);
    Str(b, "prefab_classic_drum1");
    return b;
}

}  // namespace

TEST_CASE("classic character files are prefab names") {
    CHECK(IsCharacterFile("prefab_classic_rb2drum0"));
    CHECK(IsCharacterFile("prefab_classic_guitar-12"));
    CHECK_FALSE(IsCharacterFile("prefab_"));
    CHECK_FALSE(IsCharacterFile("classic_drum1"));
    CHECK_FALSE(IsCharacterFile("prefab_Classic"));
    CHECK_FALSE(IsCharacterFile("prefab_classic_drum1.milo_xbox"));
    CHECK_FALSE(IsCharacterFile(std::string(70, 'a').insert(0, "prefab_")));
}

TEST_CASE("a saved character's name is its note") {
    CHECK(SavedNote(Saved("Classic Drummer 7")) == std::optional<std::string>("Classic Drummer 7"));
    CHECK_FALSE(SavedNote(Saved("")));
    CHECK_FALSE(SavedNote(Saved("Old", 0x10)));
    std::vector<uint8_t> cut = Saved("Classic Singer 2");
    cut.resize(14);
    CHECK_FALSE(SavedNote(cut));
    CHECK_FALSE(SavedNote({}));
}
