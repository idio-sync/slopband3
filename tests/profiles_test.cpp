// Checks the profile list and the pads (src/Content/profiles.cpp): names,
// XUIDs, reading and writing profiles.toml, making it from the folders on
// disk, and signing profiles in and out.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "src/Content/profiles.h"

namespace fs = std::filesystem;
using namespace band3::profiles;

namespace {

struct TempRoot {
    fs::path path;
    explicit TempRoot(const char* name) {
        path = fs::temp_directory_path() / name;
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempRoot() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

Store TwoProfiles() {
    Store s;
    s.profiles = {{kSdkXuid, "Jake"}, {0xE000000000000002ull, "Sam"}};
    return s;
}

struct Notices {
    std::vector<std::pair<uint32_t, uint32_t>> seen;
    Manager::Notifier Notifier() {
        return [this](uint32_t id, uint32_t data) { seen.emplace_back(id, data); };
    }
};

}  // namespace

TEST_CASE("profiles: XUIDs as text") {
    CHECK(XuidText(kSdkXuid) == "B13EBABEBABEBABE");
    CHECK(XuidText(0x1234) == "0000000000001234");
    CHECK(ParseXuid("B13EBABEBABEBABE") == kSdkXuid);
    CHECK(ParseXuid("b13ebabebabebabe") == kSdkXuid);
    CHECK_FALSE(ParseXuid("B13EBABEBABEBAB").has_value());
    CHECK_FALSE(ParseXuid("XYZEBABEBABEBABE").has_value());
    CHECK_FALSE(ParseXuid("").has_value());
}

TEST_CASE("profiles: names") {
    const Store s = TwoProfiles();
    CHECK(CheckName("Alex", s) == "");
    CHECK(CheckName("Player 3", s) == "");
    CHECK(CheckName("abcdefghijklmno", s) == "");
    CHECK_FALSE(CheckName("", s).empty());
    CHECK_FALSE(CheckName("abcdefghijklmnop", s).empty());
    CHECK_FALSE(CheckName("Sam!", s).empty());
    CHECK_FALSE(CheckName(" Sam2", s).empty());
    CHECK_FALSE(CheckName("Sam2 ", s).empty());
    CHECK_FALSE(CheckName("sam", s).empty());
    // a profile keeping its own name, in another case
    CHECK(CheckName("sam", s, 0xE000000000000002ull) == "");
}

TEST_CASE("profiles: new XUIDs skip taken ones and guest bits") {
    const Store s = TwoProfiles();
    std::vector<uint64_t> numbers{kSdkXuid, 0x00C0000000000001ull, 0, ~0ull, 0x1234};
    size_t next = 0;
    const uint64_t xuid = NewXuid(s, [&] { return numbers[next++]; });
    CHECK(xuid == 0x1234);
    CHECK(next == 5);
}

TEST_CASE("profiles: the list made when there's none") {
    TempRoot root("band3_profiles_new");
    fs::create_directories(root.path / "E000000000000001" / "45410914" / "00000001");
    // not a profile folder: no Rock Band 3 content, or not a XUID
    fs::create_directories(root.path / "E000000000000005" / "4541080F");
    fs::create_directories(root.path / "save_backups" / "45410914");
    const LoadResult r = LoadStore(root.path, "Jake", "2026-11-16_120000");
    CHECK(r.created);
    CHECK_FALSE(r.rebuilt);
    REQUIRE(r.store.profiles.size() == 2);
    CHECK(r.store.profiles[0] == Profile{kSdkXuid, "Jake"});
    CHECK(r.store.profiles[1] == Profile{0xE000000000000001ull, "Profile 2"});
    CHECK(r.store.last_used == kSdkXuid);
}

TEST_CASE("profiles: no old name is User") {
    TempRoot root("band3_profiles_user");
    const LoadResult r = LoadStore(root.path, "", "2026-11-16_120000");
    REQUIRE(r.store.profiles.size() == 1);
    CHECK(r.store.profiles[0].name == "User");
    // an old name that can't be one
    TempRoot root2("band3_profiles_badname");
    CHECK(LoadStore(root2.path, "J@ke!", "x").store.profiles[0].name == "User");
}

TEST_CASE("profiles: saved and read back") {
    TempRoot root("band3_profiles_save");
    Store s = TwoProfiles();
    s.last_used = 0xE000000000000002ull;
    REQUIRE(SaveStore(root.path, s) == "");
    CHECK_FALSE(fs::exists(root.path / "profiles.toml.tmp"));
    const LoadResult r = LoadStore(root.path, "ignored", "x");
    CHECK_FALSE(r.created);
    CHECK_FALSE(r.rebuilt);
    CHECK(r.store.profiles == s.profiles);
    CHECK(r.store.last_used == s.last_used);
}

TEST_CASE("profiles: a list that can't be read is kept aside and made again") {
    TempRoot root("band3_profiles_broken");
    WriteText(root.path / "profiles.toml", "this is [[not toml");
    fs::create_directories(root.path / "E000000000000003" / "45410914");
    const LoadResult r = LoadStore(root.path, "Jake", "2026-11-16_120000");
    CHECK(r.rebuilt);
    CHECK_FALSE(r.problem.empty());
    CHECK(fs::exists(r.broken));
    CHECK(ReadText(r.broken) == "this is [[not toml");
    REQUIRE(r.store.profiles.size() == 2);
    CHECK(r.store.profiles[0].xuid == kSdkXuid);
    CHECK(r.store.profiles[1].xuid == 0xE000000000000003ull);
}

TEST_CASE("profiles: wrong entries are dropped or renamed, and the SDK's is always there") {
    Store s;
    const std::string toml =
        "last_used = \"E000000000000009\"\n"
        "[[profile]]\nxuid = \"E000000000000002\"\nname = \"Sam\"\n"
        "[[profile]]\nxuid = \"nope\"\nname = \"Bad\"\n"
        "[[profile]]\nxuid = \"E000000000000002\"\nname = \"Twice\"\n"
        "[[profile]]\nxuid = \"E000000000000004\"\nname = \"sam\"\n"
        "[[profile]]\nxuid = \"00C0000000000004\"\nname = \"Guest\"\n";
    REQUIRE(ParseStore(toml, s) == "");
    REQUIRE(s.profiles.size() == 3);
    CHECK(s.profiles[0].xuid == kSdkXuid);
    CHECK(s.profiles[1] == Profile{0xE000000000000002ull, "Sam"});
    // a name taken already gets one of its own
    CHECK(s.profiles[2].xuid == 0xE000000000000004ull);
    CHECK(s.profiles[2].name == "Profile 3");
    // a last_used no profile has
    CHECK(s.last_used == kSdkXuid);
}

TEST_CASE("profiles: pads") {
    TempRoot root("band3_profiles_pads");
    Store s = TwoProfiles();
    s.last_used = 0xE000000000000002ull;
    REQUIRE(SaveStore(root.path, s) == "");
    Manager m;
    Notices notices;
    m.SetNotifier(notices.Notifier());
    m.Open(root.path, "", "x", true);
    // pad 0 starts with the profile used last
    REQUIRE(m.OnPad(0).has_value());
    CHECK(m.OnPad(0)->name == "Sam");
    CHECK(m.StartupName() == "Sam");
    CHECK_FALSE(m.OnPad(1).has_value());
    CHECK(m.SignedInMask() == 0b1);
    CHECK(m.AnyFree());
    CHECK(notices.seen.empty());

    CHECK(m.SignIn(1, kSdkXuid) == "");
    CHECK(m.OnPad(1)->name == "Jake");
    CHECK(m.PadOf(kSdkXuid) == 1);
    CHECK(m.SignedInMask() == 0b11);
    REQUIRE(notices.seen.size() == 1);
    CHECK(notices.seen[0] == std::pair<uint32_t, uint32_t>{kXnSysSigninChanged, 0b11});
    CHECK_FALSE(m.AnyFree());

    // on one pad at most
    CHECK_FALSE(m.SignIn(2, kSdkXuid).empty());
    CHECK_FALSE(m.SignIn(5, kSdkXuid).empty());
    CHECK_FALSE(m.SignIn(2, 0x99).empty());
    // signed in already where it is: nothing to tell
    CHECK(m.SignIn(1, kSdkXuid) == "");
    CHECK(notices.seen.size() == 1);

    // one that's signed in can't go
    CHECK_FALSE(m.Delete(0xE000000000000002ull, "x").empty());
    CHECK(m.SignOut(1) == "");
    CHECK(m.SignedInMask() == 0b1);
    CHECK(notices.seen.back() == std::pair<uint32_t, uint32_t>{kXnSysSigninChanged, 0b1});
    CHECK(m.AnyFree());

    // pad 0's new profile is the one used last, saved
    CHECK(m.SignIn(0, kSdkXuid) == "");
    CHECK(LoadStore(root.path, "", "x").store.last_used == kSdkXuid);
    // the startup name stays the session's
    CHECK(m.StartupName() == "Sam");
}

TEST_CASE("profiles: a profile moves from one pad to another") {
    TempRoot root("band3_profiles_move");
    REQUIRE(SaveStore(root.path, TwoProfiles()) == "");
    Manager m;
    Notices notices;
    m.SetNotifier(notices.Notifier());
    m.Open(root.path, "", "x", true);
    REQUIRE(m.SignIn(2, 0xE000000000000002ull) == "");
    notices.seen.clear();

    // from pad 2 to pad 1: signed out there, in here, the game told once
    CHECK(m.Move(1, 0xE000000000000002ull) == "");
    CHECK(m.PadOf(0xE000000000000002ull) == 1);
    CHECK_FALSE(m.OnPad(2).has_value());
    CHECK(m.SignedInMask() == 0b11);
    REQUIRE(notices.seen.size() == 1);
    CHECK(notices.seen[0] == std::pair<uint32_t, uint32_t>{kXnSysSigninChanged, 0b11});

    // where it is already: nothing to tell
    CHECK(m.Move(1, 0xE000000000000002ull) == "");
    CHECK(notices.seen.size() == 1);
    // a free one moves as a sign-in does
    REQUIRE(m.SignOut(0) == "");
    CHECK(m.Move(3, kSdkXuid) == "");
    CHECK(m.PadOf(kSdkXuid) == 3);
    // to pad 0: the one used last, saved
    CHECK(m.Move(0, 0xE000000000000002ull) == "");
    CHECK(LoadStore(root.path, "", "x").store.last_used == 0xE000000000000002ull);
    CHECK_FALSE(m.Move(4, kSdkXuid).empty());
    CHECK_FALSE(m.Move(1, 0x99).empty());
}

TEST_CASE("profiles: not started, nothing's signed in or told") {
    TempRoot root("band3_profiles_launcher");
    Manager m;
    Notices notices;
    m.SetNotifier(notices.Notifier());
    m.Open(root.path, "Jake", "x", false);
    CHECK(m.IsOpen());
    CHECK_FALSE(m.OnPad(0).has_value());
    CHECK(m.Create("Sam") == "");
    CHECK(m.Snapshot().profiles.size() == 2);
    CHECK(notices.seen.empty());
    // made on disk at once
    CHECK(fs::exists(root.path / "profiles.toml"));
}

TEST_CASE("profiles: create, rename, delete") {
    TempRoot root("band3_profiles_edit");
    Manager m;
    uint64_t numbers = 0xE000000000000010ull;
    m.SetRandom([&] { return numbers++; });
    m.Open(root.path, "Jake", "x", true);
    uint64_t sam = 0;
    CHECK(m.Create("Sam", &sam) == "");
    CHECK(sam == 0xE000000000000010ull);
    CHECK_FALSE(m.Create("sam").empty());
    CHECK_FALSE(m.Create("").empty());
    CHECK(m.Rename(sam, "Samantha") == "");
    CHECK(Find(m.Snapshot(), sam)->name == "Samantha");
    CHECK_FALSE(m.Rename(sam, "Jake").empty());
    CHECK_FALSE(m.Rename(0x77, "Nobody").empty());
    // the SDK's profile always stays
    CHECK_FALSE(m.Delete(kSdkXuid, "x").empty());

    // deleting keeps the folder in the backups
    fs::create_directories(root.path / XuidText(sam) / "45410914" / "00000001" / "band3");
    WriteText(root.path / XuidText(sam) / "45410914" / "00000001" / "band3" / "save.dat", "save");
    CHECK(m.Delete(sam, "2026-11-16_120000") == "");
    CHECK_FALSE(fs::exists(root.path / XuidText(sam)));
    const fs::path kept = root.path / "save_backups" / ("2026-11-16_120000-" + XuidText(sam));
    CHECK(ReadText(kept / "45410914" / "00000001" / "band3" / "save.dat") == "save");
    CHECK(m.Snapshot().profiles.size() == 1);
    // and on disk
    CHECK(LoadStore(root.path, "", "x").store.profiles.size() == 1);
}

TEST_CASE("profiles: the command line's name is pad 0's for the session") {
    TempRoot root("band3_profiles_override");
    Manager m;
    m.SetPad0NameOverride("host");
    m.Open(root.path, "Jake", "x", true);
    CHECK(m.OnPad(0)->name == "host");
    CHECK(m.StartupName() == "host");
    CHECK(m.Snapshot().profiles[0].name == "Jake");
    CHECK(LoadStore(root.path, "", "x").store.profiles[0].name == "Jake");
}
