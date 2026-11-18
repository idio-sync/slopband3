// Checks installing a nightly in place (src/Net/update_apply.cpp) on a
// temporary folder: unpacking a zip, the swap, a swap that fails or is cut off
// at every move, going back and forward, and cleaning up after.

#include <doctest/doctest.h>
#include <atomic>
#include <cstdio>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <ostream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>
#include "src/Net/sha256.h"
#include "src/Net/update_apply.h"
#include "test_zip.h"

#ifdef _WIN32
#include <share.h>
#endif

using namespace band3::update;
namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr std::string_view kLib = ".dll";
#else
constexpr std::string_view kLib = ".so";
#endif

std::string Lib(std::string_view name) { return std::string(name) + std::string(kLib); }
std::string Exe() { return std::string(ExecutableName()); }

// a folder of its own under the system's temporary one, deleted after
struct TempRoot {
    fs::path path;
    TempRoot() {
        std::random_device random;
        path = fs::temp_directory_path() /
               ("band3_update_apply_" + std::to_string(random()) + "_" + std::to_string(random()));
        fs::create_directories(path);
    }
    // a copy of `model`'s folder, quicker than making it again
    explicit TempRoot(const fs::path& model) : TempRoot() { fs::copy(model, path, fs::copy_options::recursive); }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempRoot(const TempRoot&) = delete;
    TempRoot& operator=(const TempRoot&) = delete;
};

void WriteFile(const fs::path& root, std::string_view rel, std::string_view data) {
    const fs::path p = PathIn(root, rel);
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::string ReadFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

// every folder ("name/") and file (with its contents) under `root`, or under
// it but outside update/ when `outside_update`
std::map<std::string, std::string> Snapshot(const fs::path& root, bool outside_update = false) {
    std::map<std::string, std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        const std::u8string u8 = fs::relative(e.path(), root).generic_u8string();
        std::string rel(u8.begin(), u8.end());
        if (outside_update && (rel == "update" || rel.starts_with("update/"))) continue;
        if (e.is_directory()) {
            out[rel + "/"] = "";
        } else {
            out[rel] = ReadFile(e.path());
        }
    }
    return out;
}

std::string Describe(const std::map<std::string, std::string>& snap) {
    std::string out;
    for (const auto& [k, v] : snap) out += k + " (" + std::to_string(v.size()) + ")\n";
    return out;
}

// the build before: one from before files.txt, with the player's files beside it
void OldInstall(const fs::path& root) {
    WriteFile(root, Exe(), "old executable");
    WriteFile(root, Lib("rexruntime"), "old runtime");
    WriteFile(root, Lib("oldname"), "a library the new build renames");
    WriteFile(root, "README.txt", "band3 aaaaaaa: Rock Band 3, recompiled for PC.\n");
    WriteFile(root, "LICENSE.md", "old license");
    WriteFile(root, "settings-reference.md", "dropped by the new build");
    WriteFile(root, "licenses/x.txt", "old x");
    // the player's
    WriteFile(root, "band3.toml", "[game]\nfullscreen = true\n");
    WriteFile(root, "logs/band3.log", "a log line\n");
}

const std::vector<std::string>& NewFiles() {
    static const std::vector<std::string> files = {
        Exe(), Lib("rexruntime"), Lib("newname"), "README.txt", "LICENSE.md", "licenses/x.txt", "licenses/sub/y.txt",
    };
    return files;
}

std::string FilesTxt() {
    std::string out;
    for (const std::string& f : NewFiles()) out += f + "\n";
    return out;
}

std::string NewContents(const std::string& rel) {
    if (rel == "README.txt") return "band3 bbbbbbb: Rock Band 3, recompiled for PC.\n";
    if (rel == "files.txt") return FilesTxt();
    return "new " + rel;
}

