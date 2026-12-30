#pragma once
// The version of the game over the player's copy of it. band3 runs Title
// Update 5's executable, which a disc copy doesn't have, so its three files
// (default.xex, gen/patch_xbox.hdr and its .ark), or Rock Band 3 Deluxe's own
// three, are added once and kept in <user data>/game_versions/tu5 and deluxe
// (src/Content/version_install.h). They're read in place of the copy's, which
// is never touched.
//
// Everything on the host that reads the game's files opens them with OpenGame,
// so all of it sees the version the game runs. No SDK here, so the unit tests
// check it.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "src/Content/game_copy.h"
#include "src/Content/game_source.h"

namespace band3::content {

enum class GameVersion { kTu5, kDeluxe };

// "Title Update 5", "Rock Band 3 Deluxe"
const char* VersionName(GameVersion version);
// its folder in game_versions, and its value of the game_version setting: "tu5", "deluxe"
const char* VersionKey(GameVersion version);

// the game_version setting
enum class VersionChoice {
    kAuto,  // the copy's own files when band3 can run them, else an added TU5, else an added Deluxe
    kCopy,  // the copy's own, always
    kTu5,
    kDeluxe,
};
// kAuto for anything it doesn't know
VersionChoice VersionChoiceFrom(std::string_view setting);

// Which version `files` (default.xex and gen/ at its root) are: nullopt when
// band3 can't run the xex. Deluxe by its own file in the patch archive.
std::optional<GameVersion> VersionOf(const std::shared_ptr<const GameSource>& files);

// which Deluxe it is, as its version file gives it: "r1736+84a0b08"
struct DeluxeBuild {
    std::string version;  // "r1736"
    std::string commit;   // "84a0b08", the commit it was built from; empty when it names none
};
// out of dx/locale/gen/dx_version.dtb (decrypted), its rb3dx_version; nullopt
// without one
std::optional<DeluxeBuild> DeluxeBuildOf(std::span<const uint8_t> dtb);
// the same, read out of the patch archive in `files`
std::optional<DeluxeBuild> DeluxeBuildIn(const std::shared_ptr<const GameSource>& files);
// their version alone
std::optional<std::string> DeluxeVersion(std::span<const uint8_t> dtb);
std::optional<std::string> DeluxeVersionIn(const std::shared_ptr<const GameSource>& files);

// a version added to band3
struct AddedVersion {
    GameVersion version = GameVersion::kTu5;
    std::filesystem::path folder;
    // why it can't be used, a sentence ("Its gen/patch_xbox_0.ark is cut
    // short."); empty when it can
    std::string problem;
};
// the one in `versions_folder`; nullopt when it was never added
std::optional<AddedVersion> FindAdded(const std::filesystem::path& versions_folder, GameVersion version);

struct VersionSettings {
    std::filesystem::path folder;  // game_versions
    VersionChoice choice = VersionChoice::kAuto;
    bool operator==(const VersionSettings&) const = default;
};
// what OpenGame goes by, set as band3 starts and as the launcher changes it.
// Any thread.
void SetVersionSettings(VersionSettings settings);
VersionSettings CurrentVersionSettings();
// the files in game_versions changed
void NoteVersionsChanged();
// another number whenever the settings or the versions change: what was read
// from the game is read again then
uint64_t VersionRevision();

// the player's copy, and the version over it
struct Game {
    GameCopy copy;
    // the version added over it; nullopt when the copy's own files are used
    std::optional<AddedVersion> added;
    // never null: the copy's files with the version's over them
    std::shared_ptr<const GameSource> files;
    // the version chosen, when it isn't added or can't be used; `files` is
    // then the copy's alone, which isn't what the player asked for
    std::optional<GameVersion> missing;
    std::string missing_why;

    // the SDK can mount the copy itself
    bool PlainFolder() const { return copy.kind == CopyKind::kFolder && !added; }
};
Game OpenGame(const std::filesystem::path& path);
Game OpenGame(const std::filesystem::path& path, const VersionSettings& settings);

// The files of the game at `path` when they can't be read as a plain folder's
// (GameLayers::data, and what the SDK mounts); null when they can.
std::shared_ptr<const GameSource> GameDataFiles(const std::filesystem::path& path);

}  // namespace band3::content
