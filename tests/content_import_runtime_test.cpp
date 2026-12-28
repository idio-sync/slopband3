// Checks the pinned Python runtime manager and child-process runner bridge
// (src/Content/content_import_runtime.cpp): lockfile parity, archive SHA-256
// verification, safe zip unpacking, old runtime pruning, script discovery, and
// end-to-end RunImportCommand execution with logging and priority options.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "src/Content/content_import_runtime.h"
#include "src/Net/json.h"
#include "src/Net/sha256.h"
#include "test_zip.h"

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

void WriteFile(const fs::path& p, std::string_view data) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), std::streamsize(data.size()));
}

std::string ReadFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

}  // namespace

TEST_CASE("content_import_runtime compiled lock matches runtime_lock.json") {
    const fs::path lock_path = fs::path(BAND3_ROOT_DIR) / "tools" / "content_import" / "runtime_lock.json";
    REQUIRE(fs::is_regular_file(lock_path));
    const auto parsed = band3::json::Parse(ReadFile(lock_path));
    REQUIRE(parsed.has_value());
    const auto& platforms = (*parsed)["platforms"];
    REQUIRE(platforms.IsObject());

    for (const char* plat : {"win-amd64", "linux-amd64"}) {
        const auto compiled = PinnedRuntimeForPlatform(plat);
        REQUIRE(compiled.has_value());
        const auto& json_plat = platforms[plat];
        REQUIRE(json_plat.IsObject());
        CHECK(compiled->python_version == json_plat["python_version"].Text());
        CHECK(compiled->archive_kind == json_plat["archive_kind"].Text());
        CHECK(compiled->name == json_plat["name"].Text());
        CHECK(compiled->url == json_plat["url"].Text());
        CHECK(compiled->sha256 == json_plat["sha256"].Text());
        CHECK(compiled->size == uint64_t(json_plat["size"].Number(0)));
        CHECK(compiled->python_rel == json_plat["python_rel"].Text());
        CHECK(compiled->lock_hash.size() == 12);
        const auto& json_wheels = json_plat["wheels"];
        REQUIRE(json_wheels.IsArray());
        REQUIRE(compiled->wheels.size() == json_wheels.Items().size());
        for (size_t i = 0; i < compiled->wheels.size(); ++i) {
            const auto& jw = json_wheels.Items()[i];
            CHECK(compiled->wheels[i].name == jw["name"].Text());
            CHECK(compiled->wheels[i].url == jw["url"].Text());
            CHECK(compiled->wheels[i].sha256 == jw["sha256"].Text());
            CHECK(compiled->wheels[i].size == uint64_t(jw["size"].Number(0)));
        }
    }
}

TEST_CASE("content_import_runtime verifies, unpacks zip, rejects bad archives, and prunes old runtimes") {
    TempRoot tmp("band3_ci_runtime_zip");

    const std::string zip_bytes = test_zip::StoredZip({
        {"python.exe", "fake-python-binary", 0, 0, std::nullopt, std::nullopt, 0100755u},
        {"Lib/site.py", "# stub\n"},
    });
    const fs::path archive = tmp.path / "py.zip";
    WriteFile(archive, zip_bytes);

    RuntimeArtifact art;
    art.platform = "win-amd64";
    art.python_version = "3.11.9";
    art.archive_kind = "zip";
    art.name = "py.zip";
    art.sha256 = band3::net::Sha256Hex(zip_bytes);
    art.size = zip_bytes.size();
    art.python_rel = "python.exe";
    art.lock_hash = "aabbccddeeff";

    // Wrong SHA-256 or wrong size fails before unpacking
    RuntimeArtifact bad_sha = art;
    bad_sha.sha256 = std::string(64, '0');
    CHECK_FALSE(InstallRuntimeFromArchive(archive, tmp.path, bad_sha).empty());
    CHECK_FALSE(FindInstalledPython(tmp.path, art).has_value());

    // Pre-create an old runtime folder and an unrelated folder under runtime/
    WriteFile(RuntimeFolder(tmp.path, "000000000000") / "old.txt", "old");
    WriteFile(RuntimeRoot(tmp.path) / "keep-other" / "note.txt", "keep");

    // Synthetic wheel unpacked alongside Python into site-packages/
    const std::string whl_bytes = test_zip::StoredZip({
        {"fake_pkg/__init__.py", "VALUE = 42\n"},
    });
    const fs::path whl_path = tmp.path / "fake_pkg-1.0.whl";
    WriteFile(whl_path, whl_bytes);
    art.wheels.push_back(RuntimeWheel{
        "fake_pkg-1.0.whl",
        "https://example.invalid/fake_pkg-1.0.whl",
        band3::net::Sha256Hex(whl_bytes),
        whl_bytes.size(),
    });

    // Missing wheel fails cleanly
    CHECK_FALSE(InstallRuntimeFromArchive(archive, tmp.path, art).empty());

    // Valid archive + wheel installs cleanly, unpacks site-packages, marks ready, and prunes old
    CHECK(InstallRuntimeFromArchive(archive, tmp.path, art, {whl_path}).empty());
    const auto py = FindInstalledPython(tmp.path, art);
    REQUIRE(py.has_value());
    CHECK(*py == RuntimeFolder(tmp.path, art.lock_hash) / "python.exe");
    CHECK(ReadFile(*py) == "fake-python-binary");
    CHECK(ReadFile(RuntimeFolder(tmp.path, art.lock_hash) / "site-packages" / "fake_pkg" / "__init__.py") ==
          "VALUE = 42\n");
    CHECK_FALSE(fs::exists(RuntimeFolder(tmp.path, "000000000000")));
    CHECK(fs::exists(RuntimeRoot(tmp.path) / "keep-other" / "note.txt"));

    // Path traversal entry inside zip is rejected
    const std::string evil_zip = test_zip::StoredZip({
        {"../escape.txt", "nope"},
        {"python.exe", "x"},
    });
    const fs::path evil_path = tmp.path / "evil.zip";
    WriteFile(evil_path, evil_zip);
    RuntimeArtifact evil_art = art;
    evil_art.wheels.clear();
    evil_art.lock_hash = "112233445566";
    evil_art.sha256 = band3::net::Sha256Hex(evil_zip);
    evil_art.size = evil_zip.size();
    CHECK_FALSE(InstallRuntimeFromArchive(evil_path, tmp.path, evil_art).empty());
    CHECK_FALSE(fs::exists(tmp.path / "runtime" / "escape.txt"));
}

