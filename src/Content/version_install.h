#pragma once
// Adding a version of the game (src/Content/game_version.h) to band3 from
// files the player has: a .zip, a folder or a default.xex with gen beside it.
// Title Update 5 can also be the package an Xbox 360 downloads, zipped or not,
// whose default.xexp goes on the disc's default.xex (src/Content/tu5_xex.h).
//
// In game_versions:
//   tu5/, deluxe/       the version's three files, and version.toml
//   deluxe.previous/    the Deluxe before the last one added, to go back to
//   adding.tmp/         one being added, until all of it is there
//   download.zip(.part) one being downloaded (src/Launcher/version_job.h)
//   *.swap/, *.older/   versions out of the way while others take their place

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "src/Content/game_source.h"
#include "src/Content/game_version.h"
#include "src/Net/zip_reader.h"

namespace band3::content {

inline constexpr const char* kDownloadedZip = "download.zip";

// files that can be added, as InspectVersion found them
struct VersionCandidate {
    struct File {
        std::string name;  // where it goes: "default.xex", "gen/patch_xbox.hdr"...
        uint64_t size = 0;
        std::filesystem::path path;  // from a folder
        zip::Entry entry;            // from a zip
        // out of an Xbox 360's package, or made for it; the others unused then
        std::shared_ptr<const std::vector<uint8_t>> bytes{};
    };
    std::string from;           // what the player picked, by name alone
    std::filesystem::path zip;  // empty when they're in a folder
    GameVersion version = GameVersion::kTu5;
    // false for a Deluxe whose executable band3 wasn't built from or tried
    // with: it may do things band3 doesn't
    bool known_xex = true;
    std::vector<File> files;
    uint64_t size = 0;  // of them all
    // why they can't be added, for the player; empty when they can
    std::string error;
};

// what an Xbox 360's own Title Update 5 needs, to become a whole default.xex
struct UpdateBase {
    std::shared_ptr<const GameSource> copy;  // the player's copy, whose default.xex it goes on; may be null
    // MakeTu5Xex (src/Content/tu5_xex.h)
    std::function<std::string(std::span<const uint8_t> disc_xex, std::span<const uint8_t> xexp,
                              std::vector<uint8_t>& xex)>
        make_xex;
};

// Looks through what the player picked, also one folder down. Which version
// it is comes from the files, not from what the player said.
VersionCandidate InspectVersion(const std::filesystem::path& picked, const UpdateBase& base = {});

// Rock Band 3's update packages in a folder, named as an Xbox 360 names them
// ("tu00000001_00000000"), by name
std::vector<std::filesystem::path> TitleUpdatesIn(const std::filesystem::path& folder);
// whether there's one where a console keeps it in here: 45410914/000B0000, or
// from a folder inside that
bool HoldsTitleUpdate(const std::filesystem::path& folder);

// whether band3 was built from or tried with a Deluxe default.xex with this CRC-32
bool IsKnownDeluxeXex(uint32_t crc32);

// how far along: bytes of `total` written; false stops it
using InstallProgress = std::function<bool(uint64_t done, uint64_t total)>;

// Adds it, in place of the one there; a Deluxe replaced by another build is
// kept as deluxe.previous. `date` is written to version.toml. "" when it's
// done, or why not, for the player, with what was there as it was. Blocks.
std::string InstallVersion(const VersionCandidate& candidate, const std::filesystem::path& versions_folder,
                           std::string_view date, const InstallProgress& progress = {});

// what version.toml says of an added version
struct VersionNote {
    std::string build;  // Deluxe's "r1799"; empty for Title Update 5
    std::string from;   // the file or folder it was added from, its name alone
    std::string date;
};
VersionNote ReadVersionNote(const std::filesystem::path& folder);

// the Deluxe there is to go back to
std::optional<AddedVersion> PreviousDeluxe(const std::filesystem::path& versions_folder);
// the two change places. "" when it's done, or why not.
std::string GoBackToPreviousDeluxe(const std::filesystem::path& versions_folder);

// Puts back what adding or going back left partway when band3 was closed, and
// clears its leftovers. As band3 starts.
void RecoverVersions(const std::filesystem::path& versions_folder);

}  // namespace band3::content
