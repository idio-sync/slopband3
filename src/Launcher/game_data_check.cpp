#include "game_data_check.h"
#include <cctype>
#include <string>
#include <string_view>
#include <system_error>
#include "src/Content/archive_parts.h"
#include "src/Content/disc_image.h"
#include "src/Content/game_version.h"

namespace band3::launcher {

namespace fs = std::filesystem;

namespace {

// Games on Demand and USB copies keep the game in a folder named for its
// title id, with the package in its 00007000 folder
constexpr std::string_view kTitleFolder = "45410914";
constexpr std::string_view kGodFolder = "00007000";

std::string LowerExtension(const fs::path& file) {
    const std::u8string ext = file.extension().u8string();
    std::string out(ext.begin(), ext.end());
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool IsPackedArchive(const fs::path& file) {
    const std::string ext = LowerExtension(file);
    return ext == ".zip" || ext == ".7z" || ext == ".rar";
}

bool Named(const fs::path& path, std::string_view name) {
    return path.filename().u8string() == std::u8string(name.begin(), name.end());
}

// a folder without default.xex: what it holds instead, when that's a copy of
// the game band3 can't play as it is
GameDataCheck WhyNoXex(const fs::path& root) {
    auto fail = [](GameDataProblem problem) { return GameDataCheck{false, problem}; };
    if (Named(root, kTitleFolder) || (Named(root, kGodFolder) && Named(root.parent_path(), kTitleFolder))) {
        return fail(GameDataProblem::kGamesOnDemand);
    }
    fs::path disc_image;
    bool archive = false, god = false;
    std::error_code ec;
    fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type_ec;
        const fs::path& path = it->path();
        if (it->is_directory(type_ec)) {
            if (fs::is_regular_file(path / "gen" / "main_xbox.hdr", type_ec)) {
                return {false, GameDataProblem::kGameInSubfolder, path};
            }
            god = god || Named(path, kTitleFolder);
        } else if (it->is_regular_file(type_ec)) {
            if (disc_image.empty() && IsDiscImage(path)) disc_image = path;
            archive = archive || IsPackedArchive(path);
        }
    }
    if (!disc_image.empty()) return {false, GameDataProblem::kDiscImageInside, disc_image};
    if (god) return fail(GameDataProblem::kGamesOnDemand);
    if (archive) return fail(GameDataProblem::kPackedArchive);
    return fail(GameDataProblem::kXexMissing);
}

}  // namespace

bool IsDiscImage(const fs::path& file) { return LowerExtension(file) == ".iso"; }

GameDataCheck CheckGameData(const fs::path& root) { return CheckGameData(root, content::CurrentVersionSettings()); }

GameDataCheck CheckGameData(const fs::path& root, const content::VersionSettings& settings) {
    auto fail = [](GameDataProblem problem) { return GameDataCheck{false, problem}; };
    const content::Game game = content::OpenGame(root, settings);
    const content::GameCopy& copy = game.copy;
    if (copy.kind == content::CopyKind::kNone) {
        if (!copy.error.empty()) {
            // a Games on Demand package that didn't open, found by its header
            const bool god = content::ReadGodHeader(copy.file).has_value();
            if (god || IsDiscImage(root)) {
                GameDataCheck check = fail(god ? GameDataProblem::kGamesOnDemand : GameDataProblem::kDiscImage);
                check.detail = copy.error;
                return check;
            }
            // the archive itself, typed in or pasted as the folder
            if (IsPackedArchive(root)) return fail(GameDataProblem::kPackedArchive);
        }
        return fail(GameDataProblem::kFolderMissing);
    }
    const bool folder = copy.kind == content::CopyKind::kFolder;
    if (!game.files->HasFile("default.xex")) {
        return folder ? WhyNoXex(root) : fail(GameDataProblem::kXexNotRockBand3);
    }
    const auto xex = content::ReadXexIdentity(*game.files, "default.xex");
    if (!xex || !xex->IsRockBand3()) return fail(GameDataProblem::kXexNotRockBand3);
    // the copy before its version: adding one to a copy that's cut short
    // wouldn't make it play
    if (!game.files->HasFile("gen/main_xbox.hdr")) return fail(GameDataProblem::kArchiveMissing);
    std::vector<std::string> bad;
    for (const char* header : {"gen/main_xbox.hdr", "gen/patch_xbox.hdr"}) {
        // the version's own were checked as it was found
        if (game.added && std::string_view(header) == "gen/patch_xbox.hdr") continue;
        const auto parts = content::BadArchiveParts(game.files, header, folder ? copy.file / header : copy.file);
        bad.insert(bad.end(), parts.begin(), parts.end());
    }
    if (!bad.empty()) {
        GameDataCheck check = fail(GameDataProblem::kArchivePartMissing);
        check.bad_parts = std::move(bad);
        return check;
    }
    if (game.missing) {
        GameDataCheck check = fail(GameDataProblem::kVersionMissing);
        check.version = *game.missing;
        check.detail = game.missing_why;
        return check;
    }
    if (!xex->Runs()) return fail(GameDataProblem::kXexWrongVersion);
    return {};
}

const char* DescribeProblem(GameDataProblem problem) {
    switch (problem) {
        case GameDataProblem::kNone:
            return "";
        case GameDataProblem::kFolderMissing:
            return "band3 can't find your copy of the game. It may have been moved or renamed, or its "
                   "drive isn't plugged in.";
        case GameDataProblem::kXexMissing:
            return "Rock Band 3 isn't in there. Choose the .iso, the Games on Demand copy or the "
                   "folder the game was extracted to.";
        case GameDataProblem::kXexNotRockBand3:
            return "This is a different game. Choose the folder with Rock Band 3's files in it.";
        case GameDataProblem::kXexWrongVersion:
            return "This copy needs an update before band3 can run it. Add Title Update 5 or Rock "
                   "Band 3 Deluxe.";
        case GameDataProblem::kVersionMissing:
            return "The game version band3 is set to use can't be used.";
        case GameDataProblem::kArchiveMissing:
            return "The gen folder is missing, so most of the game isn't here. Choose the .iso itself, "
                   "or extract the whole disc again.";
        case GameDataProblem::kArchivePartMissing:
            return "Some of the game's files are missing or cut short. Copy or extract the game again.";
        case GameDataProblem::kDiscImage:
            return "band3 can't read this .iso. It may be damaged, or not fully copied or downloaded.";
        case GameDataProblem::kGamesOnDemand:
            return "band3 can't read this Games on Demand copy. It needs the file in the 00007000 "
                   "folder and everything in the .data folder next to it.";
        case GameDataProblem::kDiscImageInside:
            return "There's an .iso in this folder. Choose the .iso itself.";
        case GameDataProblem::kPackedArchive:
            return "The game here is still zipped. Unzip it, then choose the .iso or folder you get.";
        case GameDataProblem::kGameInSubfolder:
            return "Rock Band 3 is in a folder inside this one. Choose that folder.";
    }
    return "";
}

std::string DescribeCheck(const GameDataCheck& check) {
    std::string text = DescribeProblem(check.problem);
    if (check.problem == GameDataProblem::kVersionMissing) {
        return std::string("band3 is set to use ") + content::VersionName(check.version) + ". " + check.detail;
    }
    if (!check.detail.empty()) text += " The file " + check.detail + ".";
    if (check.problem != GameDataProblem::kArchivePartMissing || check.bad_parts.empty()) return text;
    // a few by name: a copy that stopped early can miss most of them
    constexpr size_t kNamed = 4;
    text += " In gen: ";
    for (size_t i = 0; i < check.bad_parts.size() && i < kNamed; i++) {
        if (i) text += ", ";
        text += check.bad_parts[i];
    }
    if (check.bad_parts.size() > kNamed) {
        text += " and " + std::to_string(check.bad_parts.size() - kNamed) + " more";
    }
    return text + ".";
}

const char* ProblemTitle(GameDataProblem problem) {
    switch (problem) {
        case GameDataProblem::kXexNotRockBand3: return "Wrong default.xex";
        case GameDataProblem::kXexWrongVersion: return "Game version needed";
        case GameDataProblem::kVersionMissing: return "Game version missing";
        case GameDataProblem::kArchiveMissing:
        case GameDataProblem::kArchivePartMissing: return "Game files incomplete";
        case GameDataProblem::kDiscImage: return "Disc image can't be read";
        case GameDataProblem::kDiscImageInside: return "Choose the .iso itself";
        case GameDataProblem::kGamesOnDemand: return "Games on Demand copy can't be read";
        case GameDataProblem::kPackedArchive: return "Game still packed";
        case GameDataProblem::kGameInSubfolder: return "One folder too high";
        default: return "Rock Band 3 not found";
    }
}

}
