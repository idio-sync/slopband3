#pragma once

#include <optional>
#include <string>
#include <string_view>

// Videos the Music Videos screen offers for an import's songs: footage of
// that game's own venues (The Beatles: Rock Band's, Green Day: Rock Band's,
// from playlists of their songs played through), never fetched unless the
// player picks it. A song is known by its artist and its shortname without
// the import's version (tbrb_heybulldogv2 as tbrb_heybulldog), so a later
// version of the import keeps its suggestion. The tables are made by
// tools/video_suggestions.py.

namespace band3::video {

struct SuggestedVideo {
    std::string_view collection;  // "The Beatles: Rock Band footage"
    std::string url;
    // false: a medley's video, of which the song is a part: it syncs to
    // where the part starts, the rest of the medley playing on after it
    bool whole = true;
    // its video_start_time, seconds, measured once for everyone: none to
    // sync it by its sound
    std::optional<double> offset;
};

std::optional<SuggestedVideo> SuggestedVideoFor(std::string_view shortname, std::string_view artist);

}