// the new build's zip, with files.txt and folders' own entries
std::string NewZip(std::string_view readme = {}) {
    std::vector<test_zip::File> files;
    files.push_back({.name = "band3/", .data = "", .mode = 040755});
    files.push_back({.name = "band3/licenses/", .data = "", .mode = 040755});
    for (const std::string& f : NewFiles()) {
        test_zip::File file{.name = "band3/" + f, .data = NewContents(f)};
        if (f == Exe()) file.mode = 0100755;
        if (f == "README.txt" && !readme.empty()) file.data = std::string(readme);
        files.push_back(file);
    }
    files.push_back({.name = "band3/files.txt", .data = FilesTxt()});
    return test_zip::StoredZip(files);
}

State NewState() { return State{.previous = "aaaaaaa", .current = "bbbbbbb", .date = "2026-11-17", .complete = true}; }

// the old install, the new build unpacked and its plan
SwapPlan Prepare(const fs::path& root) {
    OldInstall(root);
    const Unpacked unpacked = Unpack(root, NewZip(), "bbbbbbb");
    REQUIRE_MESSAGE(unpacked.error.empty(), unpacked.error);
    return PlanInstall(root, unpacked.files);
}

// a mover that renames, recording each move, and fails (without renaming) on
// the calls numbered in `fail` from 0, or from `fail_from` on
struct TestMover {
    std::vector<std::pair<fs::path, fs::path>> calls;
    std::set<size_t> fail;
    size_t fail_from = SIZE_MAX;
    // throws Crash instead, at this call: the process ending partway, before
    // the rename or, with `crash_after_rename`, right after it
    size_t crash_at = SIZE_MAX;
    bool crash_after_rename = false;
    Mover Get() {
        return [this](const fs::path& from, const fs::path& to) -> std::error_code {
            const size_t n = calls.size();
            calls.emplace_back(from, to);
            if (n == crash_at) {
                if (crash_after_rename) (void)Rename(from, to);
                throw Crash{};
            }
            if (fail.contains(n) || n >= fail_from) return std::make_error_code(std::errc::permission_denied);
            return Rename(from, to);
        };
    }
    struct Crash {};
};

bool Exists(const fs::path& root, std::string_view rel) { return fs::exists(PathIn(root, rel)); }

// moves made with `rename`, never retried; the executable replaced in one
// rename (Linux's way, which works on Windows too while nothing runs it) or
// moved out then in, or as this platform does by default
MoveOptions Opts(Mover rename, std::optional<bool> replace = std::nullopt) {
    MoveOptions options;
    options.rename = std::move(rename);
    options.retry_for = std::chrono::milliseconds(0);
    if (replace) options.replace_executable = *replace;
    return options;
}

// the ways the executable's moves are made: both, everywhere
constexpr bool kReplaceModes[] = {false, true};

}

TEST_CASE("update apply: Writable makes and deletes update/.probe") {
    TempRoot t;
    std::string why;
    CHECK(Writable(t.path, &why));
    CHECK(why.empty());
    CHECK(fs::is_directory(t.path / "update"));
    CHECK_FALSE(fs::exists(t.path / "update" / ".probe"));

    // a "folder" that is a file can't hold update/
    WriteFile(t.path, "not_a_folder", "x");
    CHECK_FALSE(Writable(t.path / "not_a_folder", &why));
    CHECK_FALSE(why.empty());
}

TEST_CASE("update apply: Unpack extracts the build and lists files.txt's files") {
    TempRoot t;
    const Unpacked u = Unpack(t.path, NewZip(), "bbbbbbb");
    REQUIRE_MESSAGE(u.error.empty(), u.error);
    CHECK(u.commit == "bbbbbbb");
    std::vector<std::string> expected = NewFiles();
    expected.push_back("files.txt");
    CHECK(std::set<std::string>(u.files.begin(), u.files.end()) == std::set<std::string>(expected.begin(), expected.end()));
    CHECK(u.files.size() == expected.size());
    for (const std::string& f : expected) CHECK(ReadFile(PathIn(t.path / "update" / "new", f)) == NewContents(f));

    // what was in update/new/ before is gone
    WriteFile(t.path, "update/new/stale.txt", "stale");
    const Unpacked again = Unpack(t.path, NewZip(), "bbbbbbb");
    REQUIRE(again.error.empty());
    CHECK_FALSE(Exists(t.path, "update/new/stale.txt"));

    // a longer commit either way round
    CHECK(Unpack(t.path, NewZip("band3 bbbbbbbcafe: x\n"), "bbbbbbb").error.empty());
    CHECK(Unpack(t.path, NewZip(), "bbbbbbbcafe").error.empty());
}

