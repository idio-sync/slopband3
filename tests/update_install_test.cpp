// Checks the pure part of installing a nightly in place
// (src/Net/update_install.cpp): picking the zip, which entries may be
// unpacked, planning the swap, and update/'s state and journal files.

#include <doctest/doctest.h>
#include <cctype>
#include <functional>
#include <ostream>
#include <set>
#include <string>
#include <vector>
#include "src/Net/update_install.h"
#include "src/Net/update_release.h"

using namespace band3::update;

namespace {

constexpr std::string_view kDigest = "a6c70adfab329706c941c0eaeca43aaa83090081081a397242a70849e0689cb5";

std::string AssetJson(std::string_view name, std::string_view digest,
                      std::string_view url_host = "https://github.com/owner/band3/releases/download/") {
    std::string out = R"({"name": ")" + std::string(name) + R"(", "size": 35651584, "browser_download_url": ")" +
                      std::string(url_host) + "nightly-20261117-abc1234/" + std::string(name) + R"(")";
    if (!digest.empty()) out += R"(, "digest": ")" + std::string(digest) + R"(")";
    return out + "}";
}

// GitHub's releases/latest reply with `assets`, cut down to what's read
std::string Reply(const std::vector<std::string>& assets, std::string_view tag = "nightly-20261117-abc1234") {
    std::string out = R"({"tag_name": ")" + std::string(tag) +
                      R"(", "draft": false, "html_url": "https://github.com/owner/band3/releases/tag/)" +
                      std::string(tag) + R"(", "assets": [)";
    for (size_t i = 0; i < assets.size(); i++) out += (i ? ", " : "") + assets[i];
    return out + "]}";
}

constexpr std::string_view kWin = "slopband3-abc1234-win-amd64-release.zip";
constexpr std::string_view kLinux = "slopband3-abc1234-linux-amd64-release.zip";

std::function<bool(const std::string&)> In(std::set<std::string> files) {
    return [files = std::move(files)](const std::string& f) { return files.contains(f); };
}

}

TEST_CASE("the zip for this build is picked with its SHA-256") {
    const std::string reply = Reply({AssetJson(kLinux, "sha256:" + std::string(64, '0')),
                                     AssetJson(kWin, "sha256:" + std::string(kDigest))});
    const auto win = PickAsset(reply, "win-amd64-release");
    REQUIRE(win);
    CHECK(win->name == kWin);
    CHECK(win->url == "https://github.com/owner/band3/releases/download/nightly-20261117-abc1234/" + std::string(kWin));
    CHECK(win->sha256 == kDigest);
    CHECK(win->size == 35651584);
    const auto on_linux = PickAsset(reply, "linux-amd64-release");
    REQUIRE(on_linux);
    CHECK(on_linux->name == kLinux);
    CHECK(on_linux->sha256 == std::string(64, '0'));

    // uppercase hex is read as lowercase
    std::string upper(kDigest);
    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    const auto shouted = PickAsset(Reply({AssetJson(kWin, "sha256:" + upper)}), "win-amd64-release");
    REQUIRE(shouted);
    CHECK(shouted->sha256 == kDigest);
}

TEST_CASE("no zip is picked without a SHA-256 to check it against") {
    const auto pick = [](std::string_view digest) {
        return PickAsset(Reply({AssetJson(kWin, digest)}), "win-amd64-release");
    };
    CHECK_FALSE(pick(""));
    CHECK_FALSE(pick("sha1:" + std::string(40, 'a')));
    CHECK_FALSE(pick("sha512:" + std::string(128, 'a')));
    CHECK_FALSE(pick("sha256:" + std::string(63, 'a')));
    CHECK_FALSE(pick("sha256:" + std::string(65, 'a')));
    CHECK_FALSE(pick("sha256:" + std::string(63, 'a') + "g"));
    CHECK_FALSE(pick(kDigest));
    // only the other platform's zip
    CHECK_FALSE(PickAsset(Reply({AssetJson(kLinux, "sha256:" + std::string(kDigest))}), "win-amd64-release"));
    // another commit's zip
    CHECK_FALSE(PickAsset(Reply({AssetJson("slopband3-0000000-win-amd64-release.zip",
                                           "sha256:" + std::string(kDigest))}),
                          "win-amd64-release"));
    // downloaded from anywhere but GitHub
    CHECK_FALSE(PickAsset(Reply({AssetJson(kWin, "sha256:" + std::string(kDigest), "https://example.com/")}),
                          "win-amd64-release"));
    CHECK_FALSE(PickAsset(Reply({AssetJson(kWin, "sha256:" + std::string(kDigest), "http://github.com/")}),
                          "win-amd64-release"));
    // not a nightly
    CHECK_FALSE(PickAsset(Reply({AssetJson(kWin, "sha256:" + std::string(kDigest))}, "v1.0"), "win-amd64-release"));
    CHECK_FALSE(PickAsset("not json", "win-amd64-release"));
}

