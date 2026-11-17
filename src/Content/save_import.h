// Importing a Rock Band 3 save from an Xbox 360, and putting back the saves
// it replaced.
//
// The 360 keeps the save as an STFS package ("CON"), Content/<XUID>/45410914/
// 00000001/band3, with one file in it, save.dat. The SDK keeps the same
// content unpacked: <user data>/<XUID>/45410914/00000001/band3/save.dat, with
// its XCONTENT_AGGREGATE_DATA in .../Headers/00000001/band3.header. save.dat
// isn't tied to a console or a profile: LoadMemcardAction reads revisions
// 0x8F to 0x98 with the game's own fixed cipher (rb3-xenon,
// src/band3/meta_band/BandMemcardAction.cpp), so the file itself is the save.
//
// The game holds the profile it loaded and saves it over anything written
// meanwhile, so an import is staged (<user data>/save_import/pending) and
// applied at the next start, before the game mounts its saves (OnPostSetup).
// Applying copies the save it replaces to <user data>/save_backups/<when>/
// first; a restore stages a backup's save.dat the same way.

#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace band3::save_import {

// the save revisions Rock Band 3 (TU5) loads
inline constexpr uint32_t kOldestRevision = 0x8F;
inline constexpr uint32_t kNewestRevision = 0x98;
// far over a real save (4.4 MB at 0x98), to turn down a wrong file early
inline constexpr uint64_t kMaxSaveBytes = 16ull << 20;

struct Inspection {
    bool ok = false;
    // from a CON package; otherwise the file was a save.dat itself
    bool package = false;
    uint32_t revision = 0;
    // why it can't be imported, when !ok
    std::string problem;
    // save.dat's bytes, when ok
    std::vector<uint8_t> save;
};

// what file is: a 360 save package of Rock Band 3's with a save.dat the game
// reads, or such a save.dat itself
Inspection Inspect(const std::filesystem::path& file);
// the checks on a save.dat's own bytes: "" or why the game wouldn't read it
std::string CheckSave(std::span<const uint8_t> save, uint32_t* revision = nullptr);

// Staging. "" or why not, for each that can fail.

// stages `save` to replace the current save of the profile `xuid` at the
// next start (0: the profile folder with Rock Band 3's content, as before
// there were profiles); `source` says where it came from (a file's name, a
// backup), for the log and the backups
std::string Stage(const std::filesystem::path& user_data, std::span<const uint8_t> save,
                  std::string_view source, uint64_t xuid = 0);

struct Pending {
    std::string source;
    // the profile it's for; 0 as Stage's
    uint64_t xuid = 0;
};
// the import staged, if there is a whole one
std::optional<Pending> FindPending(const std::filesystem::path& user_data);
// drops the import staged; true if there was one
bool CancelPending(const std::filesystem::path& user_data);

struct ApplyResult {
    // nothing was staged
    bool nothing = true;
    bool applied = false;
    std::string source;
    // the backup made of the save replaced (none when there wasn't one)
    std::filesystem::path backup;
    std::string problem;
};
// Puts the import staged in place of the current save, backing it up first
// to save_backups/<stamp> (or <stamp>-2 ...). Run before the game mounts its
// saves. On a failure the current save is as it was, the import stays staged,
// and LastProblem says why.
ApplyResult ApplyPending(const std::filesystem::path& user_data, std::string_view stamp);
// why the last ApplyPending failed, until one succeeds or the import is
// cancelled; "" when it didn't
std::string LastProblem(const std::filesystem::path& user_data);

// the local time as a backup's name: 2026-11-12_143005
std::string NowStamp();

struct Backup {
    std::filesystem::path folder;
    // its folder's name (NowStamp's)
    std::string stamp;
    uint64_t size = 0;
    // what replaced it ("before importing <source>")
    std::string note;
    // the profile it was; 0 for a backup from before there were profiles
    uint64_t xuid = 0;
};
// every backup with a save.dat in it, newest first
std::vector<Backup> Backups(const std::filesystem::path& user_data);
// stages a backup's save.dat, which ApplyPending then puts back, for the
// profile `xuid` (0: the one it was)
std::string StageRestore(const std::filesystem::path& user_data, const Backup& backup, uint64_t xuid = 0);

// the folder the SDK keeps the save package in: the profile folder with Rock
// Band 3's content (B13EBABEBABEBABE, the SDK's, if there are several or none)
std::filesystem::path SavePackageFolder(const std::filesystem::path& user_data);
// the XCONTENT_AGGREGATE_DATA the SDK writes for the save package
std::vector<uint8_t> SaveHeader();

}