TEST_CASE("update apply: Unpack without files.txt lists every file") {
    TempRoot t;
    const std::string zip = test_zip::StoredZip({
        {.name = "band3/README.txt", .data = "band3 bbbbbbb: x\n"},
        {.name = "band3/" + Exe(), .data = "exe"},
        {.name = "band3/licenses/a.txt", .data = "a"},
    });
    const Unpacked u = Unpack(t.path, zip, "bbbbbbb");
    REQUIRE_MESSAGE(u.error.empty(), u.error);
    CHECK(u.files == std::vector<std::string>{"README.txt", Exe(), "licenses/a.txt"});
}

TEST_CASE("update apply: Unpack refuses unsafe entries, a wrong commit and a bad files.txt") {
    TempRoot t;
    auto refused = [&](const std::string& zip, std::string_view commit = "bbbbbbb") {
        const Unpacked u = Unpack(t.path, zip, commit);
        CHECK_FALSE(u.error.empty());
        CHECK(u.files.empty());
        // nothing written outside update/new/, and nothing left in it
        CHECK_FALSE(Exists(t.path, "evil.txt"));
        CHECK_FALSE(Exists(t.path, "update/evil.txt"));
        CHECK((!Exists(t.path, "update/new") || fs::is_empty(t.path / "update" / "new")));
    };
    const test_zip::File readme{.name = "band3/README.txt", .data = "band3 bbbbbbb: x\n"};
    // zip slip
    refused(test_zip::StoredZip({readme, {.name = "band3/../evil.txt", .data = "x"}}));
    refused(test_zip::StoredZip({readme, {.name = "band3/../../evil.txt", .data = "x"}}));
    refused(test_zip::StoredZip({readme, {.name = "evil.txt", .data = "x"}}));
    refused(test_zip::StoredZip({readme, {.name = "/evil.txt", .data = "x"}}));
    refused(test_zip::StoredZip({readme, {.name = "band3/..\\evil.txt", .data = "x"}}));
    refused(test_zip::StoredZip({readme, {.name = "band3/../", .data = "", .mode = 040755}}));
    // the wrong build
    refused(NewZip(), "ccccccc");
    refused(NewZip("band3 ccccccc: x\n"));
    refused(NewZip("no commit here\n"));
    refused(test_zip::StoredZip({{.name = "band3/a.txt", .data = "no README"}}));
    // files.txt naming a file that isn't there, or an unsafe one
    refused(test_zip::StoredZip({readme, {.name = "band3/files.txt", .data = "README.txt\nmissing.dll\n"}}));
    refused(test_zip::StoredZip({readme, {.name = "band3/files.txt", .data = "README.txt\n../evil.txt\n"}}));
    // not a zip
    refused("not a zip");
}

#ifndef _WIN32
TEST_CASE("update apply: Unpack sets Unix modes and makes the executable executable") {
    TempRoot t;
    const std::string zip = test_zip::StoredZip({
        {.name = "band3/README.txt", .data = "band3 bbbbbbb: x\n", .mode = 0100644},
        {.name = "band3/band3", .data = "exe", .mode = 0100755},
        {.name = "band3/tool", .data = "tool", .mode = 0100750},
        // no permissions in its mode: the executable is made executable anyway
        {.name = "band3/plain", .data = "plain", .mode = 0},
    });
    const Unpacked u = Unpack(t.path, zip, "bbbbbbb");
    REQUIRE_MESSAGE(u.error.empty(), u.error);
    const fs::path in = t.path / "update" / "new";
    using fs::perms;
    CHECK((fs::status(in / "band3").permissions() & perms::all) == static_cast<perms>(0755));
    CHECK((fs::status(in / "tool").permissions() & perms::all) == static_cast<perms>(0750));
    CHECK((fs::status(in / "README.txt").permissions() & perms::all) == static_cast<perms>(0644));
    CHECK((fs::status(in / "plain").permissions() & perms::owner_exec) == perms::none);
}
#endif

