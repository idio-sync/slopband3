// Checks Steam's shortcuts.vdf read and changed (src/Steam/shortcuts.h).

#include <doctest/doctest.h>
#include <string>
#include "src/Steam/shortcuts.h"

using namespace band3::steam;

namespace {

std::string Z(std::string_view text) { return std::string(text) + '\0'; }
std::string Text(std::string_view key, std::string_view value) { return '\x01' + Z(key) + Z(value); }
std::string Number(std::string_view key, uint32_t v) {
    std::string out = '\x02' + Z(key);
    for (int i = 0; i < 4; i++) out += char(v >> (8 * i) & 0xFF);
    return out;
}
std::string Object(std::string_view key, std::string_view inside) {
    return '\0' + Z(key) + std::string(inside) + '\x08';
}
std::string File(std::string_view entries) { return Object("shortcuts", entries) + '\x08'; }

// one as another program writes it (key names in lower case), and one as Steam
// does, both named like band3's own entry
const std::string kEmulator =
    Object("0", Number("appid", 0x80000001) + Text("appname", "Rock Band 3") + Text("exe", "\"C:\\emu\\rpcs3.exe\"") +
                    Text("StartDir", "\"C:\\emu\"") + Text("icon", "") + Text("LaunchOptions", "--no-gui \"x\"") +
                    Object("tags", Text("0", "Music")));
const std::string kOther =
    Object("1", Number("appid", 0xFFFFFFFF) + Text("AppName", "Caf\xC3\xA9") + Text("Exe", "\"D:\\games\\cafe.exe\"") +
                    Number("LastPlayTime", 0x08080808) + Object("tags", ""));

const NewShortcut kBand3{.name = "Rock Band 3",
                         .exe = "C:\\band3\\band3.exe",
                         .start_dir = "C:\\band3",
                         .icon = "C:\\band3\\band3.exe"};

ShortcutList Parse(const std::string& bytes) {
    std::string why;
    auto list = ParseShortcuts(bytes, why);
    REQUIRE_MESSAGE(list, why);
    return *list;
}

}  // namespace

TEST_CASE("steam shortcuts: the games in the list are read, whatever their keys' case") {
    const ShortcutList list = Parse(File(kEmulator + kOther));
    REQUIRE(list.shortcuts.size() == 2);
    CHECK(list.shortcuts[0].name == "Rock Band 3");
    CHECK(list.shortcuts[0].exe == "\"C:\\emu\\rpcs3.exe\"");
    CHECK(list.shortcuts[0].appid == 0x80000001u);
    // 8, the byte that ends an object, is also in numbers
    CHECK(list.shortcuts[1].name == "Caf\xC3\xA9");
    CHECK(list.shortcuts[1].appid == 0xFFFFFFFFu);
    CHECK(list.next_index == 2);
}

TEST_CASE("steam shortcuts: adding a game leaves the others' bytes as they were") {
    const std::string after = AddShortcut(Parse(File(kEmulator + kOther)), kBand3);
    CHECK(after.starts_with(File(kEmulator + kOther).substr(0, File(kEmulator + kOther).size() - 2)));

    const ShortcutList list = Parse(after);
    REQUIRE(list.shortcuts.size() == 3);
    CHECK(list.shortcuts[2].name == "Rock Band 3");
    CHECK(list.shortcuts[2].exe == "\"C:\\band3\\band3.exe\"");
    CHECK(list.shortcuts[2].icon == "C:\\band3\\band3.exe");
    CHECK(list.shortcuts[2].appid == ShortcutAppId(kBand3.exe, kBand3.name));
    CHECK(after.find(std::string("\0" "2\0", 3)) != std::string::npos);
}

TEST_CASE("steam shortcuts: a list with nothing in it, or no file, takes a game") {
    for (const std::string& none : {std::string(), File("")}) {
        const ShortcutList list = Parse(AddShortcut(Parse(none), kBand3));
        REQUIRE(list.shortcuts.size() == 1);
        CHECK(list.shortcuts[0].name == "Rock Band 3");
        CHECK(list.next_index == 1);
    }
}

TEST_CASE("steam shortcuts: a game's number is one no other has") {
    const std::string seven = Object("7", Text("Exe", "x"));
    CHECK(Parse(File(seven)).next_index == 8);
}

TEST_CASE("steam shortcuts: the id is the one Steam makes") {
    // the CRC-32 of the quoted path and the name, its top bit set (zlib's crc32)
    CHECK(ShortcutAppId("C:\\band3\\band3.exe", "Rock Band 3") == 0xB8F2DD84u);
    CHECK((ShortcutAppId("a", "b") & 0x80000000u) != 0);
}

