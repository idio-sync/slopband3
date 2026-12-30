// Checks adding a game version in the background (src/Launcher/version_job.h),
// with a download that isn't one.

#include <doctest/doctest.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include "disc_builder.h"
#include "game_files_builder.h"
#include "src/Launcher/version_job.h"
#include "test_zip.h"
#include "update_builder.h"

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
        {[](const fs::path& zip, const std::function<bool(int64_t, int64_t)>& progress, const std::atomic<bool>*) {
            CHECK(progress(5, 10));
            disc_test::WriteFile(zip, Zipped(game_test::Tu5()));
            return std::string();
        }},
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
        {[](const fs::path&, const std::function<bool(int64_t, int64_t)>&, const std::atomic<bool>*) {
            return std::string("the server said 503");
        }},
        versions, "");
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "The server said 503.");
    job = VersionJob::DownloadAndAdd(
        {[](const fs::path& zip, const std::function<bool(int64_t, int64_t)>&, const std::atomic<bool>*) {
            disc_test::WriteFile(zip, "not a zip at all, as a page saying sorry would be");
            return std::string();
        }},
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
    auto job = VersionJob::DownloadAndAdd({slow}, folder.path / "v", "");
    CHECK(job->At() == VersionJob::Stage::kDownloading);
    CHECK_FALSE(job->Done());
    job->Cancel();
    REQUIRE(Finishes(*job));
    CHECK(job->Cancelled());
    CHECK(job->Error() == "The download was cancelled.");
    left = false;
    job = VersionJob::DownloadAndAdd({slow}, folder.path / "v", "");
    job.reset();
    CHECK(left);
}

TEST_CASE("version job: the second download is for when the first can't be had or used") {
    TempFolder folder;
    const fs::path versions = folder.path / "game_versions";
    const std::string disc = update_test::DiscXex(), package = update_test::Package(update_test::Xexp(disc));
    disc_test::WriteFile(folder.path / "disc" / "default.xex", disc);
    disc_test::WriteFile(folder.path / "other" / "default.xex", update_test::DiscXex("a different disc's"));
    int whole_asked = 0;
    using Progress = std::function<bool(int64_t, int64_t)>;
    const VersionJob::Downloader whole = [&](const fs::path& zip, const Progress&, const std::atomic<bool>*) {
        whole_asked++;
        disc_test::WriteFile(zip, Zipped(game_test::Tu5("the whole files")));
        return std::string();
    };
    const VersionJob::Downloader console = [&](const fs::path& zip, const Progress&, const std::atomic<bool>*) {
        disc_test::WriteFile(zip, test_zip::StoredZip({{.name = "45410914/000B0000/tu00000001_00000000",
                                                        .data = package}}));
        return std::string();
    };
    const VersionJob::Downloader gone = [](const fs::path&, const Progress&, const std::atomic<bool>*) {
        return std::string("the server said 404");
    };
    const auto base = [&](const char* copy) {
        return UpdateBase{FolderSource(folder.path / copy), [](auto, auto, std::vector<uint8_t>& xex) {
                              const std::string made = game_test::Tu5()["default.xex"];
                              xex.assign(made.begin(), made.end());
                              return std::string();
                          }};
    };
    const auto archive = [&] {
        std::ifstream in(versions / "tu5" / "gen" / "patch_xbox_0.ark", std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };

    // the first does: the second isn't asked for
    auto job = VersionJob::DownloadAndAdd({console, whole}, versions, "", base("disc"));
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "");
    CHECK(job->PassedOver().empty());
    CHECK(whole_asked == 0);
    CHECK(archive() == "title update");

    // it's gone, or doesn't go on this copy
    job = VersionJob::DownloadAndAdd({gone, whole}, versions, "", base("disc"));
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "");
    CHECK(job->PassedOver() == std::vector<std::string>{"The server said 404."});
    CHECK(whole_asked == 1);
    CHECK(archive() == "the whole files");
    job = VersionJob::DownloadAndAdd({console, whole}, versions, "", base("other"));
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "");
    CHECK(job->PassedOver().size() == 1);
    CHECK(whole_asked == 2);

    // neither: the last one's reason, and the version there stays
    job = VersionJob::DownloadAndAdd({console, gone}, versions, "", base("other"));
    REQUIRE(Finishes(*job));
    CHECK(job->Error() == "The server said 404.");
    CHECK(archive() == "the whole files");

    // cancelled during the first: the second isn't started
    const VersionJob::Downloader slow = [](const fs::path&, const Progress& progress, const std::atomic<bool>*) {
        while (progress(1, 100)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return std::string("the download was cancelled");
    };
    job = VersionJob::DownloadAndAdd({slow, whole}, versions, "", base("disc"));
    job->Cancel();
    REQUIRE(Finishes(*job));
    CHECK(job->Cancelled());
    CHECK(whole_asked == 2);
    CHECK_FALSE(fs::exists(versions / "download.zip"));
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
