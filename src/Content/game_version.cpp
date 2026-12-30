#include "game_version.h"

#include <algorithm>
#include <mutex>
#include <system_error>
#include <utility>

#include "src/Content/archive_parts.h"
#include "src/Content/ark_archive.h"

namespace band3::content {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kXex = "default.xex";
constexpr std::string_view kMain = "gen/main_xbox.hdr";
constexpr std::string_view kPatch = "gen/patch_xbox.hdr";
constexpr std::string_view kDeluxeVersionFile = "dx/locale/gen/dx_version.dtb";

uint32_t U32(std::span<const uint8_t> bytes, size_t at) {
    return uint32_t(bytes[at]) | uint32_t(bytes[at + 1]) << 8 | uint32_t(bytes[at + 2]) << 16 |
           uint32_t(bytes[at + 3]) << 24;
}

bool IsCommit(std::string_view s) {
    return s.size() >= 7 && s.size() <= 40 && std::ranges::all_of(s, [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

std::mutex g_mutex;
VersionSettings g_settings;
uint64_t g_revision = 1;

}  // namespace

const char* VersionName(GameVersion version) {
    return version == GameVersion::kDeluxe ? "Rock Band 3 Deluxe" : "Title Update 5";
}

const char* VersionKey(GameVersion version) { return version == GameVersion::kDeluxe ? "deluxe" : "tu5"; }

VersionChoice VersionChoiceFrom(std::string_view setting) {
    if (setting == "copy") return VersionChoice::kCopy;
    if (setting == VersionKey(GameVersion::kTu5)) return VersionChoice::kTu5;
    if (setting == VersionKey(GameVersion::kDeluxe)) return VersionChoice::kDeluxe;
    return VersionChoice::kAuto;
}

std::optional<GameVersion> VersionOf(const std::shared_ptr<const GameSource>& files) {
    const auto xex = ReadXexIdentity(*files, kXex);
    if (!xex || !xex->Runs()) return std::nullopt;
    std::string error;
    const auto patch = ArkArchive::Open(files, kPatch, error);
    return patch && patch->Has(kDeluxeVersionFile) ? GameVersion::kDeluxe : GameVersion::kTu5;
}

std::optional<DeluxeBuild> DeluxeBuildOf(std::span<const uint8_t> dtb) {
    // the key's symbol, then a string node: its type (0x12), length and text
    constexpr std::string_view kKey = "rb3dx_version";
    const auto key = std::search(dtb.begin(), dtb.end(), kKey.begin(), kKey.end());
    if (key == dtb.end()) return std::nullopt;
    const size_t at = size_t(key - dtb.begin()) + kKey.size();
    if (at + 8 > dtb.size() || U32(dtb, at) != 0x12) return std::nullopt;
    const uint32_t length = U32(dtb, at + 4);
    if (length == 0 || at + 8 + length > dtb.size()) return std::nullopt;
    const std::string_view text(reinterpret_cast<const char*>(dtb.data() + at + 8), length);
    // the revision, and the commit after it
    const size_t plus = text.find('+');
    DeluxeBuild build{.version = std::string(text.substr(0, plus))};
    if (build.version.empty()) return std::nullopt;
    if (plus != std::string_view::npos && IsCommit(text.substr(plus + 1))) build.commit = text.substr(plus + 1);
    return build;
}

std::optional<DeluxeBuild> DeluxeBuildIn(const std::shared_ptr<const GameSource>& files) {
    std::string error;
    const auto patch = ArkArchive::Open(files, kPatch, error);
    std::vector<uint8_t> dtb;
    if (!patch || !patch->Has(kDeluxeVersionFile) || !patch->Read(kDeluxeVersionFile, dtb, error)) return std::nullopt;
    return DeluxeBuildOf(DecryptDtb(dtb));
}

std::optional<std::string> DeluxeVersion(std::span<const uint8_t> dtb) {
    auto build = DeluxeBuildOf(dtb);
    if (!build) return std::nullopt;
    return std::move(build->version);
}

std::optional<std::string> DeluxeVersionIn(const std::shared_ptr<const GameSource>& files) {
    auto build = DeluxeBuildIn(files);
    if (!build) return std::nullopt;
    return std::move(build->version);
}

std::optional<AddedVersion> FindAdded(const fs::path& versions_folder, GameVersion version) {
    if (versions_folder.empty()) return std::nullopt;
    AddedVersion added{version, versions_folder / VersionKey(version), {}};
    std::error_code ec;
    if (!fs::is_directory(added.folder, ec)) return std::nullopt;
    const auto files = FolderSource(added.folder);
    for (const std::string_view name : {kXex, kPatch}) {
        if (files->HasFile(name)) continue;
        added.problem = "Its " + std::string(name) + " is missing.";
        return added;
    }
    if (const auto xex = ReadXexIdentity(*files, kXex); !xex || !xex->Runs()) {
        added.problem = "Its default.xex isn't one band3 can run.";
        return added;
    }
    for (const std::string& part : BadArchiveParts(files, kPatch, added.folder / kPatch)) {
        added.problem += (added.problem.empty() ? "Its files aren't all there: " : ", ") + part;
    }
    if (!added.problem.empty()) added.problem += ".";
    return added;
}

void SetVersionSettings(VersionSettings settings) {
    std::lock_guard lock(g_mutex);
    if (settings == g_settings) return;
    g_settings = std::move(settings);
    g_revision++;
}

VersionSettings CurrentVersionSettings() {
    std::lock_guard lock(g_mutex);
    return g_settings;
}

void NoteVersionsChanged() {
    std::lock_guard lock(g_mutex);
    g_revision++;
}

uint64_t VersionRevision() {
    std::lock_guard lock(g_mutex);
    return g_revision;
}

Game OpenGame(const fs::path& path) { return OpenGame(path, CurrentVersionSettings()); }

Game OpenGame(const fs::path& path, const VersionSettings& settings) {
    Game game;
    game.copy = OpenGameCopy(path);
    game.files = game.copy.files;
    if (settings.choice == VersionChoice::kCopy || !game.files->HasFile(kMain)) return game;
    // over a copy of Rock Band 3 only: what's wrong with any other is for the
    // check to say
    if (game.files->HasFile(kXex)) {
        const auto xex = ReadXexIdentity(*game.files, kXex);
        if (!xex || !xex->IsRockBand3()) return game;
        if (settings.choice == VersionChoice::kAuto && xex->Runs()) return game;
    }
    const auto use = [&](GameVersion version) {
        auto added = FindAdded(settings.folder, version);
        if (added && added->problem.empty()) {
            game.files = LayeredSource(FolderSource(added->folder), game.copy.files);
            game.added = std::move(added);
            game.missing.reset();
            game.missing_why.clear();
            return true;
        }
        // the first that's there but not whole is the one to say
        if (settings.choice == VersionChoice::kAuto && (!added || game.missing)) return false;
        game.missing = version;
        game.missing_why = added ? added->problem : "It hasn't been added to band3, or its files are gone.";
        return false;
    };
    if (settings.choice != VersionChoice::kAuto) {
        use(settings.choice == VersionChoice::kDeluxe ? GameVersion::kDeluxe : GameVersion::kTu5);
    } else if (!use(GameVersion::kTu5)) {
        use(GameVersion::kDeluxe);
    }
    return game;
}

std::shared_ptr<const GameSource> GameDataFiles(const fs::path& path) {
    Game game = OpenGame(path);
    if (game.PlainFolder() || game.copy.kind == CopyKind::kNone) return nullptr;
    return std::move(game.files);
}

}  // namespace band3::content