TEST_CASE("steam shortcuts: a damaged file is refused") {
    std::string why;
    const std::string whole = File(kEmulator + kOther);
    // cut off anywhere
    for (size_t n = 1; n < whole.size(); n++) {
        CAPTURE(n);
        CHECK_FALSE(ParseShortcuts(whole.substr(0, n), why));
        CHECK_FALSE(why.empty());
    }
    // more after its end
    CHECK_FALSE(ParseShortcuts(whole + "\r\n", why));
    CHECK_FALSE(ParseShortcuts(whole + '\0', why));
    // a type Steam doesn't use here
    CHECK_FALSE(ParseShortcuts(File(Object("0", '\x07' + Z("appid") + "12345678")), why));
    // its numbers' bytes turned into text, as saving it in a text editor does
    const std::string mangled = '\0' + Z("shortcuts") + '\0' + Z("0") + '\x02' + Z("appid") +
                                "\xC3\x83\xC6\x92\xC3\x86\xE2\x80\x99" + Text("AppName", "x") + "\x08\x08\x08";
    CHECK_FALSE(ParseShortcuts(mangled, why));
    // another file altogether
    CHECK_FALSE(ParseShortcuts("\"users\"\n{\n}\n", why));
    CHECK_FALSE(ParseShortcuts(Object("other", "") + '\x08', why));
    // a game that isn't an object
    CHECK_FALSE(ParseShortcuts(File(Text("0", "x")), why));
    // objects in objects without end
    std::string deep = '\0' + Z("shortcuts");
    for (int i = 0; i < 100000; i++) deep += '\0' + Z("0");
    CHECK_FALSE(ParseShortcuts(deep, why));
}

TEST_CASE("steam shortcuts: a game is found by its executable, never by its name") {
    const ShortcutList others = Parse(File(kEmulator + kOther));
    CHECK_FALSE(FindShortcut(others, kBand3.exe, true));
    CHECK_FALSE(FindMovedShortcut(others, "band3.exe", true, [](const std::string&) { return false; }));

    const ShortcutList list = Parse(AddShortcut(others, kBand3));
    CHECK(FindShortcut(list, "c:/BAND3/band3.exe", true) == 2);
    CHECK_FALSE(FindShortcut(list, "c:/BAND3/band3.exe", false));
    CHECK_FALSE(FindShortcut(list, "D:\\band3\\band3.exe", true));
}

TEST_CASE("steam shortcuts: a moved band3's entry is the one whose file is gone") {
    const ShortcutList list = Parse(AddShortcut(Parse(File(kEmulator)), kBand3));
    std::vector<std::string> asked;
    const auto gone = [&](const std::string& path) {
        asked.push_back(path);
        return false;
    };
    CHECK(FindMovedShortcut(list, "band3.exe", true, gone) == 1);
    CHECK(asked == std::vector<std::string>{"C:\\band3\\band3.exe"});
    // another band3 that's still there is its own
    CHECK_FALSE(FindMovedShortcut(list, "band3.exe", true, [](const std::string&) { return true; }));
}

TEST_CASE("steam shortcuts: a stored executable's path") {
    CHECK(ShortcutPath("\"C:\\a b\\band3.exe\"") == "C:\\a b\\band3.exe");
    CHECK(ShortcutPath("\"/home/a b/band3\" --x") == "/home/a b/band3");
    CHECK(ShortcutPath("/home/deck/band3") == "/home/deck/band3");
    CHECK(ShortcutPath("\"") == "");
    CHECK(ShortcutPath("") == "");
}

TEST_CASE("steam shortcuts: repointing changes where it starts and its icon alone") {
    const std::string mine =
        Object("1", Number("appid", 0x9ABCDEF0) + Text("appname", "RB3, my way") +
                        Text("exe", "\"E:\\old\\band3.exe\"") + Text("StartDir", "\"E:\\old\"") + Text("icon", "old") +
                        Text("LaunchOptions", "--launcher") + Number("LastPlayTime", 77) +
                        // a key of the same name further in isn't the game's
                        Object("tags", Text("exe", "keep")));
    const std::string after = RepointShortcut(Parse(File(kEmulator + mine + Object("2", ""))), 1, kBand3);
    const std::string expected =
        Object("1", Number("appid", 0x9ABCDEF0) + Text("appname", "RB3, my way") +
                        Text("exe", "\"C:\\band3\\band3.exe\"") + Text("StartDir", "\"C:\\band3\"") +
                        Text("icon", "C:\\band3\\band3.exe") + Text("LaunchOptions", "--launcher") +
                        Number("LastPlayTime", 77) + Object("tags", Text("exe", "keep")));
    CHECK(after == File(kEmulator + expected + Object("2", "")));
}

TEST_CASE("steam shortcuts: repointing adds what the entry hasn't") {
    const std::string bare = Object("0", Text("Exe", "band3.exe"));
    CHECK(RepointShortcut(Parse(File(bare)), 0, kBand3) ==
          File(Object("0", Text("Exe", "\"C:\\band3\\band3.exe\"") + Text("StartDir", "\"C:\\band3\"") +
                               Text("icon", "C:\\band3\\band3.exe"))));
}

TEST_CASE("steam shortcuts: an icon alone is changed") {
    const std::string start = Text("Exe", "\"C:\\a.exe\" --x") + Text("StartDir", "elsewhere");
    CHECK(SetShortcutIcon(Parse(File(Object("0", start + Text("icon", "")))), 0, "new.ico") ==
          File(Object("0", start + Text("icon", "new.ico"))));
}
