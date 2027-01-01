#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// A song downloaded in a zip (song_downloads.cpp): its packages are put in the
// download folder as if each had been downloaded itself. The zip is anybody's,
// so nothing in it is trusted (src/Content/song_zip.h).

namespace band3::rhythmverse {

// the first bytes of a file being a zip's
bool LooksLikeZip(std::string_view first_bytes);

struct Unpacked {
    // the packages, the first at `path`
    std::vector<std::filesystem::path> files;
    std::string error;  // why there are none
};

// Unpacks the zip's Rock Band song packages. The first, by its name in the zip,
// goes to `path`, where the download alone would have gone, which is how band3
// knows the song as downloaded and its updates for it; the others beside it, as
// path_2, path_3... (path_2.pending for an update's path.pending). One with only
// songs an earlier one had (the same song made for two setups) is left out.
// Files by those names are replaced, as a download's is. When one of them can't
// be unpacked, or it's stopped, none is kept, so the download can be tried again.
Unpacked UnpackSongs(const std::filesystem::path& zip, const std::filesystem::path& path,
                     const std::function<bool()>& stop = {});

}
