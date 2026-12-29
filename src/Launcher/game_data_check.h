#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "src/Content/game_version.h"

// Whether a folder looks like Rock Band 3's game data: the extracted disc,
// with default.xex and the gen/ folder of archives beside it. The SDK only
// checks for default.xex, so a folder without gen/ used to fail inside the game.
// The xex must also be the build band3 is recompiled from, Title Update 5's
// (Rock Band 3 Deluxe patches that one): any other runs band3's code against
// data it wasn't built for, and crashes as it starts (issue #5). A version
// added to band3 (src/Content/game_version.h) counts as the copy's own.
// Every .ark part the archive headers list must be there too, at least as big
// as the header says: a copy missing one (an extraction cut off, a part not
// copied) passed, and crashed reading the first file the game wanted from it,
// an #include of a config file at boot (the crash reported 2026-12-19).

namespace band3::launcher {

// the first thing missing, in this order
enum class GameDataProblem {
    kNone,
    kFolderMissing,
    kXexMissing,
    kXexNotRockBand3,  // not an XEX2 file, or another game's
    kArchiveMissing,   // gen/main_xbox.hdr
    // a part of the archive, or of the title update's (gen/patch_xbox.hdr),
    // isn't beside its header or is shorter than the header says: `bad_parts`
    kArchivePartMissing,
    kVersionMissing,   // the version chosen (game_version) isn't added, or not whole: `version`, `detail`
    // Rock Band 3, but not Title Update 5's build (the disc's, say), and no
    // version added to play it with
    kXexWrongVersion,
    // no default.xex, and the copy is in a form band3 can't play, which players
    // who skipped the instructions pick: what they have, so the message says
    // what to do with it
    kDiscImage,        // an .iso band3 can't open: `detail`
    kGamesOnDemand,    // a Games on Demand copy band3 can't open: `detail`, when it got that far
    kDiscImageInside,  // a folder holding an .iso: `nested`
    kPackedArchive,    // a .zip, .7z or .rar, never unpacked
    kGameInSubfolder,  // the game is in a folder inside this one: `nested`
};

struct GameDataCheck {
    bool ok = true;
    GameDataProblem problem = GameDataProblem::kNone;
    // kGameInSubfolder: the folder that holds it; kDiscImageInside: the .iso
    std::filesystem::path nested;
    // why a disc image couldn't be opened: a sentence's end, as GameCopy::error's.
    // kVersionMissing: why, a sentence
    std::string detail = {};
    content::GameVersion version = content::GameVersion::kTu5;
    // kArchivePartMissing: each part, as "main_xbox_3.ark (missing)" or
    // "main_xbox_4.ark (cut short)", in the headers' order
    std::vector<std::string> bad_parts;
};

// an Xbox 360 disc image, by its extension
bool IsDiscImage(const std::filesystem::path& file);

// the copy at `root`, with the version OpenGame puts over it
GameDataCheck CheckGameData(const std::filesystem::path& root);
// the same with other settings than the ones OpenGame goes by now
GameDataCheck CheckGameData(const std::filesystem::path& root, const content::VersionSettings& settings);

// what's wrong, as a sentence for the player; empty for kNone
const char* DescribeProblem(GameDataProblem problem);
// the same, with the parts named for kArchivePartMissing and the version for
// kVersionMissing
std::string DescribeCheck(const GameDataCheck& check);
// a heading for it: "Wrong default.xex", "Disc image not extracted"
const char* ProblemTitle(GameDataProblem problem);

}
