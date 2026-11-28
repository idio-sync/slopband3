// Clone Hero and YARG songs (a folder holding song.ini and notes.mid or
// notes.chart, or one .sng file) in the content folders: finding them, what
// Content Import's converter (tools/content_import/games/clonehero.py) has
// made of them (clonehero_manifest.json), and which need converting. Each
// song becomes one single-song STFS package in
// <user data>/imports/clonehero/songs/, which the content scan reads like
// the Rock Band 1/2 imports. Nothing here writes into a content folder.
//
// Pure C++ (no ReXGlue SDK or UI headers), tested in band3_tests;
// clonehero_import.h runs the converter in the game.

#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace band3::content::clonehero {

// The converter's recipe: a package built by another is built again. Must
// match RECIPE_VERSION in tools/content_import/games/clonehero.py (a Python
// test reads this line).
inline constexpr int kCloneHeroRecipeVersion = 2;
inline constexpr int kSchemaVersion = 1;
// the runner's `game` and the import log's name
inline constexpr std::string_view kGame = "clonehero";

// <user data>/imports/clonehero and what's in it
std::filesystem::path Folder(const std::filesystem::path& user_data);
std::filesystem::path SongsFolder(const std::filesystem::path& user_data);
std::filesystem::path ManifestPath(const std::filesystem::path& user_data);
// the player's answers: Pause, the download, Rebuild all
std::filesystem::path SettingsPath(const std::filesystem::path& user_data);
// what C++ hands the converter (songs.json, --skip-songs)
std::filesystem::path RequestPath(const std::filesystem::path& user_data);
std::filesystem::path SkipSongsPath(const std::filesystem::path& user_data);

enum class SourceKind { kFolder, kSng };
std::string_view KindName(SourceKind kind);  // "folder" or "sng"

// a song in a content folder
struct FoundSong {
    std::filesystem::path source;  // the folder, or the .sng file
    SourceKind kind = SourceKind::kFolder;
    // the regular files directly in the folder, or the .sng: their bytes
    // together, and the latest last write among them, in Unix seconds
    uint64_t size = 0;
    int64_t mtime = 0;
};

// the manifest's key for a source: its path as UTF-8, as it was found
std::string SourceKey(const std::filesystem::path& source);
std::filesystem::path SourcePath(std::string_view key);

// whether names (the regular files directly in a folder, any case) make it a
// song: song.ini and a chart the converter takes (its find_chart): notes.mid,
// notes.midi or any .chart
bool IsSongFolderListing(const std::vector<std::string>& names);
// a folder or .sng with its size and time as FoundSong counts them; nullopt
// if it isn't one (any longer)
std::optional<FoundSong> ReadSource(const std::filesystem::path& source, SourceKind kind);

// Every song in folders and their subfolders, by source path, each once
// (folders that overlap meet the same song twice). As the package scan:
// symlinks and junctions aren't followed, and what's in a package's place
// (package_scan.h's IsSetAside: .part, .setaside...) is left out, folders so
// named with what's in them. Nothing under exclude_root (band3's own
// imports) is looked at. `problems` gets a line per folder that couldn't be
// read.
std::vector<FoundSong> FindSongs(const std::vector<std::filesystem::path>& folders,
                                 const std::filesystem::path& exclude_root,
                                 std::vector<std::string>* problems = nullptr);

// clonehero_manifest.json, which the converter writes after each song
struct ManifestEntry {
    SourceKind kind = SourceKind::kFolder;
    uint64_t size = 0;
    int64_t mtime = 0;
    std::string status;  // "built", "failed" or "skipped"
    std::string reason;  // for the player; empty when built
    std::string shortname;
    int64_t song_id = 0;
    std::string package;  // relative to Folder(): "songs/ch_....stfs"
    std::string sha256;
    int recipe_version = 0;
    std::string name;
    std::string artist;
};

struct Manifest {
    int schema_version = kSchemaVersion;
    int recipe_version = kCloneHeroRecipeVersion;
    std::map<std::string, ManifestEntry> songs;  // by SourceKey
};

std::optional<Manifest> ParseManifest(std::string_view json);
std::string FormatManifest(const Manifest& manifest);
// none (an empty manifest) when there's no file or it can't be read
Manifest ReadManifest(const std::filesystem::path& user_data);
// as ReadManifest, and whether it was read: true too when there's no file;
// false for one that couldn't be read or parsed
Manifest ReadManifest(const std::filesystem::path& user_data, bool* read_ok);
// atomically (a temporary file renamed over it); "" or why not
std::string WriteManifest(const std::filesystem::path& user_data, const Manifest& manifest);

