// Songs a player drops on band3's window: files, folders and zips. AddDrop
// finds what in them is a song by what it holds, not its name (Xbox 360 song
// packages, Clone Hero and YARG songs), leaves out what the library has, and
// copies the rest into `added` in the first content folder. What's dropped is
// never changed. Nothing there is overwritten, and everything is copied under
// a name the content scan leaves out (package_scan.h's IsSetAside) and renamed
// once whole.
//
// Pure C++ (no ReXGlue SDK), tested in band3_tests; drop_runner.h runs it in
// band3 and knows the player's library.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include "song_dta.h"

namespace band3::content::drop {

// the folder in the first content folder that gets the songs
inline constexpr std::string_view kAddedFolder = "added";
// The end of what's still being copied: a scan leaves out .part, and the rest
// makes it certainly ours, so one an interrupted run left can be deleted.
inline constexpr std::string_view kPartSuffix = ".band3-drop.part";
inline constexpr std::string_view kLockName = "band3-drop.lock";

// a dropped folder with more than either is asked about first
inline constexpr size_t kAskSongs = 50;
inline constexpr uint64_t kAskBytes = uint64_t{5} << 30;
// left free on the drive, over what the songs take
inline constexpr uint64_t kSpareBytes = uint64_t{100} << 20;

// what isn't a song but the player may have taken for one
enum class Other {
    kArchive,      // .rar or .7z
    kGameVersion,  // the game, Deluxe or a title update
    kDiscImage,
    kSave,
    kPs3,
    kWii,
};

// a package the library has
struct KnownPackage {
    std::filesystem::path file;
    size_t songs = 1;
};
struct Library {
    std::map<std::string, KnownPackage> packages;  // by content ID
    std::set<int32_t> song_ids;
};

// where songs go, and what AddDrop asks of band3
struct Places {
    // the content_folders setting's, in its order
    std::vector<std::filesystem::path> content_folders;
    // others band3 lists songs from (its imports)
    std::vector<std::filesystem::path> own_folders;
    std::filesystem::path user_data;
    // the songs there are; called once, and only for a drop with songs in it
    std::function<Library()> library;
    // free bytes on a folder's drive; none when it can't tell
    std::function<std::optional<uint64_t>(const std::filesystem::path&)> free_space;
    // band3 is closing
    std::function<bool()> stop;
    size_t ask_songs = kAskSongs;
    uint64_t ask_bytes = kAskBytes;
};

// the player's answer about big folders
enum class Choice {
    kAsk,   // not asked yet: AddDrop stops at one, having copied nothing
    kCopy,  // copy their songs too
};

struct Report {
    // The dropped folders to ask about; with any, nothing else was done.
    std::vector<std::filesystem::path> ask;

    size_t added = 0;       // songs in the packages added
    size_t converting = 0;  // Clone Hero and YARG songs, which need converting
    size_t already = 0;     // the library has the same one
    size_t versions = 0;    // the library has the song, in another package
    std::vector<std::string> names;  // of the songs added, in order
    // songs that should have been added and weren't, and what went wrong, a line each
    size_t failed = 0;
    std::vector<std::string> problems;
    // free space short of what the songs need; none were copied
    uint64_t missing = 0;
    // no content folder to copy to
    bool no_folder = false;
    bool stopped = false;

    std::map<Other, std::string> others;   // the first of each, by name
    std::vector<std::string> nothing_in;   // dropped things without a song or an Other

    // what the game is to take in: packages, and whether to look for Clone Hero songs
    std::vector<std::filesystem::path> packages;
    // for the log: what happened to each thing, a line each
    std::vector<std::string> log;
};

// Does a drop. Reads and copies files, so on a thread of its own.
Report AddDrop(const std::vector<std::filesystem::path>& dropped, Choice choice, const Places& places);

// Deletes what an interrupted run left half copied in `added`, unless another
// band3 is copying there now. How many.
size_t CleanLeftovers(const std::filesystem::path& added);

// a package's songs by its songs.dta; none when it hasn't one, or can't be read
std::vector<DtaSong> SongsIn(const std::filesystem::path& package);

// `path` in a form Windows takes past 260 characters (\\?\C:\...), and back;
// the same path elsewhere
std::filesystem::path LongPath(const std::filesystem::path& path);
std::filesystem::path PlainPath(const std::filesystem::path& path);

// a whole drive: its root folder, or a network share's
bool IsDriveRoot(const std::filesystem::path& path);

// What the player is told
struct Message {
    std::string title;
    std::string line;
    std::string detail;
    bool problem = false;  // something went wrong or there was nothing to add
};

// why Clone Hero songs wait, for the message
enum class Conversion {
    kRunning,
    kAtStart,     // in the launcher: once the game starts
    kPaused,
    kNeedsAnswer, // the converter's download needs a yes
    kDeclined,
    kUnsupported,
};

// the result of a drop
Message ResultMessage(const Report& report, Conversion conversion);
// that a drop is being looked through and copied
Message StartMessage();
// the question about `folders`, `in_game` or in the launcher
Message AskMessage(const std::vector<std::filesystem::path>& folders, bool in_game);
// that they're used where they are
Message UsedMessage(const std::vector<std::filesystem::path>& folders, bool in_game);

// Held by whoever copies into `added`, so another band3 doesn't take what's
// being copied for leftovers. The file goes with it.
class DropLock {
public:
    explicit DropLock(const std::filesystem::path& added);  // tries once
    ~DropLock();
    DropLock(const DropLock&) = delete;
    DropLock& operator=(const DropLock&) = delete;
    bool held() const;

private:
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    std::filesystem::path path_;
    int fd_ = -1;
#endif
};

}