TEST_CASE("the latest release carries its zip, when it has a digest") {
    const auto with = ParseLatest(Reply({AssetJson(kWin, "sha256:" + std::string(kDigest))}), "win-amd64-release");
    REQUIRE(with);
    REQUIRE(with->asset);
    CHECK(with->asset->sha256 == kDigest);
    // still offered, as a page to open, without one
    const auto without = ParseLatest(Reply({AssetJson(kWin, "")}), "win-amd64-release");
    REQUIRE(without);
    CHECK_FALSE(without->asset);
}

TEST_CASE("only entries inside band3/ are unpacked") {
    CHECK(SafeEntry("band3/band3.exe") == "band3.exe");
    CHECK(SafeEntry("band3/licenses/SDL3.txt") == "licenses/SDL3.txt");
    CHECK(SafeEntry("band3/libavcodec.so.62") == "libavcodec.so.62");

    CHECK_FALSE(SafeEntry(""));
    CHECK_FALSE(SafeEntry("band3/"));
    CHECK_FALSE(SafeEntry("band3"));
    CHECK_FALSE(SafeEntry("band3.exe"));
    CHECK_FALSE(SafeEntry("other/band3.exe"));
    CHECK_FALSE(SafeEntry("Band3/band3.exe"));
    // directories
    CHECK_FALSE(SafeEntry("band3/licenses/"));
    // climbing out
    CHECK_FALSE(SafeEntry("band3/../band3.exe"));
    CHECK_FALSE(SafeEntry("band3/licenses/../../x"));
    CHECK_FALSE(SafeEntry("band3/.."));
    CHECK_FALSE(SafeEntry("../band3/x"));
    CHECK_FALSE(SafeEntry("band3/./x"));
    CHECK_FALSE(SafeEntry("band3//x"));
    // absolute
    CHECK_FALSE(SafeEntry("/band3/x"));
    CHECK_FALSE(SafeEntry("/etc/passwd"));
    CHECK_FALSE(SafeEntry("C:/band3/x"));
    CHECK_FALSE(SafeEntry("band3/C:/x"));
    CHECK_FALSE(SafeEntry("band3/C:x"));
    // a Windows alternate data stream
    CHECK_FALSE(SafeEntry("band3/band3.exe:stream"));
    // backslashes, which are separators on Windows
    CHECK_FALSE(SafeEntry("band3\\band3.exe"));
    CHECK_FALSE(SafeEntry("band3/..\\x"));
    CHECK_FALSE(SafeEntry("band3/a\\b"));
    CHECK_FALSE(SafeEntry(std::string_view("band3/a\0b", 9)));
    CHECK_FALSE(SafeEntry("band3/a\nb"));
}