// an entry's package, inside SongsFolder only; empty for one that names
// anything else (an absolute path, "..", another folder)
std::filesystem::path PackagePath(const std::filesystem::path& user_data, const ManifestEntry& entry);

// the entry was made from the song as it is now (size, time and recipe), and
// a built one's package is there (or set aside by the player: PackageKept); a
// failed one that is up to date isn't tried again, a skipped one always is (the
// song whose id it would take may be gone)
bool IsUpToDate(const ManifestEntry& entry, const FoundSong& song, const std::filesystem::path& user_data);
// a built entry's package is there, or the player set it aside (Duplicates:
// X.setaside, or X.setaside-next until the next start does it), so it isn't
// converted again
bool PackageKept(const std::filesystem::path& user_data, const ManifestEntry& entry);

// songs.json for `content_import clonehero --songs`:
// {"schema_version":1,"songs":[{"source":,"kind":,"size":,"mtime":}]}
std::string FormatSongsJson(const std::vector<FoundSong>& songs);

// What the found songs need. A built song whose source has changed while its
// old package is still listed in the game waits for the next start, when the
// old package goes before it's opened (PlanStartup): the game may have it
// open, so it can't be replaced now.
struct ConversionPlan {
    std::vector<FoundSong> convert;
    size_t up_to_date = 0;
    std::vector<FoundSong> next_start;
};
ConversionPlan PlanConversion(const std::vector<FoundSong>& found, const Manifest& manifest,
                              const std::filesystem::path& user_data);

// the player's answers, settings.json beside the manifest
enum class Consent { kUnasked, kYes, kNo };
struct Settings {
    bool paused = false;
    // to downloading what the converter needs (Content Import's runtime)
    Consent consent = Consent::kUnasked;
    // Rebuild all, done at the next start before any package is opened
    bool rebuild_pending = false;
};
std::optional<Settings> ParseSettings(std::string_view json);
std::string FormatSettings(const Settings& settings);
Settings ReadSettings(const std::filesystem::path& user_data);
std::string WriteSettings(const std::filesystem::path& user_data, const Settings& settings);

// What the start does before the content scan reads SongsFolder, while no
// package is open: packages of songs gone from the content folders (a source
// that isn't there, in a content folder that is, or in none of them now), of
// songs that changed when they'll be converted again this run (`converting`),
// and, with Rebuild all asked for, every one.
struct StartupPlan {
    std::vector<std::string> drop;  // manifest keys
    size_t orphans = 0;
    size_t changed = 0;
    bool rebuild_all = false;
    // packages (*.stfs) in SongsFolder that no entry names: a converter stopped
    // between writing one and the manifest. Only when the manifest was read
    // (or there is none), never on one that couldn't be parsed.
    bool remove_strays = false;
};
StartupPlan PlanStartup(const Manifest& manifest, const std::vector<std::filesystem::path>& content_folders,
                        bool converting, bool rebuild_all);

// Does it: deletes the dropped entries' packages (only ever in SongsFolder,
// set aside ones too), any *.part a cancelled conversion left there, the strays
// (remove_strays), and, for Rebuild all, every file in it, then writes the
// manifest without those entries. "" or why not; `removed` counts the files
// deleted.
std::string ApplyStartup(const std::filesystem::path& user_data, Manifest& manifest, const StartupPlan& plan,
                         size_t* removed = nullptr);

// the left out songs, for the Content Import entry: by name where the
// manifest has one, else the source's folder or file name
struct LeftOutSong {
    std::string title;
    std::string reason;
    std::string source;
};
std::vector<LeftOutSong> LeftOut(const Manifest& manifest);
size_t BuiltCount(const Manifest& manifest, const std::filesystem::path& user_data);

// the converter's --jobs for a machine with `hardware_threads` (0 when
// unknown): half of them, from 1 to 4
int ConverterJobs(unsigned hardware_threads);

// <Folder>/convert.lock, held exclusively by whoever changes SongsFolder and
// the manifest: the converter while it runs (games/clonehero.py's
// ConvertLock), and band3 at its start while it deletes packages. Byte 0
// locked with LockFileEx on Windows, flock elsewhere; the system lets go when
// the process ends, so a stale lock file is never in the way.
inline constexpr std::string_view kLockFileName = "convert.lock";
class ConvertLock {
public:
    // tries once, without waiting
    explicit ConvertLock(const std::filesystem::path& user_data);
    ~ConvertLock();
    ConvertLock(const ConvertLock&) = delete;
    ConvertLock& operator=(const ConvertLock&) = delete;
    bool held() const { return held_; }

private:
    bool held_ = false;
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};

}  // namespace band3::content::clonehero