TEST_CASE("update apply: a swap installs the new build and keeps the old in previous/") {
    for (const bool replace : kReplaceModes) {
        CAPTURE(replace);
        TempRoot t;
        const fs::path& root = t.path;
        const SwapPlan plan = Prepare(root);
        const auto before = Snapshot(root);

        TestMover mover;
        const std::string error = Swap(root, plan, NewState(), Opts(mover.Get(), replace));
        REQUIRE_MESSAGE(error.empty(), error);

        // the new build in place
        for (const std::string& f : NewFiles()) CHECK(ReadFile(PathIn(root, f)) == NewContents(f));
        CHECK(ReadFile(root / "files.txt") == FilesTxt());
        // the old one, its dropped and renamed files too, in previous/
        const std::vector<std::string> old_files = {Exe(), Lib("rexruntime"), Lib("oldname"), "README.txt",
                                                    "LICENSE.md", "settings-reference.md", "licenses/x.txt"};
        for (const std::string& f : old_files) {
            CHECK_MESSAGE(ReadFile(PathIn(root, "update/previous/" + f)) == before.at(f), f);
        }
        CHECK_FALSE(Exists(root, "settings-reference.md"));
        CHECK_FALSE(Exists(root, Lib("oldname")));
        // the player's files, untouched
        CHECK(ReadFile(root / "band3.toml") == before.at("band3.toml"));
        CHECK(ReadFile(root / "logs" / "band3.log") == before.at("logs/band3.log"));
        // state.toml written, the journal and the swap's own files gone
        const auto state = ReadState(ReadFile(root / "update" / "state.toml"));
        REQUIRE(state);
        CHECK(state->previous == "aaaaaaa");
        CHECK(state->current == "bbbbbbb");
        CHECK(state->complete);
        CHECK(CanGoBack(state));
        CHECK_FALSE(Exists(root, "update/swap.toml"));
        CHECK_FALSE(Exists(root, "update/swap.done"));
        CHECK_FALSE(Exists(root, "update/state.toml.next"));
        CHECK_FALSE(Exists(root, "update/state.toml.before"));
        CHECK_FALSE(Exists(root, "update/.link-probe"));

        // the executable's moves were the last of the files': out then in,
        // back to back, or one rename over it
        const fs::path exe = PathIn(root, Exe());
        size_t out_at = SIZE_MAX, in_at = SIZE_MAX;
        for (size_t i = 0; i < mover.calls.size(); i++) {
            if (mover.calls[i].first == exe) out_at = i;
            if (mover.calls[i].second == exe) in_at = i;
        }
        REQUIRE(in_at != SIZE_MAX);
        CHECK(mover.calls[in_at].first == PathIn(root, "update/new/" + Exe()));
        if (replace) {
            CHECK(out_at == SIZE_MAX);
        } else {
            CHECK(in_at == out_at + 1);
        }
        for (size_t i = in_at + 1; i < mover.calls.size(); i++) {
            const std::u8string name = mover.calls[i].second.filename().u8string();
            CHECK(std::string(name.begin(), name.end()).starts_with("state.toml"));
        }

        // folders a file was moved out of and left empty are gone
        CHECK_FALSE(Exists(root, "update/new/licenses/sub"));
    }
#ifndef _WIN32
    // Linux replaces its executable in one rename by default
    CHECK(MoveOptions{}.replace_executable);
#endif
}

TEST_CASE("update apply: a swap refuses to leave no executable") {
    TempRoot t;
    SwapPlan plan = Prepare(t.path);
    std::erase(plan.move_in, Exe());
    const auto before = Snapshot(t.path);
    CHECK_FALSE(Swap(t.path, plan, NewState(), Opts(Rename)).empty());
    CHECK(Snapshot(t.path) == before);
}