TEST_CASE("the player's own files and Windows' device names are never unpacked") {
    const std::vector<std::string> refused = {
        // the player's, next to the executable, in any case
        "band3.toml", "band3.toml.bak", "Band3.TOML", "BAND3.toml.old", "band3_config.ini", "Band3_Config.INI",
        "logs/band3.log", "LOGS/x", "logs", "assets/default.xex", "Assets/gen/x.hdr", "update/state.toml",
        "update/previous/band3.exe", "Update/x", "cache/x", "screenshots/x.png", "ScreenShots/x",
        // devices, as any component, with or without an extension
        "con", "CON", "con.txt", "Con.tar.gz", "prn", "aux.dll", "nul", "NUL.txt", "com1", "COM9.log", "lpt1",
        "LPT9.x", "licenses/nul.txt", "licenses/aux/x.txt", "nul /x", "con .txt",
    };
    for (const std::string& path : refused) {
        CAPTURE(path);
        CHECK_FALSE(SafeEntry("band3/" + path));
        CHECK_FALSE(ParseFileList("README.txt\n" + path + "\n"));
    }
    const std::vector<std::string> allowed = {
        // only at the top: inside a build's own folders they're its files
        "licenses/band3.toml", "licenses/logs/x", "licenses/assets/x", "licenses/update/x",
        // not quite the player's
        "band3.tom", "band3_config.ini.txt", "logsx/a", "my-assets/x", "updater.dll",
        // not quite devices
        "console.txt", "com10", "com0", "lpt", "lpt10.txt", "nul_x.dll", "auxiliary.txt", "xcon", "a.con",
    };
    for (const std::string& path : allowed) {
        CAPTURE(path);
        CHECK(SafeEntry("band3/" + path) == path);
        CHECK(ParseFileList("README.txt\n" + path + "\n"));
    }
}

TEST_CASE("files.txt lists the paths, safe ones only") {
    const auto list = ParseFileList("band3.exe\r\nSDL3.dll\n\nlicenses/SDL3.txt\nSDL3.dll\n\n");
    REQUIRE(list);
    CHECK(*list == std::vector<std::string>{"band3.exe", "SDL3.dll", "licenses/SDL3.txt"});
    CHECK(ParseFileList("")->empty());
    CHECK_FALSE(ParseFileList("band3.exe\n../outside\n"));
    CHECK_FALSE(ParseFileList("band3.exe\n/etc/passwd\n"));
    CHECK_FALSE(ParseFileList("licenses\\x\n"));
    CHECK_FALSE(ParseFileList("licenses/\n"));
}

TEST_CASE("an install without files.txt is what package.py zipped then") {
    const std::vector<std::string> windows_folder = {
        "band3.exe", "SDL3.dll", "avcodec-62.dll", "README.txt", "LICENSE.md", "settings-reference.md",
        "licenses/SDL3.txt", "licenses/FFmpeg.txt",
        // the player's: never part of a build
        "band3.toml", "band3.toml.bak", "band3_config.ini", "logs/band3.log", "assets/default.xex",
        "assets/gen/main_xbox.hdr", "update/previous/band3.exe", "notes.txt", "mods/x.dll",
    };
    const auto windows = LegacyFileList(windows_folder, true);
    CHECK(std::set<std::string>(windows.begin(), windows.end()) ==
          std::set<std::string>{"band3.exe", "SDL3.dll", "avcodec-62.dll", "README.txt", "LICENSE.md",
                                "settings-reference.md", "licenses/SDL3.txt", "licenses/FFmpeg.txt"});

    const std::vector<std::string> linux_folder = {
        "band3", "librexruntime.so", "libavcodec.so.62", "libavcodec.so.62.1.100", "README.txt", "LICENSE.md",
        "settings-reference.md", "licenses/SDL3.txt", "band3.toml", "logs/band3.log", "assets/x.so",
        "libnot.sox", "band3.exe",
    };
    const auto on_linux = LegacyFileList(linux_folder, false);
    CHECK(std::set<std::string>(on_linux.begin(), on_linux.end()) ==
          std::set<std::string>{"band3", "librexruntime.so", "libavcodec.so.62", "libavcodec.so.62.1.100",
                                "README.txt", "LICENSE.md", "settings-reference.md", "licenses/SDL3.txt"});
}

