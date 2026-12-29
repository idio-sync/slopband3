#include "game_data_check.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include "src/Content/ark_archive.h"
#include "src/Content/disc_image.h"
#include "src/Content/game_copy.h"

namespace band3::launcher {

namespace fs = std::filesystem;

namespace {

// Title Update 5's executable, which every Rock Band 3 Deluxe xex keeps (they
// patch its code in place); the disc's is 0x4C5DE3A7
constexpr uint32_t kTu5PeTimestamp = 0x4E60C7FE;

// optional header keys; the low byte is the size in words, the value an offset
constexpr uint32_t kExecutionInfo = 0x00040006;  // media id, version, base version, title id
constexpr uint32_t kChecksumTimestamp = 0x00018002;

// the header is the start of the file, up to where the image begins; far less
// than this for any real xex (Rock Band 3's is 0x3000)
constexpr size_t kMaxHeader = 0x10000;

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

// A header's parts, read once and kept while the header's size and time stay
// the same (the launcher checks the folder every second). Nothing if it can't
// be read as Rock Band 3's: the game is left to make of it what it does.
std::optional<std::vector<content::ArkArchive::Part>> HeaderParts(const content::GameCopy& copy,
                                                                  const std::string& header) {
    struct Kept {
        fs::path file;
        uintmax_t size = 0;
        fs::file_time_type stamp;
        std::optional<std::vector<content::ArkArchive::Part>> parts;
    };
    static std::mutex mutex;
    static std::vector<Kept> kept;
    // an image's own size and time stand for a header's in it
    const bool folder = copy.kind == content::CopyKind::kFolder;
    const fs::path key = copy.file / header;
    const fs::path file = folder ? key : copy.file;
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    if (ec) return std::nullopt;
    const fs::file_time_type stamp = fs::last_write_time(file, ec);
    if (ec) return std::nullopt;
    std::lock_guard lock(mutex);
    auto it = std::find_if(kept.begin(), kept.end(), [&](const Kept& k) { return k.file == key; });
    if (it != kept.end() && it->size == size && it->stamp == stamp) return it->parts;
    std::string error;
    std::optional<std::vector<content::ArkArchive::Part>> parts;
    if (const auto ark = content::ArkArchive::Open(copy.files, header, error)) parts = ark->Parts();
    if (it == kept.end()) it = kept.insert(kept.end(), Kept{key});
    it->size = size;
    it->stamp = stamp;
    it->parts = parts;
    return parts;
}

// the parts of gen/'s archives that are missing or cut short
std::vector<std::string> BadParts(const content::GameCopy& copy) {
    std::vector<std::string> bad;
    for (const char* header : {"gen/main_xbox.hdr", "gen/patch_xbox.hdr"}) {
        const auto parts = HeaderParts(copy, header);
        if (!parts) continue;
        for (const auto& part : *parts) {
            const auto file = copy.files->Stat("gen/" + part.name);
            if (!file || file->directory) {
                bad.push_back(part.name + " (missing)");
            } else if (!file->complete || file->size < part.size) {
                bad.push_back(part.name + " (cut short)");
            }
        }
    }
    return bad;
}

// what a xex's first bytes say it is
std::optional<XexIdentity> IdentityIn(std::string_view header) {
    auto word = [&](size_t at) -> std::optional<uint32_t> {
        if (at + 4 > header.size()) return std::nullopt;
        const auto* b = reinterpret_cast<const unsigned char*>(header.data() + at);
        return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
    };
    if (word(0) != 0x58455832) return std::nullopt;  // "XEX2"
    const auto count = word(0x14);
    if (!count) return std::nullopt;

    XexIdentity id;
    for (uint32_t i = 0; i < *count && i < 64; i++) {
        const auto key = word(0x18 + i * 8);
        const auto value = word(0x1C + i * 8);
        if (!key || !value) return std::nullopt;
        if (*key == kExecutionInfo) {
            const auto version = word(*value + 4);
            const auto title_id = word(*value + 12);
            if (!version || !title_id) return std::nullopt;
            id.version = *version;
            id.title_id = *title_id;
        } else if (*key == kChecksumTimestamp) {
            const auto timestamp = word(*value + 4);
            if (!timestamp) return std::nullopt;
            id.pe_timestamp = *timestamp;
        }
    }
    return id;
}

}  // namespace

std::optional<XexIdentity> ReadXexIdentity(const std::filesystem::path& xex) {
    std::ifstream file(xex, std::ios::binary);
    if (!file) return std::nullopt;
    std::string header(kMaxHeader, '\0');
    file.read(header.data(), header.size());
    header.resize(static_cast<size_t>(file.gcount()));
    return IdentityIn(header);
}

std::optional<XexIdentity> ReadXexIdentity(const content::GameSource& files, std::string_view path) {
    const auto file = files.Open(path);
    if (!file) return std::nullopt;
    std::vector<uint8_t> header(kMaxHeader);
    const auto read = file->Read(0, header);
    if (!read) return std::nullopt;
    return IdentityIn(std::string_view(reinterpret_cast<const char*>(header.data()), *read));
}

bool IsDiscImage(const fs::path& file) { return LowerExtension(file) == ".iso"; }

GameDataCheck CheckGameData(const fs::path& root) {
    std::error_code ec;
    auto fail = [](GameDataProblem problem) { return GameDataCheck{false, problem}; };
    const content::GameCopy copy = content::OpenGameCopy(root);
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
    if (!copy.files->HasFile("default.xex")) {
        if (copy.kind == content::CopyKind::kFolder) return WhyNoXex(root);
        return fail(GameDataProblem::kXexNotRockBand3);
    }
    const auto xex = ReadXexIdentity(*copy.files, "default.xex");
    if (!xex || xex->title_id != content::kRockBand3Title) {
        return fail(GameDataProblem::kXexNotRockBand3);
    }
    if (xex->pe_timestamp != kTu5PeTimestamp) {
        return fail(GameDataProblem::kXexWrongVersion);
    }
    if (!copy.files->HasFile("gen/main_xbox.hdr")) {
        return fail(GameDataProblem::kArchiveMissing);
    }
    if (std::vector<std::string> bad = BadParts(copy); !bad.empty()) {
        GameDataCheck check = fail(GameDataProblem::kArchivePartMissing);
        check.bad_parts = std::move(bad);
        return check;
    }
    return {};
}

const char* DescribeProblem(GameDataProblem problem) {
    switch (problem) {
        case GameDataProblem::kNone:
            return "";
        case GameDataProblem::kFolderMissing:
            return "No folder is chosen, or it isn't there any more (moved, renamed, or on a "
                   "drive that isn't plugged in).";
        case GameDataProblem::kXexMissing:
            return "There's no Rock Band 3 in it: choose the disc image (.iso), the Games on "
                   "Demand copy, or the folder the game was extracted to.";
        case GameDataProblem::kXexNotRockBand3:
            return "The default.xex here isn't Rock Band 3's: choose the folder holding Rock "
                   "Band 3's files.";
        case GameDataProblem::kXexWrongVersion:
            return "The default.xex here is a version of Rock Band 3 band3 can't run, such as "
                   "the disc's: copy Title Update 5's files, or Rock Band 3 Deluxe's, into this "
                   "folder, replacing the ones there.";
        case GameDataProblem::kArchiveMissing:
            return "There's a default.xex, but not the game's data (the gen folder): extract the "
                   "whole disc image into this folder, then copy Title Update 5's files or Rock "
                   "Band 3 Deluxe's over it again.";
        case GameDataProblem::kArchivePartMissing:
            return "Some of the game's data (the .ark files in the gen folder) is missing or "
                   "incomplete, as when an extraction or a copy stopped partway: extract the whole "
                   "disc image into this folder again, then copy Title Update 5's files or Rock "
                   "Band 3 Deluxe's over it again.";
        case GameDataProblem::kDiscImage:
            return "band3 can't read this disc image (.iso): it may be damaged, or only partly "
                   "copied or downloaded.";
        case GameDataProblem::kGamesOnDemand:
            return "band3 can't read the Games on Demand copy here: it needs the package in the "
                   "00007000 folder and all the files in the .data folder beside it.";
        case GameDataProblem::kDiscImageInside:
            return "There's a disc image (.iso) in this folder: choose the .iso itself.";
        case GameDataProblem::kPackedArchive:
            return "There's no default.xex here, only a .zip, .7z or .rar: if Rock Band 3 is in "
                   "it, unpack it first, then choose the folder it unpacked to.";
        case GameDataProblem::kGameInSubfolder:
            return "Rock Band 3 is in a folder inside this one: choose that folder instead.";
    }
    return "";
}

std::string DescribeCheck(const GameDataCheck& check) {
    std::string text = DescribeProblem(check.problem);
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
        case GameDataProblem::kXexNotRockBand3:
        case GameDataProblem::kXexWrongVersion: return "Wrong default.xex";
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