TEST_CASE("update apply: an incoming executable that can't be read stops it before anything moves") {
    for (const bool replace : kReplaceModes) {
        CAPTURE(replace);
        TempRoot t;
        const SwapPlan plan = Prepare(t.path);
        const fs::path incoming = PathIn(t.path, "update/new/" + Exe());
        // a folder where it should be
        fs::remove(incoming);
        fs::create_directories(incoming);
        auto before = Snapshot(t.path);
        TestMover mover;
        std::string error = Swap(t.path, plan, NewState(), Opts(mover.Get(), replace));
        CHECK(error.find(Exe()) != std::string::npos);
        CHECK(mover.calls.empty());
        CHECK(Snapshot(t.path) == before);
        // not there at all
        fs::remove(incoming);
        before = Snapshot(t.path);
        CHECK_FALSE(Swap(t.path, plan, NewState(), Opts(mover.Get(), replace)).empty());
        CHECK(mover.calls.empty());
        CHECK(Snapshot(t.path) == before);
    }
#ifdef _WIN32
    // held open without sharing, as an antivirus scan can hold it
    for (const bool going_back : {false, true}) {
        CAPTURE(going_back);
        TempRoot t;
        const SwapPlan plan = Prepare(t.path);
        if (going_back) REQUIRE(Swap(t.path, plan, NewState(), Opts(Rename)).empty());
        const fs::path incoming = PathIn(t.path, (going_back ? "update/previous/" : "update/new/") + Exe());
        FILE* held = _wfsopen(incoming.c_str(), L"rb", _SH_DENYRW);
        REQUIRE(held);
        const auto before = Snapshot(t.path, true);
        TestMover mover;
        const std::string error = going_back ? GoBack(t.path, "2026-11-18", Opts(mover.Get()))
                                             : Swap(t.path, plan, NewState(), Opts(mover.Get()));
        std::fclose(held);
        CHECK(error.find(Exe()) != std::string::npos);
        CHECK(mover.calls.empty());
        CHECK(Snapshot(t.path, true) == before);
    }
#endif
}

TEST_CASE("update apply: a move that fails at any point leaves the folder as it was") {
    for (const bool replace : kReplaceModes) {
        CAPTURE(replace);
        // how many moves a whole swap makes
        size_t moves = 0;
        {
            TempRoot t;
            const SwapPlan plan = Prepare(t.path);
            TestMover mover;
            REQUIRE(Swap(t.path, plan, NewState(), Opts(mover.Get(), replace)).empty());
            moves = mover.calls.size();
        }
        REQUIRE(moves > 10);
        TempRoot model;
        const SwapPlan plan = Prepare(model.path);
        for (size_t n = 0; n < moves; n++) {
            CAPTURE(n);
            TempRoot t(model.path);
            const auto before = Snapshot(t.path);
            TestMover mover;
            mover.fail = {n};
            CHECK_FALSE(Swap(t.path, plan, NewState(), Opts(mover.Get(), replace)).empty());
            const auto after = Snapshot(t.path);
            CHECK_MESSAGE(after == before, "before:\n" << Describe(before) << "after:\n" << Describe(after));
            CHECK_FALSE(Exists(t.path, "update/swap.toml"));
        }
    }
}

TEST_CASE("update apply: when undoing fails too, the error says where every file is") {
    TempRoot t;
    const SwapPlan plan = Prepare(t.path);
    const auto before = Snapshot(t.path);
    TestMover mover;
    // the fourth move fails, and every one after: undoing too
    mover.fail_from = 3;
    const std::string error = Swap(t.path, plan, NewState(), Opts(mover.Get()));
    CHECK(error.find("update/previous/") != std::string::npos);
    for (const std::string& f : plan.move_out) CHECK_MESSAGE(error.find(f) != std::string::npos, f);
    // the journal stays, so the next start puts it right
    CHECK(Exists(t.path, "update/swap.toml"));
    const Recovery r = RecoverIfInterrupted(t.path, Opts(Rename));
    CHECK(r.recovered);
    CHECK_MESSAGE(r.error.empty(), r.error);
    CHECK(Snapshot(t.path) == before);
}