TEST_CASE("the swap moves out the old build and whatever the new one replaces") {
    SUBCASE("files added and removed") {
        const auto plan = PlanSwap({"band3.exe", "old.dll", "README.txt"}, {"band3.exe", "new.dll", "README.txt"},
                                   In({"band3.exe", "old.dll", "README.txt", "band3.toml"}));
        CHECK(plan.move_in == std::vector<std::string>{"band3.exe", "new.dll", "README.txt"});
        CHECK(std::set<std::string>(plan.move_out.begin(), plan.move_out.end()) ==
              std::set<std::string>{"band3.exe", "old.dll", "README.txt"});
        CHECK(plan.move_out.size() == 3);
    }
    SUBCASE("a file renamed") {
        const auto plan = PlanSwap({"band3.exe", "licenses/sdl.txt"}, {"band3.exe", "licenses/SDL3.txt"},
                                   In({"band3.exe", "licenses/sdl.txt"}));
        CHECK(std::set<std::string>(plan.move_out.begin(), plan.move_out.end()) ==
              std::set<std::string>{"band3.exe", "licenses/sdl.txt"});
        CHECK(plan.move_in == std::vector<std::string>{"band3.exe", "licenses/SDL3.txt"});
    }
    SUBCASE("a new file that's in the folder already, though the old build didn't have it") {
        const auto plan = PlanSwap({"band3.exe"}, {"band3.exe", "extra.dll"}, In({"band3.exe", "extra.dll"}));
        CHECK(std::set<std::string>(plan.move_out.begin(), plan.move_out.end()) ==
              std::set<std::string>{"band3.exe", "extra.dll"});
    }
    SUBCASE("an old file that's gone already isn't moved") {
        const auto plan = PlanSwap({"band3.exe", "licenses/gone.txt"}, {"band3.exe"}, In({"band3.exe"}));
        CHECK(plan.move_out == std::vector<std::string>{"band3.exe"});
    }
    SUBCASE("no old files.txt") {
        const std::vector<std::string> folder = {"band3.exe", "SDL3.dll", "README.txt", "LICENSE.md",
                                                 "settings-reference.md", "licenses/SDL3.txt", "band3.toml"};
        const auto old_files = LegacyFileList(folder, true);
        const std::set<std::string> present(folder.begin(), folder.end());
        const auto plan = PlanSwap(old_files, {"band3.exe", "SDL3.dll", "README.txt", "LICENSE.md",
                                               "settings-reference.md", "licenses/SDL3.txt", "files.txt"},
                                   In(present));
        CHECK(std::set<std::string>(plan.move_out.begin(), plan.move_out.end()) ==
              std::set<std::string>{"band3.exe", "SDL3.dll", "README.txt", "LICENSE.md", "settings-reference.md",
                                    "licenses/SDL3.txt"});
        CHECK(plan.move_in.size() == 7);
    }
}

TEST_CASE("README.txt's first line names the commit") {
    CHECK(CommitOfReadme("band3 abc1234: Rock Band 3, recompiled for PC.\n\nBefore") == "abc1234");
    CHECK(CommitOfReadme("band3 abc1234: Rock Band 3, recompiled for PC.\r\n") == "abc1234");
    CHECK(CommitOfReadme("band3 abc12345: x") == "abc12345");
    CHECK(CommitOfReadme("band3 abc1234 (with uncommitted changes): Rock Band 3") == "abc1234");
    CHECK(CommitOfReadme("band3 abc1234") == "abc1234");
    CHECK_FALSE(CommitOfReadme("band3 abc123: x"));
    CHECK_FALSE(CommitOfReadme("band3 xyz1234: x"));
    CHECK_FALSE(CommitOfReadme("band3 abc1234x: x"));
    CHECK_FALSE(CommitOfReadme("Rock Band 3\nband3 abc1234: x"));
    CHECK_FALSE(CommitOfReadme(""));
}

