// Zips of songs, which anybody may have made: what's in one, with nothing in it
// trusted. A name that points anywhere (absolute, a drive, "..", a stream, a
// device, a link) is refused, and none is ever a path to write to: whoever
// unpacks one picks the folder and uses only a last part made safe
// (SafeFileName). Used for zips dropped on band3's window (drop_songs.h) and
// those RhythmVerse links to (src/Net/song_downloads.cpp).
//
// Pure C++ (no ReXGlue SDK), tested in band3_tests.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "src/Net/zip_reader.h"

namespace band3::content::song_zip {

// the most files a zip may list, and the most all it unpacks may come to: over
// what any real song pack has, and under what fills a drive for nothing
inline constexpr size_t kMaxEntries = 100'000;
inline constexpr uint64_t kMaxUnpacked = uint64_t{32} << 30;

bool IsUtf8(std::string_view text);
// ASCII only, as the game's own names are compared
std::string LowerAscii(std::string_view text);
// a path as UTF-8; "_" for one that has none (Windows allows such names)
std::string Utf8(const std::filesystem::path& path);
std::filesystem::path FromUtf8(std::string_view text);

// `name` as a file or folder may be called on Windows and on Linux, on its own
// (never a path): what neither allows becomes "_", as does each byte of a name
// that isn't UTF-8 (old zips' are in whatever code page they were made in). Not
// one a scan leaves out (package_scan.h's IsSetAside), nor a Windows device's.
std::string SafeFileName(std::string_view name);
// `name` cut to at most max_bytes between two characters, keeping a short
// extension
std::string LimitName(std::string_view name, size_t max_bytes);

struct File {
    zip::Entry entry;
    // the folders it's in and its name, as SafeFileName gives them, joined by
    // "/": to tell songs apart and name them, not to write to
    std::string folder;
    std::string name;
};

struct Listing {
    std::vector<File> files;  // in the zip's order; no folders, nor macOS's own files
    size_t refused = 0;       // entries left out for their names, or as links
    std::string refused_why;  // the first one's reason
};

// "" for an entry that names a file inside the zip, otherwise why it's refused
std::string WhyRefused(const zip::Entry& entry);
// "" for an entry that can be unpacked, otherwise why not, for the player
std::string WhyNot(const zip::Entry& entry);
// what's in the zip; nullopt, with `error` for the player, when it can't be read
// or lists more than kMaxEntries
std::optional<Listing> List(const std::filesystem::path& zip, std::string* error);

// an entry's first bytes, up to `count`: fewer when it's shorter or can't be read
std::string Peek(const std::filesystem::path& zip, const zip::Entry& entry, size_t count);

// what a zip may still unpack, by the bytes that really come out
struct Budget {
    uint64_t left = kMaxUnpacked;
};

// unpacks an entry to `out`, a file that isn't there yet; "" or why not, the
// file gone again. `stop` is asked between pieces.
std::string Extract(const std::filesystem::path& zip, const zip::Entry& entry, const std::filesystem::path& out,
                    Budget& budget, const std::function<bool()>& stop = {});

}
