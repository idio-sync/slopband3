// Checks what the settings say about the Rock Band 1/2 content in the game
// folders (src/Game/imported_content.h).

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include "src/Game/imported_content.h"

using namespace band3::imported_content;
namespace fs = std::filesystem;

namespace {

void Touch(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "x";
}

// a whole imported venue: its scene and its old set
void Venue(const fs::path& game, const std::string& cls, const std::string& name, const std::string& g) {
    Touch(game / "world/venue" / cls / (name + "_" + g) / "gen" / (name + "_" + g + ".milo_xbox"));
    Touch(game / "world/venue" / g / cls / name / "gen" / (name + ".milo_xbox"));
}

struct TempFolder {
    fs::path path = fs::temp_directory_path() / "band3_imported_content_test";
    TempFolder() { fs::remove_all(path); }
    ~TempFolder() { fs::remove_all(path); }
};

}  // namespace

TEST_CASE("nothing imported: each section says what plays instead") {
    TempFolder t;
    const fs::path folders[] = {t.path / "game", fs::path()};
    const Found f = Scan(folders);
    CHECK(f.rb1_venues == 0);
    CHECK(f.rb2_venues == 0);
    CHECK_FALSE(f.classic_sounds);
    CHECK(Note("Venue", f)->find("No Rock Band 1 or 2 venues") != std::string::npos);
    CHECK(Note("Game movies", f)->find("aren't in the game folder") != std::string::npos);
    CHECK(Note("Sounds", f)->find("Classic plays Rock Band 3's") != std::string::npos);
    CHECK_FALSE(Note("Timing", f));
}

TEST_CASE("imported content is counted, from either game folder") {
    TempFolder t;
    const fs::path game = t.path / "game";
    const fs::path data = t.path / "data";
    Venue(game, "small_club", "small_club_07", "rb1");
    Venue(game, "theater", "theater_02", "rb2");
    Venue(data, "arena", "arena_09", "rb2");
    // a scene without its set doesn't count
    Touch(game / "world/venue/big_club/big_club_05_rb1/gen/big_club_05_rb1.milo_xbox");
    Touch(game / "videos/rb2/rb2_cinematic.bik");
    Touch(game / "videos/rb2/rb2_endcredits.bik");
    Touch(data / "sfx/classic/gen/ingame_bank.milo_xbox");
    const fs::path folders[] = {game, data};
    const Found f = Scan(folders);
    CHECK(f.rb1_venues == 1);
    CHECK(f.rb2_venues == 2);
    CHECK(f.theaters == 1);
    CHECK(f.rb2_movies == 2);
    CHECK(f.rb1_movies == 0);
    CHECK(f.classic_sounds);
    CHECK(*Note("Venue", f) == "In the game folder: 1 Rock Band 1 and 2 Rock Band 2 venues, 1 of them theaters.");
    CHECK(Note("Game movies", f)->find("Rock Band 1's movies aren't") != std::string::npos);
    CHECK_FALSE(Note("Sounds", f));
}

TEST_CASE("one game's venues only") {
    Found f;
    f.rb2_venues = 56;
    CHECK(Note("Venue", f)->find("Venues from Rock Band 1 plays Rock Band 3's") != std::string::npos);
    f.rb1_movies = f.rb2_movies = 2;
    CHECK_FALSE(Note("Game movies", f));
    f.rb1_movies = 1;
    CHECK(Note("Game movies", f)->find("One of Rock Band 1's movies is missing") != std::string::npos);
}