TEST_CASE("state.toml round-trips and says whether going back is offered") {
    const State state{.previous = "abc1234", .current = "def5678", .date = "2026-11-17", .complete = true};
    const auto read = ReadState(WriteState(state));
    REQUIRE(read);
    CHECK(read->previous == "abc1234");
    CHECK(read->current == "def5678");
    CHECK(read->date == "2026-11-17");
    CHECK(read->complete);
    CHECK(CanGoBack(read));

    CHECK_FALSE(CanGoBack(std::nullopt));
    CHECK_FALSE(CanGoBack(State{.previous = "abc1234", .current = "def5678", .date = "", .complete = false}));
    CHECK_FALSE(CanGoBack(State{.previous = "", .current = "def5678", .date = "", .complete = true}));
    CHECK_FALSE(CanGoBack(State{.previous = "abc123", .current = "def5678", .date = "", .complete = true}));
    CHECK_FALSE(CanGoBack(State{.previous = "unknown", .current = "def5678", .date = "", .complete = true}));

    CHECK_FALSE(ReadState("not = [toml"));
    const auto partial = ReadState("current = \"def5678\"\n");
    REQUIRE(partial);
    CHECK(partial->current == "def5678");
    CHECK_FALSE(partial->complete);
    CHECK_FALSE(CanGoBack(partial));
    // a value of the wrong type is a missing one
    const auto wrong = ReadState("previous = 1234567\ncomplete = \"yes\"\n");
    REQUIRE(wrong);
    CHECK(wrong->previous.empty());
    CHECK_FALSE(wrong->complete);
}

TEST_CASE("swap.toml lists the moves in order") {
    const std::vector<Move> moves = {
        {"README.txt", "update/previous/README.txt"},
        {"update/new/README.txt", "README.txt"},
        {"licenses/a \"quoted\" name.txt", "update/previous/licenses/a \"quoted\" name.txt"},
        {"band3.exe", "update/previous/band3.exe"},
        {"update/new/band3.exe", "band3.exe"},
    };
    const auto read = ReadJournal(WriteJournal(moves));
    REQUIRE(read);
    REQUIRE(read->size() == moves.size());
    for (size_t i = 0; i < moves.size(); i++) {
        CHECK((*read)[i].from == moves[i].from);
        CHECK((*read)[i].to == moves[i].to);
    }
    const auto none = ReadJournal(WriteJournal({}));
    REQUIRE(none);
    CHECK(none->empty());

    CHECK_FALSE(ReadJournal("not = [toml"));
    CHECK_FALSE(ReadJournal("[[move]]\nfrom = \"a\"\n"));
    CHECK_FALSE(ReadJournal("[[move]]\nfrom = \"a\"\nto = 3\n"));
    CHECK_FALSE(ReadJournal(WriteJournal({{"../outside", "update/previous/x"}})));
    CHECK_FALSE(ReadJournal(WriteJournal({{"band3.exe", "C:/Windows/band3.exe"}})));
    CHECK_FALSE(ReadJournal(WriteJournal({{"band3.exe", "/tmp/band3"}})));
    // update/ is the journal's own, but devices are never named
    CHECK_FALSE(ReadJournal(WriteJournal({{"update/new/con.txt", "con.txt"}})));
    CHECK_FALSE(ReadJournal(WriteJournal({{"update/new/x", "licenses/NUL"}})));
}

TEST_CASE("swap.toml keeps a replacing move's copy of what it replaces") {
    const std::vector<Move> moves = {
        {"README.txt", "update/previous/README.txt"},
        {.from = "update/new/band3", .to = "band3", .keep = "update/previous/band3"},
    };
    const auto read = ReadJournal(WriteJournal(moves));
    REQUIRE(read);
    REQUIRE(read->size() == 2);
    CHECK((*read)[0].keep.empty());
    CHECK((*read)[1].from == "update/new/band3");
    CHECK((*read)[1].to == "band3");
    CHECK((*read)[1].keep == "update/previous/band3");
    CHECK_FALSE(ReadJournal(WriteJournal({{.from = "update/new/band3", .to = "band3", .keep = "../band3"}})));
    CHECK_FALSE(ReadJournal("[[move]]\nfrom = \"a\"\nto = \"b\"\nkeep = 3\n"));
}

TEST_CASE("an older-CPU build never installs the AVX2 one") {
    CHECK(MayInstall("win-amd64-release", false));
    CHECK(MayInstall("linux-amd64-release", false));
    CHECK_FALSE(MayInstall("win-amd64-release", true));
    CHECK_FALSE(MayInstall("linux-amd64-release", true));
    CHECK(MayInstall("win-amd64-v2-release", true));
}
