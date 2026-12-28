// Content Import model: per-game manifests, staleness and dependency checks,
// atomic layer swaps, staged in-game apply (imports/pending.json), runner
// progress-line parsing, disk-space checks, and existing-song collection for
// duplicate skipping.
//
// Pure C++ (no ReXGlue SDK or UI headers) so every piece is tested directly in
// band3_tests. Each game lives under <user data>/imports/<game>/:
//   - manifest.json  (copy identity, per-type recipe versions, file hashes)
//   - songs/         (RB1/RB2 disc-song STFS packages, scanned by live_content
//                     after content_folders)
//   - game/          (read-only game:\ layer for venues/movies/sounds/clothes/
//                     characters, mounted in Phase 5)

#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace band3::content_import {

inline constexpr int kSchemaVersion = 1;
inline constexpr std::string_view kProtocolPrefix = "@@IMPORT ";

// Layer precedence for both game:\ mounts and imported song folders (highest
// priority first, matching the design doc: writes -> rb2 -> rb1 -> gh3 -> gh2).
std::span<const std::string_view> GameLayerOrder();

// Paths under <user data>/imports/
std::filesystem::path ImportsRoot(const std::filesystem::path& user_data);
std::filesystem::path GameFolder(const std::filesystem::path& user_data, std::string_view game);
std::filesystem::path StagingFolder(const std::filesystem::path& user_data, std::string_view game);
std::filesystem::path BackupFolder(const std::filesystem::path& user_data, std::string_view game);
std::filesystem::path ManifestPath(const std::filesystem::path& user_data, std::string_view game);
std::filesystem::path PendingPath(const std::filesystem::path& user_data);

struct CopyInfo {
    std::string game;
    std::string display_name;
    std::string format;       // "god", "iso", "extracted_disc", "extracted_ark"
    std::string path;         // host path as UTF-8
    std::string title_id;     // 8-hex uppercase or ""
    std::string fingerprint;  // SHA-256 hex of ARK .hdr (or "dtb:<sha256>")
    bool tested = false;
    int ark_version = 0;      // 0 when unknown/unpacked
};

struct ManifestFile {
    std::string path;    // relative POSIX path inside imports/<game>/ (e.g. "songs/rb2-maps.stfs")
    std::string sha256;  // 64 lowercase hex digits
    uint64_t size = 0;
};

struct TypeRecord {
    bool enabled = true;
    int recipe_version = 0;
    std::string built_time;
    std::vector<std::string> items_built;
    std::vector<std::string> items_skipped;
    std::map<std::string, std::string> items_failed;
    std::vector<ManifestFile> files;
};

struct Manifest {
    int schema_version = kSchemaVersion;
    std::string game;
    CopyInfo copy;
    std::string rb3_fingerprint;
    std::string rb2_fingerprint;
    std::string band3_build;
    std::string runtime_lock_hash;
    std::string last_error;
    std::string last_error_time;
    std::map<std::string, TypeRecord> types;
};

// JSON serialization and disk I/O for manifest.json
std::string FormatManifest(const Manifest& manifest);
std::optional<Manifest> ParseManifest(std::string_view json);
std::optional<Manifest> ReadManifest(const std::filesystem::path& path);
std::optional<Manifest> ReadGameManifest(const std::filesystem::path& user_data,
                                         std::string_view game);
// Atomic write (temp file + rename). Returns "" on success or error message.
std::string WriteManifest(const std::filesystem::path& path, const Manifest& manifest);

// Active layers (only games with a valid manifest and an existing subfolder),
// in GameLayerOrder().
std::vector<std::filesystem::path> ImportedSongFolders(const std::filesystem::path& user_data);
std::vector<std::filesystem::path> ImportedGameLayers(const std::filesystem::path& user_data);

// Recipe / content-type specification for status, staleness, and dependency rules.
struct TypeSpec {
    std::string id;
    int recipe_version = 1;
    std::vector<std::string> depends_on;
    bool uses_rb3 = false;
    bool uses_rb2 = false;
    uint64_t estimated_bytes = 0;
    int estimated_seconds = 0;
};

bool IsTypeStale(const TypeRecord& record, const TypeSpec& spec,
                 std::string_view manifest_rb3_fp, std::string_view current_rb3_fp,
                 std::string_view manifest_rb2_fp, std::string_view current_rb2_fp);

enum class PendingOpKind {
    kSwap,
    kRemove,
};

struct PendingOp {
    std::string game;
    PendingOpKind kind = PendingOpKind::kSwap;
};

struct PendingState {
    std::vector<PendingOp> ops;
    std::string last_problem;
};

enum class GameStatusKind {
    kNotImported,
    kUpToDate,
    kNewerBuildAvailable,
    kCopyNotFound,
    kLastImportFailed,
    kPendingApply,
};

struct GameStatus {
    GameStatusKind kind = GameStatusKind::kNotImported;
    std::vector<std::string> stale_types;
    std::string detail;
};

GameStatus EvaluateStatus(const std::optional<Manifest>& manifest,
                          std::span<const TypeSpec> specs,
                          std::string_view current_rb3_fp,
                          std::string_view current_rb2_fp,
                          bool copy_exists,
                          std::optional<PendingOpKind> pending_op = std::nullopt);

// Dependency toggle helper:
// - Turning a type ON automatically enables its transitive `depends_on` types.
// - Turning a type OFF while an enabled type depends on it leaves `enabled`
//   unchanged and lists the blocking dependents (unless `cascade_off` is true,
//   which disables the dependents as well).
struct ToggleOutcome {
    std::set<std::string> enabled;
    std::vector<std::string> auto_enabled;
    std::vector<std::string> blocking_dependents;
    std::vector<std::string> auto_disabled;
};

