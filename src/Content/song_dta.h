#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <string_view>
#include <vector>

// A package's songs/songs.dta, the text the game reads its songs from, as far
// as telling songs apart and finding their audio and videos needs: each
// top-level entry's shortname, song_id, name, artist, album, year, length and
// audio path. DTA is lists in (), [] or {} of numbers, symbols ('quoted' or
// bare) and "strings", with ; and /* */ comments and # directives.

namespace band3::content {

struct DtaSong {
    std::string shortname;
    // as the game has it: a text song_id as band3 corrects it (CorrectedSongId);
    // 0 for none
    int32_t song_id = 0;
    std::string title;   // its name, as UTF-8
    std::string artist;  // as UTF-8
    // (song (name ...)): its audio's path in the package without the .mogg
    // ("songs/x/x"); "" for none
    std::string song_path;
    int32_t song_length = 0;  // milliseconds; 0 for none
    std::string album_name;   // as UTF-8
    int32_t year_released = 0;
    // (game_origin ...): the game it came from (rb3, beatles, ugc_plus...); "" for none
    std::string origin;
};

// the songs in a songs.dta, in its order; text that isn't DTA, and entries
// that aren't songs, are left out
std::vector<DtaSong> ParseSongsDta(std::string_view text);

// A song's audio channels as its (song (tracks ...)) gives them: each part's
// channels in the mogg ((drum (0 1 2 3)) (bass 4) ...), and its
// (crowd_channels ...). The channels no part names, the crowd's aside, are the
// backing track's.
struct DtaTracks {
    std::vector<std::pair<std::string, std::vector<int>>> parts;  // "drum", "bass"...
    std::vector<int> crowd;
};

// the tracks of the first song with this shortname (without minding case); none
// for a songs.dta without it, or a song without (tracks ...)
std::optional<DtaTracks> SongTracks(std::string_view text, std::string_view shortname);

}
