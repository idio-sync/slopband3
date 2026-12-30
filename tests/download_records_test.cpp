// Checks keeping rhythmverse.json, what band3 downloaded from RhythmVerse
// (src/Net/download_records.cpp), in a folder of its own.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <latch>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "src/Net/download_records.h"

namespace fs = std::filesystem;
using namespace band3::rhythmverse;

namespace {

struct Folder {
    fs::path path;
    explicit Folder(const char* name) : path(fs::temp_directory_path() / name) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path File() const { return path / kRecordsFile; }
    std::string Text() const {
        std::ostringstream text;
        text << std::ifstream(File(), std::ios::binary).rdbuf();
        return text.str();
    }
};

void Write(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

DownloadRecord Rec(std::string file, std::string hash, std::string pending = {}) {
    DownloadRecord record;
    record.file_name = std::move(file);
    record.hash = std::move(hash);
    record.pending_hash = std::move(pending);
    record.downloaded = 1000;
    return record;
}

void Put(RecordsStore& store, const fs::path& folder, const std::string& id, DownloadRecord record) {
    store.Change(folder, [&](DownloadRecords& records, CheckState&) {
        records[id] = record;
        return true;
    });
}

}

TEST_CASE("records are written as they change, and read by the next run") {
    const Folder folder("band3_records_test");
    {
        RecordsStore store;
        CHECK(store.Current(folder.path).empty());
        CHECK_FALSE(fs::exists(folder.File()));  // nothing to write yet
        Put(store, folder.path, "f1", Rec("a_f1", "one"));
        store.Change(folder.path, [](DownloadRecords&, CheckState& check) {
            check = {5, 7};
            return true;
        });
        // a change that says there's nothing to write
        const std::string before = folder.Text();
        store.Change(folder.path, [](DownloadRecords&, CheckState&) { return false; });
        CHECK(folder.Text() == before);
    }
    RecordsStore store;
    const auto records = store.Current(folder.path);
    REQUIRE(records.size() == 1);
    CHECK(records.at("f1").hash == "one");
    CHECK(store.Check().through == 5);
    CHECK(store.Check().at == 7);
}

TEST_CASE("a change without reading first keeps what the file has") {
    const Folder folder("band3_records_change_test");
    Write(folder.File(), FormatRecords({{"f1", Rec("a_f1", "one")}}));
    RecordsStore store;
    Put(store, folder.path, "f2", Rec("b_f2", "two"));
    CHECK(ParseRecords(folder.Text()).size() == 2);
}

TEST_CASE("records that can't be read are left alone, and join this session's once they can") {
    const Folder folder("band3_records_unreadable_test");
    // a folder by the file's name: there, but not to be read
    fs::create_directories(folder.File() / "in the way");
    std::vector<std::string> warnings;
    RecordsStore store([&](const std::string& what) { warnings.push_back(what); });
    CHECK(store.Current(folder.path).empty());
    Put(store, folder.path, "f2", Rec("b_f2", "two"));
    CHECK(fs::is_directory(folder.File()));
    CHECK(store.Current(folder.path).size() == 1);  // this session's still counts
    CHECK(warnings.size() == 1);                    // said once

    fs::remove_all(folder.File());
    Write(folder.File(), FormatRecords({{"f1", Rec("a_f1", "one")}, {"f2", Rec("b_f2", "old")}}, {5, 7}));
    const auto records = store.Current(folder.path);
    REQUIRE(records.size() == 2);
    CHECK(records.at("f1").hash == "one");
    CHECK(records.at("f2").hash == "two");  // downloaded since the file was written
    CHECK(store.Check().through == 5);
    CHECK(ParseRecords(folder.Text()).at("f2").hash == "two");  // and written
}

TEST_CASE("a folder that isn't there yet is read once it is") {
    const Folder drive("band3_records_drive_test");
    const fs::path folder = drive.path / "rhythmverse";
    RecordsStore store;
    CHECK(store.Current(folder).empty());
    // the drive comes back with what was on it
    fs::create_directories(folder);
    Write(folder / kRecordsFile, FormatRecords({{"f1", Rec("a_f1", "one")}}));
    Put(store, folder, "f2", Rec("b_f2", "two"));
    RecordsStore next;
    CHECK(next.Current(folder).size() == 2);
}

TEST_CASE("an update in place is the version downloaded") {
    const Folder folder("band3_records_pending_test");
    Write(folder.File(), FormatRecords({{"f1", Rec("a_f1", "one", "two")}}));
    Write(folder.path / "a_f1", "old");
    Write(folder.path / "a_f1.pending", "new");
    RecordsStore store;
    CHECK(store.Current(folder.path).at("f1").pending_hash == "two");
    fs::rename(folder.path / "a_f1.pending", folder.path / "a_f1");
    const DownloadRecord record = store.Current(folder.path).at("f1");
    CHECK(record.hash == "two");
    CHECK(record.pending_hash.empty());
    CHECK(ParseRecords(folder.Text()).at("f1").hash == "two");
}

TEST_CASE("a record without a time takes its file's") {
    const Folder folder("band3_records_time_test");
    DownloadRecord record = Rec("a_f1", "one");
    record.downloaded = 0;
    Write(folder.File(), FormatRecords({{"f1", record}}));
    Write(folder.path / "a_f1", "song");
    RecordsStore store;
    CHECK(store.Current(folder.path).at("f1").downloaded > 1'600'000'000);
    CHECK(ParseRecords(folder.Text()).at("f1").downloaded > 1'600'000'000);
}

TEST_CASE("the last write has every thread's changes") {
    const Folder folder("band3_records_threads_test");
    std::mutex warnings_mutex;
    std::string warnings;  // text, so a failure says what they were
    for (int round = 0; round < 40; round++) {
        // a file to read first: one thread's write mustn't replace it while
        // another still reads it, which Windows refuses
        Write(folder.File(), FormatRecords({{"old", Rec("song_old", "v")}}));
        RecordsStore store([&](const std::string& what) {
            std::lock_guard lock(warnings_mutex);
            warnings += what + "; ";
        });
        std::latch ready(8);
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; t++) {
            threads.emplace_back([&, t] {
                ready.arrive_and_wait();
                const std::string id = "f" + std::to_string(t);
                Put(store, folder.path, id, Rec("song_" + id, "v"));
            });
        }
        for (auto& thread : threads) thread.join();
        CHECK(ParseRecords(folder.Text()).size() == 9);
    }
    CHECK(warnings == "");
}
