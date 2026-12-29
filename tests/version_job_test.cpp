// Checks adding a game version in the background (src/Launcher/version_job.h),
// with a download that isn't one.

#include <doctest/doctest.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include "disc_builder.h"
#include "game_files_builder.h"
#include "src/Launcher/version_job.h"
#include "test_zip.h"

using namespace band3::content;
using band3::launcher::VersionJob;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    fs::path path = fs::temp_directory_path() / "band3_version_job_test";
    TempFolder() {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

std::string Zipped(const game_test::Files& files) {
    std::vector<test_zip::File> entries;
    for (const auto& [name, data] : files) entries.push_back({.name = name, .data = data});
    return test_zip::StoredZip(entries);
}

bool Finishes(const VersionJob& job) {
    for (int i = 0; i < 1000 && !job.Done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return job.Done();
}

}  // namespace

TEST_CASE("version job: a download is added, and its zip doesn't stay") {
    TempFolder folder;
    const fs::path versions = folder.path / "game_versions";
    auto job = VersionJob::DownloadAndAdd(
        [](const fs::path& zip, const std::function<bool(int64_t, int64_t)>& progress, const std::atomic<bool>*) {
            CHECK(progress(5, 10));
            disc_test::WriteFile(zip, Zipped(game_test::Tu5()));
            return std::string();
        },
        versions, "2026-12-29");
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "");
    CHECK(job->Version() == GameVersion::kTu5);
    CHECK(job->At() == VersionJob::Stage::kAdding);
    CHECK(job->Bytes() == job->Total());
    const auto added = FindAdded(versions, GameVersion::kTu5);
    REQUIRE(added);
    CHECK(added->problem.empty());
    CHECK(ReadVersionNote(added->folder).date == "2026-12-29");
    // only the version is left
    CHECK(std::distance(fs::directory_iterator(versions), fs::directory_iterator()) == 1);
}

TEST_CASE("version job: a download that fails, or isn't a version, says why and leaves nothing") {
    TempFolder folder;
    const fs::path versions = folder.path / "game_versions";
    auto job = VersionJob::DownloadAndAdd(
        [](const fs::path&, const std::function<bool(int64_t, int64_t)>&, const std::atomic<bool>*) {
            return std::string("the server said 503");
        },
        versions, "");
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "The server said 503.");
    job = VersionJob::DownloadAndAdd(
        [](const fs::path& zip, const std::function<bool(int64_t, int64_t)>&, const std::atomic<bool>*) {
            disc_test::WriteFile(zip, "not a zip at all, as a page saying sorry would be");
            return std::string();
        },
        versions, "");
    REQUIRE(Finishes(*job));
    CHECK(job->Error().find(".zip") != std::string::npos);
    CHECK_FALSE(FindAdded(versions, GameVersion::kTu5));
    CHECK(fs::is_empty(versions));
}

TEST_CASE("version job: it's cancelled by Cancel, and by going away") {
    TempFolder folder;
    std::atomic<bool> left = false;
    const auto slow = [&](const fs::path&, const std::function<bool(int64_t, int64_t)>& progress,
                          const std::atomic<bool>* cancel) {
        while (!cancel->load() && progress(1, 100)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        left = true;
        return std::string("the download was cancelled");
    };
    auto job = VersionJob::DownloadAndAdd(slow, folder.path / "v", "");
    CHECK(job->At() == VersionJob::Stage::kDownloading);
    CHECK_FALSE(job->Done());
    job->Cancel();
    REQUIRE(Finishes(*job));
    CHECK(job->Cancelled());
    CHECK(job->Error() == "The download was cancelled.");
    left = false;
    job = VersionJob::DownloadAndAdd(slow, folder.path / "v", "");
    job.reset();
    CHECK(left);
}

TEST_CASE("version job: files the player has") {
    TempFolder folder;
    for (const auto& [name, data] : game_test::Deluxe()) disc_test::WriteFile(folder.path / "dx" / name, data);
    auto job = VersionJob::Add(InspectVersion(folder.path / "dx"), folder.path / "v", "");
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "");
    CHECK(job->Version() == GameVersion::kDeluxe);
    CHECK(FindAdded(folder.path / "v", GameVersion::kDeluxe));
}
