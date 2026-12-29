#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Content/game_source.h"

// Whether a folder looks like Rock Band 3's game data: the extracted disc,
// with default.xex and the gen/ folder of archives beside it. The SDK only
// checks for default.xex, so a folder without gen/ used to fail inside the game.
// The xex must also be the build band3 is recompiled from, Title Update 5's
// (Rock Band 3 Deluxe patches that one): any other runs band3's code against
// data it wasn't built for, and crashes as it starts (issue #5).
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
    kXexWrongVersion,  // Rock Band 3, but not Title Update 5's build (the disc's, say)
    kArchiveMissing,   // gen/main_xbox.hdr
    // a part of the archive, or of the title update's (gen/patch_xbox.hdr),
    // isn't beside its header or is shorter than the header says: `bad_parts`
    kArchivePartMissing,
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
    // why a disc image couldn't be opened: a sentence's end, as GameCopy::error's
    std::string detail = {};
    // kArchivePartMissing: each part, as "main_xbox_3.ark (missing)" or
    // "main_xbox_4.ark (cut short)", in the headers' order
    std::vector<std::string> bad_parts;
};

// an Xbox 360 disc image, by its extension
bool IsDiscImage(const std::filesystem::path& file);

GameDataCheck CheckGameData(const std::filesystem::path& root);

// what's wrong, as a sentence for the player; empty for kNone
const char* DescribeProblem(GameDataProblem problem);
// the same, with the parts named for kArchivePartMissing
std::string DescribeCheck(const GameDataCheck& check);
// a heading for it: "Wrong default.xex", "Disc image not extracted"
const char* ProblemTitle(GameDataProblem problem);

// What an xex's header says it is. A field the header doesn't have is 0.
struct XexIdentity {
    uint32_t title_id = 0;
    uint32_t version = 0;       // packed major.minor.build.qfe; TU5's is 0x501
    uint32_t pe_timestamp = 0;  // when the executable inside was linked: which build it is
};

// nullopt when the file can't be read or isn't an XEX2 file. Reads only the
// header, which isn't encrypted or compressed even when the image is.
std::optional<XexIdentity> ReadXexIdentity(const std::filesystem::path& xex);
// the same for a file of the game's ("default.xex")
std::optional<XexIdentity> ReadXexIdentity(const content::GameSource& files, std::string_view path);

}
