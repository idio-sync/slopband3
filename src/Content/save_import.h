// Importing a Rock Band 3 save from an Xbox 360, the backups of saves, and
// putting one back.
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
//
// Each start also copies every profile's save there (BackUpSaves), so a bad
// autosave or a crash costs an evening at most. A backup's folder:
//   band3/save.dat   the save package, as in the profile's folder
//   band3.header     its header
//   note.txt         what it was made for
//   xuid.txt         the profile's XUID
//   written.txt      when the save was last written, as NowStamp's
//   automatic.txt    only in one a start made: a number, higher in newer ones.
//                    Those are the only ones band3 deletes.
// (a deleted profile's whole folder goes there too: profiles.h, BackUpFolder)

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
// far over a real save, to turn down a wrong file early
inline constexpr uint64_t kMaxSaveBytes = 16ull << 20;
// every save of kNewestRevision: ProfileMgr::Init adds up the most of
// everything a save can hold, and the game always writes that much. It loads a
// shorter one without a word, the rest being whatever its buffer held.
inline constexpr uint64_t kNewestSaveBytes = 4434217;
// Where a save of kNewestRevision has the scores (SongStatusMgr), which
// BandProfile::SaveFixed encrypts: a seed of 4 bytes, little-endian, picked at
// random for every save, then kScoresBytes scrambled with it (Rand2).
inline constexpr size_t kScoresAt = 2912547;
inline constexpr size_t kScoresBytes = 1422136;
// the automatic backups kept of each profile
inline constexpr size_t kAutomaticKept = 10;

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
// Whether two saves hold the same: the same bytes, or the same once the scores
// are unscrambled. The game saves on its way to the main menu though nothing
// was played, and the new seed changes all of the scores' bytes. False when it
// can't be told (another revision or size, whose scores' place isn't known).
bool SameProgress(std::span<const uint8_t> a, std::span<const uint8_t> b);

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
    // what it was made for ("before importing <source>")
    std::string note;
    // the profile it was; 0 for a backup from before there were profiles
    uint64_t xuid = 0;
    // when the save in it was last written, as NowStamp's; "" for a backup
    // from before that was kept
    std::string written;
    // its number among the automatic backups, higher in newer ones whatever
    // the clock said; none for any other backup
    std::optional<uint64_t> automatic;
};
// every backup with a save.dat in it, newest first
std::vector<Backup> Backups(const std::filesystem::path& user_data);
// a backup in a list: when its save is from, whose it is (`profile`, "" to
// leave it out), and what it was made for
struct BackupText {
    std::string label;
    std::string detail;
};
BackupText Describe(const Backup& backup, std::string_view profile);

// what BackUpSaves did about one profile's save
struct StartBackup {
    uint64_t xuid = 0;
    // the backup made; empty when the save is as its newest backup has it, or
    // it couldn't be made
    std::filesystem::path folder;
    // the old automatic backups deleted for it
    int deleted = 0;
    // the save isn't one the game can read whole: not backed up, and the
    // older backups all kept
    bool damaged = false;
    // what went wrong, in making it or in deleting an old one
    std::string problem;
};
// Copies the save of every profile to save_backups/<stamp> (or <stamp>-2 ...)
// and keeps kAutomaticKept such copies of each. Run at a start, after
// ApplyPending and before the game mounts its saves. The saves themselves are
// only read; profiles without one are left out.
std::vector<StartBackup> BackUpSaves(const std::filesystem::path& user_data, std::string_view stamp);

// stages a backup's save.dat, which ApplyPending then puts back, for the
// profile `xuid` (0: the one it was)
std::string StageRestore(const std::filesystem::path& user_data, const Backup& backup, uint64_t xuid = 0);

// the folder the SDK keeps the save package in: the profile folder with Rock
// Band 3's content (B13EBABEBABEBABE, the SDK's, if there are several or none)
std::filesystem::path SavePackageFolder(const std::filesystem::path& user_data);
// the XCONTENT_AGGREGATE_DATA the SDK writes for the save package
std::vector<uint8_t> SaveHeader();

}
