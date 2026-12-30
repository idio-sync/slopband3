// Checks band3 added to a Steam library (src/Steam/steam_library.h), in a
// made-up Steam folder: no Steam and no network.

#include <doctest/doctest.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
#include "src/Steam/artwork.h"
#include "src/Steam/shortcuts.h"
#include "src/Steam/steam_library.h"

using namespace band3::steam;
namespace fs = std::filesystem;

namespace {

void Write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}
std::string Read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

#ifdef _WIN32
constexpr const char* kExe = "band3.exe";
#else
constexpr const char* kExe = "band3";
#endif

// a Steam with one account, another game in its list, and a band3
struct FakeSteam {
    fs::path root = fs::temp_directory_path() / "band3_steam_library_test";
    fs::path scratch = root / "scratch";
    Library library{.config = root / "steam/userdata/7/config",
                    .account = "Player",
                    .executable = root / "band 3" / kExe};
    std::string others;

    // what the stand-ins for the system are told, and what they answer
    bool running = true, closes = true, starts = true;
    std::vector<std::string> log;
    std::string download_error;
    // a change Steam makes to its list as it closes
    std::string written_at_close;

    FakeSteam() {
        fs::remove_all(root);
        Write(library.executable, "exe");
        std::string why;
        others = AddShortcut(*ParseShortcuts("", why), {.name = "Rock Band 3", .exe = "C:\\emu\\rpcs3.exe"});
        Write(library.List(), others);
    }
    ~FakeSteam() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    AddJob::System System() {
        return {.download =
                    [this](const band3::update::Asset& asset, const fs::path& file, const auto& progress, const auto*) {
                        log.push_back("download " + asset.name);
                        if (!download_error.empty()) return download_error;
                        if (!progress(asset.size, asset.size)) return std::string("cancelled");
                        Write(file, asset.name);
                        return std::string();
                    },
                .steam_running = [this] { return running; },
                .close_steam =
                    [this] {
                        log.push_back("close");
                        if (closes) running = false;
                        if (closes && !written_at_close.empty()) Write(library.List(), written_at_close);
                        return true;
                    },
                .start_steam =
                    [this] {
                        log.push_back("start");
                        running = starts;
                        return starts;
                    },
                .patience = std::chrono::milliseconds(20)};
    }
    AddJob::Result Run() {
        AddJob job(library, System(), scratch);
        for (int i = 0; i < 2000 && !job.Done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        REQUIRE(job.Done());
        return job.Outcome();
    }
    ShortcutList List() const {
        std::string why;
        auto list = ParseShortcuts(Read(library.List()), why);
        REQUIRE_MESSAGE(list, why);
        return *list;
    }
    size_t Pictures() const {
        size_t n = 0;
        std::error_code ec;
        for (auto it = fs::directory_iterator(library.Grid(), ec); it != fs::directory_iterator(); it.increment(ec)) n++;
        return n;
    }
};

std::string Utf8(const fs::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

}  // namespace

TEST_CASE("steam library: added with its artwork, the other games and a backup kept") {
    FakeSteam steam;
    CHECK(LookAt(steam.library).shelf == Shelf::kNotAdded);
    const auto result = steam.Run();
    CHECK(result.error == "");
    CHECK_FALSE(result.art_missing);
    CHECK_FALSE(result.start_steam_by_hand);
    // Steam is closed only once everything's downloaded, and started again
    CHECK(steam.log == std::vector<std::string>{"download icon.ico", "download cover.png", "download banner.png",
                                                "download logo.png", "download hero.png", "close", "start"});

    const ShortcutList list = steam.List();
    REQUIRE(list.shortcuts.size() == 2);
    CHECK(list.bytes.starts_with(steam.others.substr(0, steam.others.size() - 2)));
    const Shortcut& mine = list.shortcuts[1];
    CHECK(mine.name == "Rock Band 3");
    CHECK(ShortcutPath(mine.exe) == Utf8(steam.library.executable));
    const std::string id = std::to_string(*mine.appid);
    CHECK(Read(steam.library.Grid() / (id + "p.png")) == "cover.png");
    CHECK(Read(steam.library.Grid() / (id + ".png")) == "banner.png");
    CHECK(Read(steam.library.Grid() / (id + "_hero.png")) == "hero.png");
    CHECK(Read(steam.library.Grid() / (id + "_logo.png")) == "logo.png");
    CHECK(mine.icon == Utf8(steam.library.Grid() / (id + "_icon.ico")));

    CHECK(Read(steam.library.config / "shortcuts.vdf.band3-backup") == steam.others);
    CHECK_FALSE(fs::exists(steam.library.config / "shortcuts.vdf.band3-new"));
    CHECK_FALSE(fs::exists(steam.scratch));

    const Standing now = LookAt(steam.library);
    CHECK(now.shelf == Shelf::kAdded);
    CHECK_FALSE(now.art_missing);
    // again changes nothing
    const std::string bytes = Read(steam.library.List());
    CHECK(steam.Run().error == "");
    CHECK(Read(steam.library.List()) == bytes);
}

TEST_CASE("steam library: with no list yet, one is made; a Steam that's closed stays closed") {
    FakeSteam steam;
    steam.running = false;
    fs::remove_all(steam.library.config);
    CHECK(LookAt(steam.library).shelf == Shelf::kNotAdded);
    CHECK(steam.Run().error == "");
    CHECK(steam.List().shortcuts.size() == 1);
    CHECK(std::ranges::find(steam.log, "close") == steam.log.end());
    CHECK(std::ranges::find(steam.log, "start") == steam.log.end());
}

TEST_CASE("steam library: what Steam writes as it closes is kept") {
    FakeSteam steam;
    std::string why;
    steam.written_at_close = AddShortcut(*ParseShortcuts(steam.others, why), {.name = "New", .exe = "C:\\new.exe"});
    CHECK(steam.Run().error == "");
    const ShortcutList list = steam.List();
    REQUIRE(list.shortcuts.size() == 3);
    CHECK(list.shortcuts[1].name == "New");
}

TEST_CASE("steam library: a Steam that doesn't close is left alone") {
    FakeSteam steam;
    steam.closes = false;
    const auto result = steam.Run();
    CHECK(result.error == "Steam didn't close");
    CHECK(Read(steam.library.List()) == steam.others);
    CHECK(steam.Pictures() == 0);
}

TEST_CASE("steam library: a damaged list isn't touched, and Steam starts again") {
    FakeSteam steam;
    const std::string damaged = steam.others + "\r\n";
    Write(steam.library.List(), damaged);
    CHECK(LookAt(steam.library).shelf == Shelf::kUnreadable);
    CHECK_FALSE(steam.Run().error.empty());
    CHECK(Read(steam.library.List()) == damaged);
    CHECK(steam.Pictures() == 0);
    CHECK(steam.log.back() == "start");
}

TEST_CASE("steam library: without the artwork it's still added, and can be had later") {
    FakeSteam steam;
    steam.download_error = "no network";
    auto result = steam.Run();
    CHECK(result.error == "");
    CHECK(result.art_missing);
    // it gives up on a site it can't reach
    CHECK(steam.log == std::vector<std::string>{"download icon.ico", "download cover.png", "close", "start"});
    REQUIRE(steam.List().shortcuts.size() == 2);
    CHECK(steam.List().shortcuts[1].icon == Utf8(steam.library.executable));
    CHECK(LookAt(steam.library).art_missing);

    // the player's own cover stays, and so does the entry but for its icon
    const uint32_t id = *steam.List().shortcuts[1].appid;
    Write(steam.library.Grid() / (std::to_string(id) + "p.jpg"), "theirs");
    steam.download_error.clear();
    result = steam.Run();
    CHECK(result.error == "");
    CHECK_FALSE(result.art_missing);
    CHECK_FALSE(fs::exists(steam.library.Grid() / (std::to_string(id) + "p.png")));
    CHECK(Read(steam.library.Grid() / (std::to_string(id) + "p.jpg")) == "theirs");
    REQUIRE(steam.List().shortcuts.size() == 2);
    CHECK(steam.List().shortcuts[1].icon.ends_with("_icon.ico"));
}

TEST_CASE("steam library: a band3 that moved has its entry pointed at it, with the same id") {
    FakeSteam steam;
    CHECK(steam.Run().error == "");
    const uint32_t id = *steam.List().shortcuts[1].appid;
    const fs::path old = steam.library.executable;
    steam.library.executable = steam.root / "new place" / kExe;
    Write(steam.library.executable, "exe");
    // both there: it's another band3's
    CHECK(LookAt(steam.library).shelf == Shelf::kNotAdded);
    fs::remove(old);
    const Standing standing = LookAt(steam.library);
    CHECK(standing.shelf == Shelf::kMoved);
    CHECK(standing.old_path == Utf8(old));

    CHECK(steam.Run().error == "");
    const ShortcutList list = steam.List();
    REQUIRE(list.shortcuts.size() == 2);
    CHECK(list.shortcuts[1].appid == id);
    CHECK(ShortcutPath(list.shortcuts[1].exe) == Utf8(steam.library.executable));
    CHECK(list.shortcuts[1].icon.ends_with("_icon.ico"));
    CHECK(LookAt(steam.library).shelf == Shelf::kAdded);
}

TEST_CASE("steam library: a list that can't be written leaves no artwork behind") {
    FakeSteam steam;
    // its backup's place is taken by a folder
    fs::create_directories(steam.library.config / "shortcuts.vdf.band3-backup/in the way");
    const auto result = steam.Run();
    CHECK_FALSE(result.error.empty());
    CHECK(Read(steam.library.List()) == steam.others);
    CHECK_FALSE(fs::exists(steam.library.config / "shortcuts.vdf.band3-new"));
    CHECK(steam.Pictures() == 0);
    CHECK(steam.log.back() == "start");
}

TEST_CASE("steam library: cancelled while it downloads, nothing changes") {
    FakeSteam steam;
    std::atomic<bool> downloading{false};
    AddJob::System system = steam.System();
    system.download = [&](const auto&, const fs::path&, const auto& progress, const std::atomic<bool>*) {
        downloading = true;
        while (progress(1, 2)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return std::string("the download was cancelled");
    };
    AddJob job(steam.library, system, steam.scratch);
    while (!downloading) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(job.At() == AddJob::Stage::kDownloading);
    job.Cancel();
    for (int i = 0; i < 2000 && !job.Done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(job.Done());
    CHECK(job.Outcome().cancelled);
    CHECK(steam.log.empty());
    CHECK(Read(steam.library.List()) == steam.others);
}

TEST_CASE("steam library: Steam not starting again is said") {
    FakeSteam steam;
    steam.starts = false;
    const auto result = steam.Run();
    CHECK(result.error == "");
    CHECK(result.start_steam_by_hand);
}

TEST_CASE("steam library: the accounts that have signed in") {
    const auto logins = ParseLogins(
        "\"users\"\n{\n"
        "\t\"76561197960265735\"\n\t{\n\t\t\"AccountName\"\t\t\"a\"\n\t\t\"PersonaName\"\t\t\"Say \\\"hi\\\" {\"\n"
        "\t\t\"timestamp\"\t\t\"100\"\n\t}\n"
        "\t\"76561197960265736\"\n\t{\n\t\t\"PersonaName\"\t\t\"Two\"\n\t\t\"MostRecent\"\t\t\"1\"\n"
        "\t\t\"Timestamp\"\t\t\"50\"\n\t}\n}\n");
    REQUIRE(logins.size() == 2);
    CHECK(logins[0].id == 7);
    CHECK(logins[0].name == "Say \"hi\" {");
    CHECK(logins[0].time == 100);
    CHECK(logins[1].id == 8);
    CHECK(logins[1].most_recent);
    CHECK(ParseLogins("").empty());
    CHECK(ParseLogins("\"users\" { \"x\" { \"PersonaName").empty());
}

TEST_CASE("steam library: the account signed in, or the last that was") {
    const std::vector<Login> logins{{.id = 7, .name = "a", .time = 100}, {.id = 8, .name = "b", .time = 50}};
    const auto all = [](uint32_t) { return true; };
    CHECK(PickLogin(logins, 8, all)->id == 8);
    CHECK(PickLogin(logins, 0, all)->id == 7);
    CHECK(PickLogin(logins, 9, all)->id == 9);  // signed in, and not listed yet
    CHECK(PickLogin(logins, 0, [](uint32_t id) { return id == 8; })->id == 8);
    CHECK_FALSE(PickLogin(logins, 7, [](uint32_t) { return false; }));
    std::vector<Login> marked = logins;
    marked[1].most_recent = true;
    CHECK(PickLogin(marked, 0, all)->id == 8);
}

TEST_CASE("steam library: every piece of the set can be checked") {
    CHECK(ArtSet().size() == 5);
    for (const ArtPiece& piece : ArtSet()) {
        CAPTURE(piece.what);
        CHECK(piece.asset.url.starts_with("https://cdn2.steamgriddb.com/"));
        CHECK(piece.asset.sha256.size() == 64);
        CHECK(piece.asset.size > 0);
        CHECK(fs::path(piece.asset.url).extension() == fs::path(piece.asset.name).extension());
    }
}
