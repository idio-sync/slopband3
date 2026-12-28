#include "game_data_check.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include "src/Content/ark_archive.h"

namespace band3::launcher {

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kRockBand3TitleId = 0x45410914;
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
    bool disc_image = false, archive = false, god = false;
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
            disc_image = disc_image || IsDiscImage(path);
            archive = archive || IsPackedArchive(path);
        }
    }
    if (disc_image) return fail(GameDataProblem::kDiscImage);
    if (god) return fail(GameDataProblem::kGamesOnDemand);
    if (archive) return fail(GameDataProblem::kPackedArchive);
    return fail(GameDataProblem::kXexMissing);
}

bool SameNameAnyCase(const fs::path& a, std::string_view b) {
    const std::u8string name = a.filename().u8string();
    return std::equal(name.begin(), name.end(), b.begin(), b.end(), [](char8_t x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// a part's file beside its header: by its name, or with the letters in
// another case (the game finds it either way); empty if there's none
fs::path FindPart(const fs::path& folder, const std::string& name) {
    std::error_code ec;
    const fs::path exact = folder / fs::path(std::u8string(name.begin(), name.end()));
    if (fs::is_regular_file(exact, ec)) return exact;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type_ec;
        if (it->is_regular_file(type_ec) && SameNameAnyCase(it->path(), name)) return it->path();
    }
    return {};
}

// A header's parts, read once and kept while the header's size and time stay
// the same (the launcher checks the folder every second). Nothing if it can't
// be read as Rock Band 3's: the game is left to make of it what it does.
std::optional<std::vector<content::ArkArchive::Part>> HeaderParts(const fs::path& header) {
    struct Kept {
        fs::path header;
        uintmax_t size = 0;
        fs::file_time_type stamp;
        std::optional<std::vector<content::ArkArchive::Part>> parts;
    };
    static std::mutex mutex;
    static std::vector<Kept> kept;
    std::error_code ec;
    const uintmax_t size = fs::file_size(header, ec);
    if (ec) return std::nullopt;
    const fs::file_time_type stamp = fs::last_write_time(header, ec);
    if (ec) return std::nullopt;
    std::lock_guard lock(mutex);
    auto it = std::find_if(kept.begin(), kept.end(), [&](const Kept& k) { return k.header == header; });
    if (it != kept.end() && it->size == size && it->stamp == stamp) return it->parts;
    std::string error;
    std::optional<std::vector<content::ArkArchive::Part>> parts;
    if (const auto ark = content::ArkArchive::Open(header, error)) parts = ark->Parts();
    if (it == kept.end()) it = kept.insert(kept.end(), Kept{header});
    it->size = size;
    it->stamp = stamp;
    it->parts = parts;
    return parts;
}

// the parts of gen/'s archives that are missing or cut short
std::vector<std::string> BadParts(const fs::path& gen) {
    std::vector<std::string> bad;
    for (const char* name : {"main_xbox.hdr", "patch_xbox.hdr"}) {
        const fs::path header = gen / name;
        std::error_code ec;
        if (!fs::is_regular_file(header, ec)) continue;
        const auto parts = HeaderParts(header);
        if (!parts) continue;
        for (const auto& part : *parts) {
            const fs::path file = FindPart(gen, part.name);
            if (file.empty()) {
                bad.push_back(part.name + " (missing)");
                continue;
            }
            const uintmax_t size = fs::file_size(file, ec);
            if (ec || size < part.size) bad.push_back(part.name + " (cut short)");
        }
    }
    return bad;
}

}  // namespace

std::optional<XexIdentity> ReadXexIdentity(const std::filesystem::path& xex) {
    std::ifstream file(xex, std::ios::binary);
    if (!file) return std::nullopt;
    std::string header(kMaxHeader, '\0');
    file.read(header.data(), header.size());
    header.resize(static_cast<size_t>(file.gcount()));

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

bool IsDiscImage(const fs::path& file) { return LowerExtension(file) == ".iso"; }

GameDataCheck CheckGameData(const fs::path& root) {
    std::error_code ec;
    auto fail = [](GameDataProblem problem) { return GameDataCheck{false, problem}; };
    if (!root.empty() && fs::is_regular_file(root, ec)) {
        // the file itself, typed in or pasted as the folder
        if (IsDiscImage(root)) return fail(GameDataProblem::kDiscImage);
        if (IsPackedArchive(root)) return fail(GameDataProblem::kPackedArchive);
    }
    if (root.empty() || !fs::is_directory(root, ec)) {
        return fail(GameDataProblem::kFolderMissing);
    }
    if (!fs::is_regular_file(root / "default.xex", ec)) {
        return WhyNoXex(root);
    }
    const auto xex = ReadXexIdentity(root / "default.xex");
    if (!xex || xex->title_id != kRockBand3TitleId) {
        return fail(GameDataProblem::kXexNotRockBand3);
    }
    if (xex->pe_timestamp != kTu5PeTimestamp) {
        return fail(GameDataProblem::kXexWrongVersion);
    }
    if (!std::filesystem::is_regular_file(root / "gen" / "main_xbox.hdr", ec)) {
        return fail(GameDataProblem::kArchiveMissing);
    }
    if (std::vector<std::string> bad = BadParts(root / "gen"); !bad.empty()) {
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
            return "There's no default.xex in it: choose the folder Rock Band 3's disc image "
                   "(.iso) was extracted to.";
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
            return "Rock Band 3 is still a disc image (.iso) here, which band3 can't play as it "
                   "is. Extract its files to a folder with extract-xiso, copy Title Update 5's "
                   "files or Rock Band 3 Deluxe's into that folder, replacing the ones there, "
                   "then choose it.";
        case GameDataProblem::kGamesOnDemand:
            return "Rock Band 3 is a Games on Demand copy here (a 45410914 folder), not the "
                   "disc's files. Turn it back into an .iso with god2iso, extract that with "
                   "extract-xiso, copy Title Update 5's files or Rock Band 3 Deluxe's in, then "
                   "choose that folder.";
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
        case GameDataProblem::kDiscImage: return "Disc image not extracted";
        case GameDataProblem::kGamesOnDemand: return "Games on Demand copy";
        case GameDataProblem::kPackedArchive: return "Game still packed";
        case GameDataProblem::kGameInSubfolder: return "One folder too high";
        default: return "Rock Band 3 not found";
    }
}

}
