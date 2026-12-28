// Checks the Content Import C++ model (src/Content/content_import.cpp):
// manifest I/O, layer precedence, staleness, dependency toggles, atomic swaps
// and rollbacks, partial-rebuild hash-verified copies, pending.json apply,
// prefixed runner progress-line parsing, and existing-song duplicate collection.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "src/Content/content_import.h"
#include "src/Net/sha256.h"
#include "stfs_builder.h"

namespace fs = std::filesystem;
using namespace band3::content_import;

namespace {

struct TempRoot {
    fs::path path;
    explicit TempRoot(const char* name) {
        path = fs::temp_directory_path() / name;
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteText(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
}

void WriteBytes(const fs::path& p, const std::vector<uint8_t>& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

std::string ReadText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

Manifest SampleManifest(std::string game, int recipe_version = 1) {
    Manifest m;
    m.game = std::move(game);
    m.copy = {
        .game = m.game,
        .display_name = m.game == "rb2" ? "Rock Band 2" : "Rock Band",
        .format = "iso",
        .path = R"(D:\Xbox\RB2.iso)",
        .title_id = m.game == "rb2" ? "45410869" : "45410829",
        .fingerprint = "abcd1234",
        .tested = true,
        .ark_version = m.game == "rb2" ? 5 : 3,
    };
    m.rb3_fingerprint = "rb3_fp_v1";
    m.band3_build = "test-build";
    m.runtime_lock_hash = "lock_hash_1";
    TypeRecord songs;
    songs.enabled = true;
    songs.recipe_version = recipe_version;
    songs.built_time = "2026-11-24T12:00:00Z";
    songs.items_built = {"everlong", "hellothere"};
    songs.items_skipped = {"maps"};
    songs.items_failed["broken"] = "bad midi";
    songs.files = {{"songs/rb2-everlong.stfs", band3::net::Sha256Hex("stfs-bytes"), 10}};
    m.types["songs"] = std::move(songs);
    return m;
}

fs::path WriteSongPackage(const fs::path& file_path, std::string_view songs_dta,
                          uint32_t title_id = 0x45410914) {
    using namespace stfs_test;
    const uint32_t sex = 1;
    Built built = Build(
        sex, 4,
        {
            {"songs", 0xFFFF, true, false, {}, 0},
            {"songs.dta", 0, false, true, {1}, uint32_t(songs_dta.size())},
        },
        title_id, 2);
    const uint64_t at = kDataStart + uint64_t(DataBlock(1, sex)) * 0x1000;
    for (size_t i = 0; i < songs_dta.size(); ++i) {
        built.bytes[at + i] = uint8_t(songs_dta[i]);
    }
    WriteBytes(file_path, built.bytes);
    return file_path;
}

}  // namespace

TEST_CASE("content_import manifest JSON round-trip and validation") {
    const Manifest orig = SampleManifest("rb2", 2);
    const std::string json = FormatManifest(orig);
    const auto parsed = ParseManifest(json);
    REQUIRE(parsed.has_value());
    CHECK(parsed->schema_version == kSchemaVersion);
    CHECK(parsed->game == "rb2");
    CHECK(parsed->copy.path == R"(D:\Xbox\RB2.iso)");
    CHECK(parsed->copy.title_id == "45410869");
    CHECK(parsed->copy.tested);
    CHECK(parsed->copy.ark_version == 5);
    CHECK(parsed->rb3_fingerprint == "rb3_fp_v1");
    REQUIRE(parsed->types.contains("songs"));
    const auto& s = parsed->types.at("songs");
    CHECK(s.recipe_version == 2);
    CHECK(s.items_built == std::vector<std::string>{"everlong", "hellothere"});
    CHECK(s.items_skipped == std::vector<std::string>{"maps"});
    CHECK(s.items_failed.at("broken") == "bad midi");
    REQUIRE(s.files.size() == 1);
    CHECK(s.files[0].path == "songs/rb2-everlong.stfs");
    CHECK(s.files[0].size == 10);

    // Wrong schema version or bad game name is rejected.
    CHECK_FALSE(ParseManifest(R"({"schema_version":99,"game":"rb2"})").has_value());
    CHECK_FALSE(ParseManifest(R"({"schema_version":1,"game":"../evil"})").has_value());
}

TEST_CASE("content_import layer discovery respects precedence and valid manifests") {
    TempRoot tmp("band3_ci_layers");

    // rb1 valid with songs/ and game/
    CHECK(WriteManifest(ManifestPath(tmp.path, "rb1"), SampleManifest("rb1")).empty());
    fs::create_directories(GameFolder(tmp.path, "rb1") / "songs");
    fs::create_directories(GameFolder(tmp.path, "rb1") / "game");

    // rb2 valid with songs/ only
    CHECK(WriteManifest(ManifestPath(tmp.path, "rb2"), SampleManifest("rb2")).empty());
    fs::create_directories(GameFolder(tmp.path, "rb2") / "songs");

    // bh, ghwor, gh5, ghvh, ghm, ghwt, gha, and gh3 valid with game/ -> ordered rb2, rb1, bh, ghwor, gh5, ghvh, ghm, ghwt, gha, gh3, gh2
    CHECK(WriteManifest(ManifestPath(tmp.path, "bh"), SampleManifest("bh")).empty());
    fs::create_directories(GameFolder(tmp.path, "bh") / "game");
    CHECK(WriteManifest(ManifestPath(tmp.path, "ghwor"), SampleManifest("ghwor")).empty());
    fs::create_directories(GameFolder(tmp.path, "ghwor") / "game");
    CHECK(WriteManifest(ManifestPath(tmp.path, "gh5"), SampleManifest("gh5")).empty());
    fs::create_directories(GameFolder(tmp.path, "gh5") / "game");
    CHECK(WriteManifest(ManifestPath(tmp.path, "ghvh"), SampleManifest("ghvh")).empty());
    fs::create_directories(GameFolder(tmp.path, "ghvh") / "game");
    CHECK(WriteManifest(ManifestPath(tmp.path, "ghm"), SampleManifest("ghm")).empty());
    fs::create_directories(GameFolder(tmp.path, "ghm") / "game");
    CHECK(WriteManifest(ManifestPath(tmp.path, "ghwt"), SampleManifest("ghwt")).empty());
    fs::create_directories(GameFolder(tmp.path, "ghwt") / "game");
    CHECK(WriteManifest(ManifestPath(tmp.path, "gha"), SampleManifest("gha")).empty());
    fs::create_directories(GameFolder(tmp.path, "gha") / "game");
    CHECK(WriteManifest(ManifestPath(tmp.path, "gh3"), SampleManifest("gh3")).empty());
    fs::create_directories(GameFolder(tmp.path, "gh3") / "game");

    // gh2 has game/ but no valid manifest -> ignored
    fs::create_directories(GameFolder(tmp.path, "gh2") / "game");

    const auto song_folders = ImportedSongFolders(tmp.path);
    REQUIRE(song_folders.size() == 2);
    CHECK(song_folders[0] == GameFolder(tmp.path, "rb2") / "songs");
    CHECK(song_folders[1] == GameFolder(tmp.path, "rb1") / "songs");

    const auto game_layers = ImportedGameLayers(tmp.path);
    REQUIRE(game_layers.size() == 9);
    CHECK(game_layers[0] == GameFolder(tmp.path, "rb1") / "game");
    CHECK(game_layers[1] == GameFolder(tmp.path, "bh") / "game");
    CHECK(game_layers[2] == GameFolder(tmp.path, "ghwor") / "game");
    CHECK(game_layers[3] == GameFolder(tmp.path, "gh5") / "game");
    CHECK(game_layers[4] == GameFolder(tmp.path, "ghvh") / "game");
    CHECK(game_layers[5] == GameFolder(tmp.path, "ghm") / "game");
    CHECK(game_layers[6] == GameFolder(tmp.path, "ghwt") / "game");
    CHECK(game_layers[7] == GameFolder(tmp.path, "gha") / "game");
    CHECK(game_layers[8] == GameFolder(tmp.path, "gh3") / "game");
}

TEST_CASE("content_import staleness and status evaluation") {
    TypeSpec songs_spec;
    songs_spec.id = "songs";
    songs_spec.recipe_version = 1;
    TypeSpec venues_spec;
    venues_spec.id = "venues";
    venues_spec.recipe_version = 2;
    venues_spec.uses_rb3 = true;
    venues_spec.uses_rb2 = true;
    const std::vector<TypeSpec> specs = {songs_spec, venues_spec};
    Manifest m = SampleManifest("rb1", 1);
    m.rb2_fingerprint = "rb2_v1";
    TypeRecord venues;
    venues.enabled = true;
    venues.recipe_version = 2;
    venues.built_time = "2026-11-24T12:00:00Z";
    venues.items_built = {"small_club_01_rb1"};
    m.types["venues"] = venues;

    auto st = EvaluateStatus(m, specs, "rb3_fp_v1", "rb2_v1", true);
    CHECK(st.kind == GameStatusKind::kUpToDate);
    CHECK(st.stale_types.empty());

    // RB3 fingerprint changes -> venues stale, songs untouched
    st = EvaluateStatus(m, specs, "rb3_fp_v2", "rb2_v1", true);
    CHECK(st.kind == GameStatusKind::kNewerBuildAvailable);
    CHECK(st.stale_types == std::vector<std::string>{"venues"});

    // RB2 removed (fingerprint becomes empty) -> venues stale
    st = EvaluateStatus(m, specs, "rb3_fp_v1", "", true);
    CHECK(st.kind == GameStatusKind::kNewerBuildAvailable);
    CHECK(st.stale_types == std::vector<std::string>{"venues"});

    // Missing copy on disk
    st = EvaluateStatus(m, specs, "rb3_fp_v1", "rb2_v1", false);
    CHECK(st.kind == GameStatusKind::kCopyNotFound);

    // Pending restart overrides normal status
    st = EvaluateStatus(m, specs, "rb3_fp_v1", "rb2_v1", true, PendingOpKind::kSwap);
    CHECK(st.kind == GameStatusKind::kPendingApply);
}

TEST_CASE("content_import dependency toggle rules") {
    TypeSpec s_songs;
    s_songs.id = "songs";
    TypeSpec s_clothes;
    s_clothes.id = "clothes";
    TypeSpec s_chars;
    s_chars.id = "characters";
    s_chars.depends_on = {"clothes"};
    const std::vector<TypeSpec> specs = {s_songs, s_clothes, s_chars};

    // Enabling characters auto-enables clothes
    auto res = ApplyToggle({"songs"}, specs, "characters", true);
    CHECK(res.enabled == std::set<std::string>{"songs", "clothes", "characters"});
    CHECK(res.auto_enabled == std::vector<std::string>{"clothes"});
    CHECK(res.blocking_dependents.empty());

    // Disabling clothes while characters is enabled is blocked without cascade_off
    auto blocked = ApplyToggle(res.enabled, specs, "clothes", false, false);
    CHECK(blocked.enabled == res.enabled);
    CHECK(blocked.blocking_dependents == std::vector<std::string>{"characters"});

    // With cascade_off, both clothes and characters turn off
    auto cascaded = ApplyToggle(res.enabled, specs, "clothes", false, true);
    CHECK(cascaded.enabled == std::set<std::string>{"songs"});
    CHECK(cascaded.auto_disabled == std::vector<std::string>{"characters"});
}

TEST_CASE("content_import atomic swap, partial copy, and pending apply") {
    TempRoot tmp("band3_ci_swap");

    // 1. Stage v1 in rb2.new and swap into place
    const fs::path staged = StagingFolder(tmp.path, "rb2");
    WriteText(staged / "songs" / "rb2-everlong.stfs", "stfs-bytes");
    CHECK(WriteManifest(staged / "manifest.json", SampleManifest("rb2", 1)).empty());
    CHECK(SwapStagedLayer(tmp.path, "rb2").empty());
    CHECK_FALSE(fs::exists(staged));
    CHECK(ReadText(GameFolder(tmp.path, "rb2") / "songs" / "rb2-everlong.stfs") == "stfs-bytes");

    // 2. Partial rebuild copies hash-verified untouched files into a new staging dir
    const auto cur_manifest = ReadGameManifest(tmp.path, "rb2");
    REQUIRE(cur_manifest.has_value());
    CHECK(CopyUntouchedFiles(GameFolder(tmp.path, "rb2"), staged, *cur_manifest, {"songs"}).empty());
    CHECK(ReadText(staged / "songs" / "rb2-everlong.stfs") == "stfs-bytes");

    // Tampering with an existing file fails hash verification
    WriteText(GameFolder(tmp.path, "rb2") / "songs" / "rb2-everlong.stfs", "corrupted!");
    CHECK_FALSE(CopyUntouchedFiles(GameFolder(tmp.path, "rb2"), staged, *cur_manifest, {"songs"}).empty());

    // 3. Staged in-game swap via pending.json
    WriteText(staged / "songs" / "rb2-everlong.stfs", "v2-bytes");
    CHECK(WriteManifest(staged / "manifest.json", SampleManifest("rb2", 2)).empty());
    CHECK(StagePendingSwap(tmp.path, "rb2").empty());
    // Also queue a broken swap for rb1 (no rb1.new exists) to test partial failure retention
    CHECK(StagePendingSwap(tmp.path, "rb1").empty());

    const auto applied = ApplyPending(tmp.path);
    CHECK_FALSE(applied.nothing);
    CHECK(applied.applied == 1);
    CHECK(applied.failed == 1);
    CHECK(applied.applied_games == std::vector<std::string>{"rb2"});
    CHECK(ReadText(GameFolder(tmp.path, "rb2") / "songs" / "rb2-everlong.stfs") == "v2-bytes");
    CHECK(ReadGameManifest(tmp.path, "rb2")->types.at("songs").recipe_version == 2);

    // rb1 stays queued in pending.json with last_problem recorded
    const auto leftover = ReadPending(tmp.path);
    REQUIRE(leftover.ops.size() == 1);
    CHECK(leftover.ops[0].game == "rb1");
    CHECK_FALSE(leftover.last_problem.empty());
    CHECK(CancelPending(tmp.path, "rb1"));
    CHECK_FALSE(fs::exists(PendingPath(tmp.path)));

    // 4. Staged remove deletes layer cleanly
    CHECK(StagePendingRemove(tmp.path, "rb2").empty());
    const auto removed = ApplyPending(tmp.path);
    CHECK(removed.applied == 1);
    CHECK(removed.failed == 0);
    CHECK_FALSE(fs::exists(GameFolder(tmp.path, "rb2")));
}

TEST_CASE("content_import ParseRunnerLine parses prefixed protocol and ignores stray logs") {
    CHECK_FALSE(ParseRunnerLine("Warning: some stray library message").has_value());
    CHECK_FALSE(ParseRunnerLine("Traceback (most recent call last):").has_value());

    const auto prog = ParseRunnerLine(
        R"json(@@IMPORT {"done":2,"item":"everlong","skipped":"already owned (shortname)","stage":"progress","total":84,"type":"songs"})json");
    REQUIRE(prog.has_value());
    CHECK(prog->stage == "progress");
    CHECK(prog->type == "songs");
    CHECK(prog->done == 2);
    CHECK(prog->total == 84);
    CHECK(prog->item == "everlong");
    CHECK(prog->skipped_reason == "already owned (shortname)");

    const auto done = ParseRunnerLine(
        R"(@@IMPORT {"copy":{"ark_version":5,"display_name":"Rock Band 2","fingerprint":"deadbeef","format":"iso","game":"rb2","path":"D:\\rb2.iso","tested":false,"title_id":"45410869"},"game":"rb2","schema_version":1,"stage":"done","types":{"songs":{"built":["everlong"],"failed":{"bad":"oops"},"files":[{"path":"songs/rb2-everlong.stfs","sha256":"0011","size":4096}],"recipe_version":1,"skipped":["maps"]}}})");
    REQUIRE(done.has_value());
    CHECK(done->stage == "done");
    REQUIRE(done->copy.has_value());
    CHECK(done->copy->title_id == "45410869");
    REQUIRE(done->type_summaries.contains("songs"));
    const auto& ts = done->type_summaries.at("songs");
    CHECK(ts.built == std::vector<std::string>{"everlong"});
    CHECK(ts.skipped == std::vector<std::string>{"maps"});
    CHECK(ts.failed.at("bad") == "oops");
    REQUIRE(ts.files.size() == 1);
    CHECK(ts.files[0].path == "songs/rb2-everlong.stfs");
    CHECK(ts.files[0].size == 4096);
}

TEST_CASE("content_import CollectExistingSongs reads STFS packages and formats skip JSON") {
    TempRoot tmp("band3_ci_existing_songs");
    const fs::path dlc_dir = tmp.path / "songs";
    const fs::path imports_dir = tmp.path / "imports";
    const fs::path imported_songs_dir = imports_dir / "rb2" / "songs";

    WriteSongPackage(dlc_dir / "rb2_export.stfs",
                     "(everlong (name \"Everlong\") (song_id 1005123) (song (name \"songs/everlong/everlong\")))\n"
                     "(Maps (name \"Maps\") (song_id 1001001) (song (name \"songs/maps/maps\")))\n");
    // Package inside excluded imports folder must not be counted as an existing DLC export
    WriteSongPackage(imported_songs_dir / "rb2-hellothere.stfs",
                     "(hellothere (name \"Hello There\") (song_id 1234567890) (song (name \"songs/hellothere/hellothere\")))\n");

    const std::vector<fs::path> scan_roots = {dlc_dir, imported_songs_dir};
    const ExistingSongs found = CollectExistingSongs(scan_roots, imports_dir);
    CHECK(found.song_ids == std::set<int32_t>{1001001, 1005123});
    CHECK(found.shortnames == std::set<std::string>{"everlong", "maps"});

    const std::string json = FormatSkipSongsJson(found);
    CHECK(json == "{\"song_ids\":[1001001,1005123],\"shortnames\":[\"everlong\",\"maps\"]}\n");

    // Disk space check sanity
    CHECK(CheckDiskSpace(tmp.path, 1024).ok);
    CHECK_FALSE(CheckDiskSpace(tmp.path, UINT64_MAX).ok);
}

TEST_CASE("content_import FindShadowedFiles and BackupShadowedFiles move only shadowed files") {
    TempRoot tmp("band3_ci_shadowing");
    const fs::path legacy = tmp.path / "legacy_imports";

    Manifest m;
    m.game = "rb2";
    m.copy.game = "rb2";
    TypeRecord venues;
    venues.enabled = true;
    venues.recipe_version = 1;
    venues.files = {
        ManifestFile{"game/world/venue/arena/arena_01_rb2/gen/arena_01_rb2.milo_xbox", "aa", 10},
        ManifestFile{"game/sfx/classic/gen/ingame_bank.milo_xbox", "bb", 20},
    };
    m.types["venues"] = venues;
    REQUIRE(WriteManifest(ManifestPath(tmp.path, "rb2"), m).empty());

    // Create shadowed files in both <user_data>/game/ and legacy assets/imports,
    // plus an unrelated player write (dx_settings.dta) that MUST stay untouched.
    const fs::path write_shadow =
        tmp.path / "game" / "world" / "venue" / "arena" / "arena_01_rb2" / "gen" / "arena_01_rb2.milo_xbox";
    const fs::path write_keep = tmp.path / "game" / "dx_settings.dta";
    const fs::path legacy_shadow = legacy / "sfx" / "classic" / "gen" / "ingame_bank.milo_xbox";
    const fs::path legacy_keep = legacy / "char" / "main" / "custom" / "keep.txt";
    WriteText(write_shadow, "old-venue");
    WriteText(write_keep, "(dx_settings)");
    WriteText(legacy_shadow, "old-sfx");
    WriteText(legacy_keep, "keep-me");

    const auto shadowed = FindShadowedFiles(tmp.path, legacy);
    REQUIRE(shadowed.size() == 2);

    fs::path backup_dir;
    REQUIRE(BackupShadowedFiles(tmp.path, shadowed, "20261124_120000", &backup_dir).empty());
    CHECK_FALSE(fs::exists(write_shadow));
    CHECK_FALSE(fs::exists(legacy_shadow));
    CHECK(fs::exists(write_keep));
    CHECK(fs::exists(legacy_keep));
    CHECK(fs::exists(backup_dir / "game" / "world" / "venue" / "arena" / "arena_01_rb2" / "gen" /
                     "arena_01_rb2.milo_xbox"));
    CHECK(fs::exists(backup_dir / "legacy_imports" / "sfx" / "classic" / "gen" /
                     "ingame_bank.milo_xbox"));
    CHECK(FindShadowedFiles(tmp.path, legacy).empty());
}