TEST_CASE("update apply: a swap cut off at any move is undone at the next start") {
    for (const bool replace : kReplaceModes) {
        CAPTURE(replace);
        // where the executable moves in, in a whole swap
        size_t moves = 0, exe_in = SIZE_MAX;
        {
            TempRoot t;
            const SwapPlan plan = Prepare(t.path);
            TestMover mover;
            REQUIRE(Swap(t.path, plan, NewState(), Opts(mover.Get(), replace)).empty());
            moves = mover.calls.size();
            for (size_t i = 0; i < moves; i++) {
                if (mover.calls[i].second == PathIn(t.path, Exe())) exe_in = i;
            }
        }
        REQUIRE(exe_in != SIZE_MAX);
        TempRoot model;
        const SwapPlan plan = Prepare(model.path);
        // cut off at move n: moves 0..n-1 were made, and n too when cut off
        // after its rename. n == moves: all of them, but not swap.toml's deletion
        for (size_t i = 0; i <= 2 * moves; i++) {
            const size_t n = i / 2;
            const bool after_rename = i % 2 == 1;
            CAPTURE(n);
            CAPTURE(after_rename);
            TempRoot t(model.path);
            const auto before = Snapshot(t.path);
            TestMover mover;
            if (n < moves) {
                mover.crash_at = n;
                mover.crash_after_rename = after_rename;
                CHECK_THROWS_AS(Swap(t.path, plan, NewState(), Opts(mover.Get(), replace)), TestMover::Crash);
            } else {
                // the journal as it was during the swap, put back after it
                std::string during;
                Mover keep = [&](const fs::path& from, const fs::path& to) {
                    if (during.empty()) during = ReadFile(t.path / "update" / "swap.toml");
                    return Rename(from, to);
                };
                REQUIRE(Swap(t.path, plan, NewState(), Opts(keep, replace)).empty());
                WriteFile(t.path, "update/swap.toml", during);
                // and update/swap.done, a byte for each move made
                WriteFile(t.path, "update/swap.done", std::string(moves, '.'));
            }
            REQUIRE(Exists(t.path, "update/swap.toml"));
            // replacing it, the executable's path never lacks one
            if (replace) CHECK(Exists(t.path, Exe()));

            const Recovery r = RecoverIfInterrupted(t.path, Opts(Rename, replace));
            CHECK(r.recovered);
            CHECK_MESSAGE(r.error.empty(), r.error);
            CHECK(r.restart_needed == (after_rename ? n >= exe_in : n > exe_in));
            CHECK(r.commit == "aaaaaaa");
            const auto after = Snapshot(t.path);
            CHECK_MESSAGE(after == before, "before:\n" << Describe(before) << "after:\n" << Describe(after));
            CHECK_FALSE(Exists(t.path, "update/swap.toml"));

            // and once more does nothing
            const Recovery again = RecoverIfInterrupted(t.path, Opts(Rename));
            CHECK_FALSE(again.recovered);
            CHECK(again.error.empty());
        }
    }
}

