// Checks the comma-joined song IDs sent to GoCentral (src/Game/song_id_list.h).

#include <doctest/doctest.h>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
#include "src/Game/song_id_list.h"

using band3::JoinSongIds;

TEST_CASE("song IDs join as the game writes them") {
    CHECK(JoinSongIds({}) == "");
    CHECK(JoinSongIds({5}) == "5");
    CHECK(JoinSongIds({1000, 5001216, 1900000000}) == "1000,5001216,1900000000");
    // the game's %d
    CHECK(JoinSongIds({-1, 0}) == "-1,0");
    CHECK(JoinSongIds({std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()}) ==
          "-2147483648,2147483647");
}

TEST_CASE("a big library's IDs are all there, in order") {
    std::vector<int32_t> ids;
    std::string expected;
    for (int i = 0; i < 10001; ++i) {
        ids.push_back(1900000000 + i * 7);
        if (i) expected += ',';
        expected += std::to_string(ids.back());
    }
    CHECK(JoinSongIds(ids) == expected);
}