ToggleOutcome ApplyToggle(const std::set<std::string>& current_enabled,
                          std::span<const TypeSpec> specs,
                          std::string_view type_id,
                          bool turn_on,
                          bool cascade_off = false);

// Atomic layer operations (safe for launcher; in-game callers stage via
// StagePendingSwap / StagePendingRemove so mounted files are never mutated).
// Return "" on success or a human-readable error message.
std::string SwapStagedLayer(const std::filesystem::path& user_data, std::string_view game);
std::string RemoveGameLayer(const std::filesystem::path& user_data, std::string_view game);

// For partial-type rebuilds: copies untouched types' files from the current
// layer into `staged_dir`, verifying each file's SHA-256 against `current`.
std::string CopyUntouchedFiles(const std::filesystem::path& current_dir,
                               const std::filesystem::path& staged_dir,
                               const Manifest& current,
                               const std::set<std::string>& preserved_types);

// Staged in-game operations persisted in <user data>/imports/pending.json.
std::string FormatPending(const PendingState& state);
std::optional<PendingState> ParsePending(std::string_view json);
PendingState ReadPending(const std::filesystem::path& user_data);
std::string StagePendingSwap(const std::filesystem::path& user_data, std::string_view game);
std::string StagePendingRemove(const std::filesystem::path& user_data, std::string_view game);
bool CancelPending(const std::filesystem::path& user_data, std::string_view game);

struct ApplyPendingResult {
    bool nothing = true;
    int applied = 0;
    int failed = 0;
    std::vector<std::string> applied_games;
    std::string problem;
};

// Applies every queued swap/remove in imports/pending.json. Run at startup
// before MountGameWrites / StartLiveContent and when the launcher opens.
// Failed operations remain in pending.json with `last_problem` recorded,
// leaving existing layers intact.
ApplyPendingResult ApplyPending(const std::filesystem::path& user_data);

// Disk space check on the drive holding user_data (or its closest existing parent).
struct DiskSpaceCheck {
    bool ok = false;
    uint64_t available_bytes = 0;
    uint64_t required_bytes = 0;
    std::string problem;
};

DiskSpaceCheck CheckDiskSpace(const std::filesystem::path& user_data, uint64_t required_bytes);

// Prefixed JSON protocol emitted by `python -I -m content_import` (runner.py).
struct RunnerTypeSummary {
    int recipe_version = 0;
    std::vector<std::string> built;
    std::vector<std::string> skipped;
    std::map<std::string, std::string> failed;
    std::vector<ManifestFile> files;
};

struct RunnerEvent {
    std::string stage;  // identify, describe, start, type_start, progress, type_done, type_error, done, error
    std::string game;
    std::string type;
    int done = 0;
    int total = 0;
    int built = 0;
    int skipped_count = 0;
    int failed_count = 0;
    int recipe_version = 0;
    std::string item;
    std::string skipped_reason;
    std::string error;
    std::string rb3_fingerprint;
    std::string rb2_fingerprint;
    std::optional<CopyInfo> copy;
    std::vector<CopyInfo> copies;
    std::map<std::string, RunnerTypeSummary> type_summaries;
    // song_done (`content_import clonehero`): the package made, relative to
    // --out, and its song; song_skipped gives skipped_reason, song_failed error
    std::string package;
    std::string shortname;
    int64_t song_id = 0;
    std::string name;
    std::string artist;
};

// Returns nullopt for non-protocol log lines (stray warnings/tracebacks).
std::optional<RunnerEvent> ParseRunnerLine(std::string_view line);

// Shadowing check: files under <user data>/game/ or legacy assets/imports that
// sit at the same relative game:\ path as files provided by active imports
// (for example, an older hand-copied drop-in). Because writes win over import
// layers, those files would silently shadow the managed import.
struct ShadowedFile {
    std::string origin;                  // "game" or "legacy_imports"
    std::filesystem::path source_path;   // full host path to the shadowing file
    std::string relpath;                 // relative POSIX path under game:\ (e.g. "world/venue/...")
    std::string game;                    // active import game id shadowed (e.g. "rb2")
};

std::vector<ShadowedFile> FindShadowedFiles(const std::filesystem::path& user_data,
                                            const std::filesystem::path& legacy_imports_dir = {});

// Moves ONLY the listed shadowed files into
// <user data>/imports/shadowed_backup_<stamp>/<origin>/<relpath>, leaving every
// other file in <user data>/game/ (such as dx_settings.dta) untouched.
// Returns "" on success or an error message.
std::string BackupShadowedFiles(const std::filesystem::path& user_data,
                                std::span<const ShadowedFile> files,
                                std::string_view stamp,
                                std::filesystem::path* out_backup_dir = nullptr);

// Existing songs across the player's content_folders, used to skip songs the
// player already owns (e.g. official RB1/RB2 Export DLC) by either song_id or
// shortname.
struct ExistingSongs {
    std::set<int32_t> song_ids;
    std::set<std::string> shortnames;
};

// Scans STFS packages in `content_folders` (skipping anything under
// `exclude_root` if non-empty, such as <user data>/imports).
ExistingSongs CollectExistingSongs(std::span<const std::filesystem::path> content_folders,
                                   const std::filesystem::path& exclude_root = {});

// Formats {"song_ids":[...],"shortnames":[...]} for runner.py --skip-songs.
std::string FormatSkipSongsJson(const ExistingSongs& songs);

}  // namespace band3::content_import