TEST_CASE("update apply: going back restores the old build, and again the new one") {
    for (const bool replace : kReplaceModes) {
        CAPTURE(replace);
        TempRoot t;
        const fs::path& root = t.path;
        // no update yet: nothing to go back to
        CHECK_FALSE(GoBack(root, "2026-11-18", Opts(Rename, replace)).empty());

        const SwapPlan plan = Prepare(root);
        const auto old_build = Snapshot(root, true);
        REQUIRE(Swap(root, plan, NewState(), Opts(Rename, replace)).empty());
        const auto new_build = Snapshot(root, true);
        CHECK(new_build != old_build);

        std::string error = GoBack(root, "2026-11-18", Opts(Rename, replace));
        REQUIRE_MESSAGE(error.empty(), error);
        const auto back = Snapshot(root, true);
        CHECK_MESSAGE(back == old_build, "expected:\n" << Describe(old_build) << "got:\n" << Describe(back));
        auto state = ReadState(ReadFile(root / "update" / "state.toml"));
        REQUIRE(state);
        CHECK(state->current == "aaaaaaa");
        CHECK(state->previous == "bbbbbbb");
        CHECK(state->date == "2026-11-18");
        CHECK(state->complete);
        CHECK(ReadFile(root / "update" / "previous" / "files.txt") == FilesTxt());
        CHECK(ReadFile(PathIn(root, "update/previous/" + Exe())) == NewContents(Exe()));
        CHECK_FALSE(Exists(root, "update/previous.tmp"));
        CHECK_FALSE(Exists(root, "update/swap.toml"));

        error = GoBack(root, "2026-11-19", Opts(Rename, replace));
        REQUIRE_MESSAGE(error.empty(), error);
        CHECK(Snapshot(root, true) == new_build);
        state = ReadState(ReadFile(root / "update" / "state.toml"));
        REQUIRE(state);
        CHECK(state->current == "bbbbbbb");
        CHECK(state->previous == "aaaaaaa");
        CHECK(ReadFile(root / "update" / "previous" / "README.txt") ==
              "band3 aaaaaaa: Rock Band 3, recompiled for PC.\n");
    }
}

TEST_CASE("update apply: going back that fails or is cut off at any move is undone") {
    for (const bool replace : kReplaceModes) {
        CAPTURE(replace);
        size_t moves = 0, exe_in = SIZE_MAX;
        {
            TempRoot t;
            REQUIRE(Swap(t.path, Prepare(t.path), NewState(), Opts(Rename, replace)).empty());
            TestMover mover;
            REQUIRE(GoBack(t.path, "2026-11-18", Opts(mover.Get(), replace)).empty());
            moves = mover.calls.size();
            for (size_t i = 0; i < moves; i++) {
                if (mover.calls[i].second == PathIn(t.path, Exe())) exe_in = i;
            }
        }
        REQUIRE(exe_in != SIZE_MAX);
        TempRoot model;
        REQUIRE(Swap(model.path, Prepare(model.path), NewState(), Opts(Rename, replace)).empty());
        REQUIRE(CleanUpAfterStart(model.path).empty());
        for (size_t n = 0; n < moves; n++) {
            CAPTURE(n);
            {
                TempRoot t(model.path);
                const auto before = Snapshot(t.path);
                TestMover mover;
                mover.fail = {n};
                CHECK_FALSE(GoBack(t.path, "2026-11-18", Opts(mover.Get(), replace)).empty());
                CHECK(Snapshot(t.path) == before);
            }
            for (const bool after_rename : {false, true}) {
                CAPTURE(after_rename);
                TempRoot t(model.path);
                const auto before = Snapshot(t.path);
                TestMover mover;
                mover.crash_at = n;
                mover.crash_after_rename = after_rename;
                CHECK_THROWS_AS(GoBack(t.path, "2026-11-18", Opts(mover.Get(), replace)), TestMover::Crash);
                if (replace) CHECK(Exists(t.path, Exe()));
                const Recovery r = RecoverIfInterrupted(t.path, Opts(Rename, replace));
                CHECK(r.recovered);
                CHECK_MESSAGE(r.error.empty(), r.error);
                CHECK(r.restart_needed == (after_rename ? n >= exe_in : n > exe_in));
                CHECK(r.commit == "bbbbbbb");
                const auto after = Snapshot(t.path);
                CHECK_MESSAGE(after == before, "before:\n" << Describe(before) << "after:\n" << Describe(after));
            }
        }
    }
}

TEST_CASE("update apply: a swap.toml that can't be read is an error and stays") {
    TempRoot t;
    WriteFile(t.path, "update/swap.toml", "[[move]]\nfrom = \"../outside\"\nto = \"x\"\n");
    const Recovery r = RecoverIfInterrupted(t.path, Opts(Rename));
    CHECK_FALSE(r.error.empty());
    CHECK(Exists(t.path, "update/swap.toml"));
    CHECK_FALSE(RecoverIfInterrupted(TempRoot().path, Opts(Rename)).recovered);
}