TEST_CASE("content_import_runtime FindScriptsParent supports packaged and dev layouts") {
    TempRoot tmp("band3_ci_scripts");

    // Packaged layout: <exe>/content_import/__init__.py
    const fs::path pkg_exe = tmp.path / "pkg";
    WriteFile(pkg_exe / "content_import" / "__init__.py", "");
    const auto pkg_found = FindScriptsParent(pkg_exe);
    REQUIRE(pkg_found.has_value());
    CHECK(*pkg_found == pkg_exe);

    // Dev layout: walking up from repo's build dir finds <repo>/tools
    const fs::path dev_exe = fs::path(BAND3_ROOT_DIR) / "out" / "build" / "win-amd64-release";
    const auto dev_found = FindScriptsParent(dev_exe);
    REQUIRE(dev_found.has_value());
    CHECK(*dev_found == fs::path(BAND3_ROOT_DIR) / "tools");
}

TEST_CASE("content_import_runtime RunImportCommand runs describe with logging and below-normal priority") {
    TempRoot tmp("band3_ci_runner");

    const fs::path scripts_parent = fs::path(BAND3_ROOT_DIR) / "tools";
    const fs::path log_file = ImportLogPath(tmp.path, "rb2", "20261124-120000");

    std::vector<RunnerEvent> seen;
    RunnerCall call;
#ifdef _WIN32
    call.python_exe = "python.exe";
#else
    call.python_exe = "python3";
#endif
    call.scripts_parent = scripts_parent;
    call.args = {"describe"};
    call.log_path = log_file;
    call.below_normal_priority = true;
    call.on_event = [&](const RunnerEvent& ev) { seen.push_back(ev); };

    const RunnerResult res = RunImportCommand(call);
    if (!res.started) {
        // CI/dev environment without system python on PATH: still verify clean error path.
        CHECK_FALSE(res.error.empty());
        return;
    }

    CHECK(res.exit_code == 0);
    CHECK_FALSE(res.cancelled);
    CHECK(res.error.empty());
    REQUIRE(!seen.empty());
    CHECK(seen[0].stage == "describe");
    REQUIRE(fs::is_regular_file(log_file));
    const std::string log_text = ReadFile(log_file);
    CHECK(log_text.find("@@IMPORT ") != std::string::npos);
    CHECK(log_text.find("# exit_code: 0") != std::string::npos);
}

TEST_CASE("a folder just unpacked moves once whatever has a file in it open lets go") {
    TempRoot root("band3_move_into_place_test");
    const fs::path from = root.path / "staging", to = root.path / "final";
    WriteFile(from / "python.exe", "x");
    std::ifstream held(from / "python.exe", std::ios::binary);
    REQUIRE(held);
#ifdef _WIN32
    // still held when it gives up: the reason, and nothing moved
    CHECK(MoveIntoPlace(from, to, std::chrono::milliseconds(0)));
    CHECK(fs::exists(from / "python.exe"));
#endif
    std::thread scanner([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        held.close();
    });
    CHECK_FALSE(MoveIntoPlace(from, to));
    scanner.join();
    CHECK(fs::exists(to / "python.exe"));
    CHECK_FALSE(fs::exists(from));
}
