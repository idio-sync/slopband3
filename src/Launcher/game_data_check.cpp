#include "game_data_check.h"
#include <fstream>
#include <string>
#include <system_error>

namespace band3::launcher {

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

GameDataCheck CheckGameData(const std::filesystem::path& root) {
    std::error_code ec;
    auto fail = [](GameDataProblem problem) { return GameDataCheck{false, problem}; };
    if (root.empty() || !std::filesystem::is_directory(root, ec)) {
        return fail(GameDataProblem::kFolderMissing);
    }
    if (!std::filesystem::is_regular_file(root / "default.xex", ec)) {
        return fail(GameDataProblem::kXexMissing);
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
    return {};
}

const char* DescribeProblem(GameDataProblem problem) {
    switch (problem) {
        case GameDataProblem::kNone:
            return "";
        case GameDataProblem::kFolderMissing:
            return "The folder doesn't exist.";
        case GameDataProblem::kXexMissing:
            return "There's no default.xex in it: choose the folder Rock Band 3's disc was "
                   "extracted to.";
        case GameDataProblem::kXexNotRockBand3:
            return "The default.xex here isn't Rock Band 3's.";
        case GameDataProblem::kXexWrongVersion:
            return "The default.xex here is a version of Rock Band 3 band3 can't run, such as "
                   "the disc's: use Title Update 5's default.xex, or Rock Band 3 Deluxe's.";
        case GameDataProblem::kArchiveMissing:
            return "There's no gen/main_xbox.hdr in it: the game's archives are missing, so "
                   "the extracted disc is incomplete.";
    }
    return "";
}

}