TEST_CASE("update apply: cleaning up after the start keeps previous/ and state.toml") {
    TempRoot t;
    const fs::path& root = t.path;
    REQUIRE(Swap(root, Prepare(root), NewState(), Opts(Rename)).empty());
    WriteFile(root, "update/download.zip", "zip");
    WriteFile(root, "update/download.zip.part", "part");
    WriteFile(root, "update/.probe", "");
    WriteFile(root, "update/new/left.txt", "left behind");

    // not while a swap's journal is there
    WriteFile(root, "update/swap.toml", "");
    CHECK(CleanUpAfterStart(root).empty());
    CHECK(Exists(root, "update/download.zip"));
    fs::remove(root / "update" / "swap.toml");

    CHECK(CleanUpAfterStart(root).empty());
    CHECK_FALSE(Exists(root, "update/new"));
    CHECK_FALSE(Exists(root, "update/download.zip"));
    CHECK_FALSE(Exists(root, "update/download.zip.part"));
    CHECK_FALSE(Exists(root, "update/.probe"));
    CHECK(Exists(root, "update/previous/README.txt"));
    CHECK(Exists(root, "update/state.toml"));
    // and with nothing to delete
    CHECK(CleanUpAfterStart(root).empty());
    CHECK(CleanUpAfterStart(TempRoot().path).empty());
}

TEST_CASE("update apply: a download is kept only when its size and SHA-256 match") {
    TempRoot t;
    const std::string data = "a nightly's zip, or so it says";
    const Asset asset{.name = "x.zip", .url = "https://github.com/x", .sha256 = band3::net::Sha256Hex(data),
                      .size = static_cast<int64_t>(data.size())};
    CHECK(Sha256OfFile(t.path / "missing").empty());

    WriteFile(t.path, "update/download.zip.part", data);
    CHECK(Sha256OfFile(t.path / "update" / "download.zip.part") == asset.sha256);
    CHECK(FinishDownload(t.path, asset).empty());
    CHECK(ReadFile(t.path / "update" / "download.zip") == data);
    CHECK_FALSE(Exists(t.path, "update/download.zip.part"));

    // a stale download.zip is replaced
    WriteFile(t.path, "update/download.zip.part", data);
    CHECK(FinishDownload(t.path, asset).empty());

    fs::remove(t.path / "update" / "download.zip");
    WriteFile(t.path, "update/download.zip.part", "a nightly's zip, or so it sayz");
    CHECK_FALSE(FinishDownload(t.path, asset).empty());
    CHECK_FALSE(Exists(t.path, "update/download.zip.part"));
    CHECK_FALSE(Exists(t.path, "update/download.zip"));

    WriteFile(t.path, "update/download.zip.part", data + "!");
    CHECK_FALSE(FinishDownload(t.path, asset).empty());
    CHECK_FALSE(Exists(t.path, "update/download.zip.part"));

    CHECK_FALSE(FinishDownload(t.path, asset).empty());  // nothing downloaded
}

TEST_CASE("update apply: Retrying tries again while the mover fails") {
    int calls = 0;
    const Mover twice = [&](const fs::path&, const fs::path&) {
        return ++calls <= 2 ? std::make_error_code(std::errc::permission_denied) : std::error_code{};
    };
    CHECK_FALSE(Retrying(twice, std::chrono::milliseconds(2000))("a", "b"));
    CHECK(calls == 3);

    calls = 0;
    const Mover never = [&](const fs::path&, const fs::path&) {
        ++calls;
        return std::make_error_code(std::errc::permission_denied);
    };
    const auto start = std::chrono::steady_clock::now();
    CHECK(Retrying(never, std::chrono::milliseconds(100))("a", "b"));
    CHECK(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(100));
    CHECK(calls > 1);
}
