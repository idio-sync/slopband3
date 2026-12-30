// Checks what a bug report is made of: the player's details out of its files
// (src/bug_report.cpp), the run its log is from and the files themselves
// (src/bug_report_files.cpp), and the zip they go in (src/Net/zip_writer.cpp).

#include <doctest/doctest.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include "src/Net/zip_reader.h"
#include "src/Net/zip_writer.h"
#include "src/bug_report.h"
#include "src/Net/json.h"
#include "src/Net/report_sender.h"
#include "src/bug_report_files.h"
#include "src/text_encoding.h"
#include "src/issue_report.h"

using namespace band3::bug_report;
namespace fs = std::filesystem;
namespace zip = band3::zip;

namespace {

std::string Cleaned(std::string_view text, Known known = {}) {
    Cleaner cleaner(std::move(known));
    cleaner.Learn(text);
    return cleaner.Clean(text);
}

bool Has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

struct TempFolder {
    fs::path path;
    TempFolder() {
        path = fs::temp_directory_path() /
               ("band3_bug_report_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteTo(const fs::path& path, std::string_view text) {
    std::ofstream(path, std::ios::binary) << text;
}

std::string LogText(std::string_view time, std::string_view id, bool game, std::string_view rest = {}) {
    std::string text = "2026-12-30 " + std::string(time) + ".100 I core       t1 module loaded\n";
    text += "2026-12-30 " + std::string(time) + ".200 I core       t1 band3 build nightly-1 (rexglue)\n";
    if (!id.empty()) text += "2026-12-30 " + std::string(time) + ".200 I core       t1 band3 run " + std::string(id) + "\n";
    if (game) text += "2026-12-30 " + std::string(time) + ".900 I core       t1 The game starts\n";
    return text + std::string(rest);
}

void SetAge(const fs::path& path, int minutes) {
    fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::minutes(minutes));
}

}  // namespace

TEST_CASE("addresses are replaced, the same one the same way each time") {
    CHECK(Cleaned("net: received 80 bytes from 203.0.113.7:9103\nagain 203.0.113.7, then 198.51.100.2.\n") ==
          "net: received 80 bytes from <ip-1>:9103\nagain <ip-1>, then <ip-2>.\n");
    CHECK(Cleaned("open http://192.168.50.252:21187/") == "open http://<ip-1>:21187/");
    CHECK(Cleaned("(secret 1:203.0.113.7:9103:192.168.1.4)") == "(secret 1:<ip-1>:9103:<ip-2>)");
    CHECK(Cleaned("from [2001:db8::8a2e:370:7334]:80 and fe80::1") == "from [<ip-1>]:80 and <ip-2>");
    CHECK(Cleaned("2001:0db8:0000:0000:0000:8a2e:0370:7334 up") == "<ip-1> up");
}

TEST_CASE("what only looks like an address stays") {
    for (const std::string text :
         {"listening on 127.0.0.1:21177", "on 0.0.0.0:21187", "SDK build 0.16.1", "2026-12-30 10:24:32.838 I core",
          "band3::http::Start", "file 1.2.3.4.5", "driver 32.0.21025.1024", "loopback ::1", "std::add::be",
          "band3.exe+0x478F921", "guest 0x82803F00"}) {
        CHECK(Cleaned(text) == text);
    }
}

TEST_CASE("Xbox IDs, hardware and email addresses are replaced") {
    CHECK(Cleaned("player 1 is Sam (B13EBABEBABEBABE), save u/B13EBABEBABEBABE/45410914") ==
          "player 1 is <profile-1> (<xuid-1>), save u/<xuid-1>/45410914");
    CHECK(Cleaned("xuid 0x0009000012345678", {.xuids = {"0009000012345678"}}) == "xuid <xuid-1>");
    // a pointer isn't one
    CHECK(Cleaned("read of 0x00000001000000D4 at 0000000100000000") == "read of 0x00000001000000D4 at 0000000100000000");
    CHECK(Cleaned("adapter 28:cd:c1:0a:b2:ff here") == "adapter <mac-1> here");
    CHECK(Cleaned("adapter 28-CD-C1-0A-B2-FF here") == "adapter <mac-1> here");
    CHECK(Cleaned("found the wireless Stage Kit Pico b5:a3 at 10.0.0.9 (kit)") ==
          "found the wireless Stage Kit Pico <pico> at <ip-1> (kit)");
    CHECK(Cleaned("mail sam.b+x@example.co.uk now") == "mail <email-1> now");
}

TEST_CASE("profile names are learnt from the log and replaced everywhere in it") {
    const std::string log =
        "gocentral: Rock Central goes to 203.0.113.7, as Sam Smith\n"
        "profile: XamUserGetName(0) -> Kim\n"
        "profiles: player 2 signed in as DrumFan9\n"
        "profiles: made Zed ({B13EBABEBABEBABE})\n"
        "Join request: Bo Diddley asks to join\n"
        "Sam Smith and Kim play; Kimono stays, DrumFan9's stays off\n";
    const std::string out = Cleaned(log);
    for (const char* name : {"Sam Smith", "Kim ", "DrumFan9", "Zed", "Bo Diddley"}) CHECK_FALSE(Has(out, name));
    CHECK(Has(out, "Kimono"));
    CHECK(Has(out, "<profile-1> and <profile-2> play"));
}

TEST_CASE("a name too short or too common to look for goes only where the log gives it as one") {
    CHECK(Cleaned("profile: XamUserGetName(0) -> A\nA song\n") == "profile: XamUserGetName(0) -> <profile-1>\nA song\n");
    CHECK(Cleaned("profile: XamUserGetName(0) -> User\nUser menu\n") ==
          "profile: XamUserGetName(0) -> User\nUser menu\n");
}

TEST_CASE("folders, secrets and scripts") {
    CHECK(Cleaned("C:\\Users\\Sam\\band3 and C:\\\\Users\\\\Sam\\\\x") == "C:\\Users\\<user>\\band3 and C:\\\\Users\\\\<user>\\\\x");
    CHECK(Cleaned("post https://ha.example/api/webhook/abc123 token s3cr3t!",
                  {.secrets = {{"ha_webhook_url", "https://ha.example/api/webhook/abc123"}, {"requests_token", "s3cr3t!"}}}) ==
          "post <ha_webhook_url> token <requests_token>");
    // too short to be looked for: it would take pieces out of everything
    CHECK(Cleaned("a 1 b", {.secrets = {{"x", "1"}}}) == "a 1 b");
    CHECK(Cleaned("Web server: running script {set_name \"Sam\"}\nnext") == "Web server: running script <script>\nnext");
}

TEST_CASE("one cleaner gives a value the same name in every file") {
    Cleaner cleaner({});
    CHECK(cleaner.Clean("a 203.0.113.7") == "a <ip-1>");
    CHECK(cleaner.Clean("b 198.51.100.2 c 203.0.113.7") == "b <ip-2> c <ip-1>");
}

TEST_CASE("settings that hold something private") {
    for (const char* name : {"ha_mqtt_password", "ha_webhook_url", "lastfm_api_key", "lastfm_api_secret", "lastfm_session",
                             "lastfm_user", "listenbrainz_token", "requests_token", "wifi_hotspot_password",
                             "wifi_hotspot_name", "username", "ha_mqtt_username", "ha_mqtt_host", "requests_bot_id",
                             "some_new_password", "some_new_token"}) {
        CAPTURE(name);
        CHECK(PrivateSetting(name));
    }
    for (const char* name : {"renderer", "midi_keys_device", "bind_pause_menu", "game_version", "content_folders"}) {
        CAPTURE(name);
        CHECK_FALSE(PrivateSetting(name));
    }
}

TEST_CASE("the settings changed, without the private ones' values") {
    CHECK(SettingsText({{"renderer", "both", "native"},
                        {"vsync", "true", "true"},
                        {"requests_token", "abc", ""},
                        {"content_folders", "D:/songs", ""}}) ==
          "content_folders = D:/songs\nrenderer = both\nrequests_token = (set)\n");
    CHECK(SettingsText({{"vsync", "true", "true"}}) == "(none)\n");
}

TEST_CASE("text cut to a link's room ends at a character") {
    using band3::issue_report::FitEncoded;
    CHECK(FitEncoded("abc", 10) == "abc");
    // each of these is 6 characters encoded
    CHECK(FitEncoded("\xC3\xA9\xC3\xA9\xC3\xA9", 13) == "\xC3\xA9\xC3\xA9");
    CHECK(FitEncoded("a b", 4) == "a ");
}

TEST_CASE("a run in the player's words") {
    Run run{.started = "2026-12-30 10:24:32", .ended = "2026-12-30 11:02:40"};
    CHECK(DescribeRun(run, "2026-12-30") == "Today at 10:24, for 38 minutes");
    CHECK(DescribeRun(run, "2027-01-02") == "Dec 30 at 10:24, for 38 minutes");
    run.crash = "crash-1.txt";
    run.ended = "2026-12-30 10:24:50";
    CHECK(DescribeRun(run, "2026-12-30") == "Today at 10:24, crashed");
    run.current = true;
    CHECK(DescribeRun(run, "2026-12-30") == "This one, started at 10:24");
}

TEST_CASE("the runs in the logs folder: this one, then the ones that played the game") {
    TempFolder logs;
    WriteTo(logs.path / "band3_001.log", LogText("08:00:00", "20261230-130000-1", true));
    WriteTo(logs.path / "band3_002.log", LogText("09:00:00", "20261230-140000-2", false));
    WriteTo(logs.path / "band3_003.log", LogText("09:30:00", "20261230-143000-3", true));
    WriteTo(logs.path / "band3_004.log", LogText("10:00:00", "20261230-150000-4", false));
    WriteTo(logs.path / "crash-20261230-143000-3.txt", "=== band3 nightly-1 | band3.exe 1 ===\n");
    WriteTo(logs.path / "perf-1.csv", "x");
    for (int i = 1; i <= 4; i++) SetAge(logs.path / ("band3_00" + std::to_string(i) + ".log"), 50 - i * 10);
    const std::vector<Run> runs = ListRuns(logs.path, "20261230-150000-4", 5);
    REQUIRE(runs.size() == 3);
    CHECK(runs[0].current);
    CHECK(runs[0].log.filename() == "band3_004.log");
    CHECK(runs[1].log.filename() == "band3_003.log");
    CHECK(runs[1].crash.filename() == "crash-20261230-143000-3.txt");
    CHECK(runs[1].build == "nightly-1");
    CHECK(runs[1].started == "2026-12-30 09:30:00");
    CHECK(runs[2].log.filename() == "band3_001.log");

    // what the report is about, by where it was opened from
    CHECK(DefaultRun(runs, Opened::kInGame, "") == 0);
    CHECK(DefaultRun(runs, Opened::kLauncher, "") == 1);
    CHECK(DefaultRun(runs, Opened::kLauncher, "20261230-130000-1") == 2);
    CHECK(ListRuns(logs.path, "20261230-150000-4", 1).size() == 2);
}

TEST_CASE("a run from before runs had IDs is matched to its crash by when both ended") {
    TempFolder logs;
    WriteTo(logs.path / "band3_001.log", LogText("08:00:00", "", false, "game:\\ (x) writes go to C:\\u\n"));
    WriteTo(logs.path / "crash-20261230-130000-1.txt", "=== band3 old ===\n");
    SetAge(logs.path / "band3_001.log", 30);
    SetAge(logs.path / "crash-20261230-130000-1.txt", 31);
    const std::vector<Run> runs = ListRuns(logs.path, "none", 5);
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].id == "20261230-130000-1");
    CHECK(runs[0].crash.filename() == "crash-20261230-130000-1.txt");
}

TEST_CASE("a long log keeps its start and its end, in whole lines") {
    TempFolder logs;
    std::string text;
    for (int i = 0; i < 1000; i++) text += "line " + std::to_string(i) + "\n";
    WriteTo(logs.path / "a.log", text);
    CHECK(ReadLog(logs.path / "a.log", 4000, 8000) == text);
    const std::string cut = ReadLog(logs.path / "a.log", 100, 200);
    CHECK(cut.starts_with("line 0\nline 1\n"));
    CHECK(cut.ends_with("line 998\nline 999\n"));
    CHECK(Has(cut, "\n[... "));
    CHECK(cut.size() < 400);
}

TEST_CASE("a zip written is one the reader reads") {
    std::string big;
    for (int i = 0; i < 20000; i++) big += "2026-12-30 10:24:32.838 I core t" + std::to_string(i * 7919) + "\n";
    std::string noise;
    uint32_t seed = 1;
    for (int i = 0; i < 5000; i++) noise += char((seed = seed * 1664525 + 1013904223) >> 24);
    const std::string packed = zip::Write({{"a.txt", big}, {"empty.txt", ""}, {"noise.bin", noise}});
    CHECK(packed.size() < big.size() / 2);
    std::string error;
    const auto entries = zip::List(packed, &error);
    REQUIRE_MESSAGE(entries, error);
    REQUIRE(entries->size() == 3);
    CHECK((*entries)[0].name == "a.txt");
    CHECK(zip::Extract(packed, (*entries)[0]) == big);
    CHECK(zip::Extract(packed, (*entries)[1]) == "");
    CHECK(zip::Extract(packed, (*entries)[2]) == noise);
}

TEST_CASE("a report holds the run's files, cleaned, and nothing else") {
    TempFolder logs;
    WriteTo(logs.path / "band3_001.log",
            LogText("08:00:00", "20261230-130000-1", true, "profile: XamUserGetName(0) -> Sam\nfrom 203.0.113.7\n"));
    WriteTo(logs.path / "crash-20261230-130000-1.txt",
            "=== band3 nightly-1 ===\nMinidump: C:\\Users\\Sam\\logs\\crash.dmp\npeer 203.0.113.7\n");
    WriteTo(logs.path / "crash-20261230-130000-1.dmp", "MDMP secret memory");
    const auto runs = ListRuns(logs.path, "none", 5);
    REQUIRE(runs.size() == 1);
    const Made made = MakeReport({.logs = logs.path,
                                  .run = runs[0],
                                  .what = "Sam's drums stopped",
                                  .setup = "Build: nightly-1\n",
                                  .settings = "vsync = false\n"});
    CHECK(made.error == "");
    REQUIRE(fs::exists(made.zip));
    CHECK(made.zip.parent_path() == logs.path);
    std::ifstream in(made.zip, std::ios::binary);
    const std::string packed((std::istreambuf_iterator<char>(in)), {});
    const auto entries = zip::List(packed);
    REQUIRE(entries);
    REQUIRE(entries->size() == 4);
    const auto read = [&](size_t i) { return *zip::Extract(packed, (*entries)[i]); };
    CHECK((*entries)[0].name == "report.txt");
    // what the player typed is theirs
    CHECK(Has(read(0), "Sam's drums stopped"));
    CHECK(Has(read(0), "Build: nightly-1"));
    CHECK((*entries)[1].name == "band3.log");
    CHECK(Has(read(1), "XamUserGetName(0) -> <profile-1>\nfrom <ip-1>"));
    CHECK((*entries)[2].name == "crash.txt");
    CHECK(Has(read(2), "C:\\Users\\<user>\\logs"));
    CHECK(Has(read(2), "peer <ip-1>"));
    CHECK((*entries)[3].name == "settings.txt");
    // for the GitHub form
    CHECK(Has(made.crash_text, "peer <ip-1>"));
}

TEST_CASE("only the newest reports are kept") {
    TempFolder logs;
    for (int i = 0; i < 8; i++) {
        const fs::path p = logs.path / ("band3-report-2026010" + std::to_string(i) + "-000000.zip");
        WriteTo(p, "x");
        SetAge(p, 100 - i);
    }
    const Made made = MakeReport({.logs = logs.path, .what = "x"});
    CHECK(made.error == "");
    int left = 0;
    for (const auto& entry : fs::directory_iterator(logs.path)) left += entry.path().extension() == ".zip";
    CHECK(left == 5);
    CHECK(fs::exists(made.zip));
}

TEST_CASE("a crash report's text says what ended the run") {
    using band3::crash_report::Kind;
    CHECK(KindOf("=== h ===\n[crash-trace] unhandled exception: access violation (0xC0000005) on thread 1") == Kind::kException);
    CHECK(KindOf("=== h ===\n[crash-trace] segmentation fault (SIGSEGV) on thread 1") == Kind::kException);
    CHECK(KindOf("[crash-trace] std::terminate: bad on thread 1") == Kind::kTerminate);
    CHECK(KindOf("[crash-trace] abort() on thread 1\nDRED: no page fault\n") == Kind::kGpuHang);
    CHECK(KindOf("[crash-trace] abort() on thread 1") == Kind::kAbort);
}

TEST_CASE("a crash in band3's own code has the same signature in another build") {
    using band3::crash_report::FormatFrame;
    const auto trace = [](uint64_t moved, uint64_t size, std::string_view why = "unhandled exception: access violation (0xC0000005)") {
        return "[crash-trace] " + std::string(why) + " on thread 1\n" +
               // Windows', a graphics driver's and a function with no length: not told by
               "  #00 ntdll.dll+0x4CC91\n  #01 amdxx64.dll+0x" + std::to_string(moved) + "\n" +
               "  #02 " + FormatFrame("band3.exe", 0x3B2D03 + moved, std::nullopt, 0) + "\n" +
               "  #03 " + FormatFrame("band3.exe", 0x49268B + moved, 0x53, size) + "\n" +
               "  #04 " + FormatFrame("rexui.dll", 0x29D0, 0x20, 0) + "\n" +
               "  #05 guest 0x82803F00 (" + FormatFrame("band3.exe", 0x5FE0F0 + moved, std::nullopt, 0) + ")\n" +
               "  #06 " + FormatFrame("band3.exe", 0x5FE31A + moved, 0x99, size + moved) + "\n";
    };
    CHECK(FormatFrame("band3.exe", 0x3B2D03, 0x53, 0x1A4) == "band3.exe+0x3B2D03 (fn+0x53 of 0x1A4)");
    CHECK(FormatFrame("band3", 0x3B2D03, 0x53, 0) == "band3+0x3B2D03 (fn+0x53)");
    const std::string signature = Signature(trace(0, 0x1A4));
    REQUIRE(signature.size() == std::string("access-violation:F0000000:F0000000:82803F00").size());
    CHECK(signature.starts_with("access-violation:F"));
    CHECK(signature.ends_with(":82803F00"));
    CHECK(Signature(trace(0x1000, 0x1A4)) == signature);
    // another function, or another end
    CHECK(Signature(trace(0, 0x1A8)) != signature);
    CHECK(Signature(trace(0, 0x1A4, "abort()")) == "abort" + signature.substr(signature.find(':')));
    // GPU hangs all end in the same place
    CHECK(Signature(trace(0, 0x1A4, "abort()") + "DRED: no page fault\n") == "");
    // a report from before frames had their functions
    CHECK(Signature("[crash-trace] abort() on thread 1\n  #00 band3.exe+0x1\n  #01 band3.exe+0x2\n") == "");
}

TEST_CASE("a crash's signature is its kind and its first functions, from its last trace") {
    const std::string report =
        "=== band3 x ===\n"
        "[crash-trace] unhandled exception: stack overflow (0xC00000FD) on thread 1\n"
        "  #00 guest 0x81111111 (band3.exe+0x1)\n  #01 guest 0x82222222 (band3.exe+0x1)\n  #02 guest 0x83333333 (b+0x1)\n"
        "[crash-trace] unhandled exception: access violation (0xC0000005), read of 0x1 on thread 2\n"
        "  #00 rexkernel.dll+0x55076\n"
        "  #01 guest 0x82803f00 (band3.exe+0x30E1C49)\n"
        "  #02 band3.exe+0x55\n"
        "  #03 guest 0x825381C0 (band3.exe+0x225116A)\n"
        "  #04 guest 0x82270080 (band3.exe+0x13763B8)\n"
        "  #05 guest 0x82272E68 (band3.exe+0x3F6DF7)\n";
    CHECK(CrashWord(report) == "access-violation");
    CHECK(Signature(report) == "access-violation:82803F00:825381C0:82270080");
    CHECK(Signature(report.substr(0, report.find("  #04"))) == "access-violation:82803F00:825381C0:00000000");
    // one isn't enough to tell it by
    CHECK(Signature(report.substr(0, report.find("  #03"))) == "");
    CHECK(CrashWord("[crash-trace] segmentation fault (SIGSEGV), nothing mapped at 0x10 on thread 1\n") == "sigsegv");
    CHECK(CrashWord("[crash-trace] unhandled exception: in-page error (0xC0000006) on thread 1\n") == "in-page-error");
    CHECK(CrashWord("[crash-trace] unhandled exception: exception (0xE06D7363) on thread 1\n") == "exception");
    CHECK(CrashWord("[crash-trace] std::terminate: bad on thread 1") == "terminate");
    CHECK(CrashWord("[crash-trace] abort() on thread 1\nDRED: no page fault\n") == "gpu-hang");
    CHECK(CrashWord("") == "abort");
}

TEST_CASE("report.json says what the server needs, whatever was typed") {
    const std::string text = InfoJson({.id = NewId(), .what = "\"quotes\"\nand \xC3\xA9 and \x01 \xFF", .os = "Windows"});
    const auto json = band3::json::Parse(text);
    REQUIRE(json);
    CHECK((*json)["format"].Number() == 1);
    CHECK((*json)["os"].Text() == "Windows");
    CHECK((*json)["what"].Text().starts_with("\"quotes\"\nand "));
    CHECK(band3::text::IsUtf8(text));
    CHECK((*json)["contact"].IsNull());
    const std::string id = NewId();
    CHECK(id.size() == 32);
    CHECK(id.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(id != NewId());
}

namespace {

std::vector<std::string> Names(const std::string& packed) {
    std::vector<std::string> out;
    const auto entries = zip::List(packed);
    REQUIRE(entries);
    for (const auto& e : *entries) out.push_back(e.name);
    return out;
}

std::string FileIn(const std::string& packed, std::string_view name) {
    const auto entries = zip::List(packed);
    REQUIRE(entries);
    for (const auto& e : *entries) {
        if (e.name == name) return *zip::Extract(packed, e);
    }
    return {};
}

std::string Bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

// text no compressor makes smaller
std::string Noise(size_t size, uint32_t seed) {
    std::string out;
    for (size_t i = 0; i < size; i++) {
        seed = seed * 1664525 + 1013904223;
        out += i % 80 == 79 ? '\n' : char('!' + (seed >> 24) % 90);
    }
    return out;
}

}  // namespace

TEST_CASE("the contact and the dump go only to the server, and the dump only when asked") {
    TempFolder logs;
    WriteTo(logs.path / "band3_001.log", LogText("08:00:00", "20261230-130000-1", true, "from 203.0.113.7\n"));
    WriteTo(logs.path / "crash-20261230-130000-1.txt",
            "[crash-trace] unhandled exception: access violation (0xC0000005) on thread 1\n"
            "  #00 guest 0x82803F00 (x)\n  #01 guest 0x825381C0 (x)\n  #02 guest 0x82270080 (x)\n");
    WriteTo(logs.path / "crash-20261230-130000-1.dmp", "MDMP memory");
    Request request{.logs = logs.path,
                    .run = ListRuns(logs.path, "none", 5).at(0),
                    .what = "it closed",
                    .contact = "sam#1",
                    .info = {.id = NewId(), .build = "nightly-1", .from = "launcher"}};
    CHECK(DumpOf(*request.run).filename() == "crash-20261230-130000-1.dmp");

    Packed packed = PackReport(request);
    CHECK(packed.error == "");
    CHECK(packed.left_out == "");
    CHECK(Names(packed.zip) == std::vector<std::string>{"report.json", "band3.log", "crash.txt"});
    const auto info = band3::json::Parse(FileIn(packed.zip, "report.json"));
    REQUIRE(info);
    CHECK((*info)["what"].Text() == "it closed");
    CHECK((*info)["contact"].Text() == "sam#1");
    CHECK((*info)["run"].Text() == "20261230-130000-1");
    CHECK((*info)["crash"].Text() == "access-violation");
    CHECK((*info)["signature"].Text() == "access-violation:82803F00:825381C0:82270080");
    CHECK(Has(FileIn(packed.zip, "band3.log"), "from <ip-1>"));

    request.dump = true;
    packed = PackReport(request);
    CHECK(FileIn(packed.zip, "crash.dmp") == "MDMP memory");

    // what's looked at is what's sent
    const Made preview = MakePreview(request);
    CHECK(preview.zip.filename() == "report-preview.zip");
    CHECK(Names(Bytes(preview.zip)) == Names(packed.zip));

    // and none of it is in the public one
    const Made made = MakeReport(request);
    const std::string open = Bytes(made.zip);
    CHECK(Names(open) == std::vector<std::string>{"report.txt", "band3.log", "crash.txt"});
    for (const std::string& name : Names(open)) CHECK_FALSE(Has(FileIn(open, name), "sam#1"));
}

TEST_CASE("a report too big to send leaves out the dump first, then the log's start") {
    TempFolder logs;
    WriteTo(logs.path / "band3_001.log",
            LogText("08:00:00", "20261230-130000-1", true, Noise(600'000, 7) + "\nthe last line\n"));
    WriteTo(logs.path / "crash-20261230-130000-1.txt", "[crash-trace] abort() on thread 1\n");
    WriteTo(logs.path / "crash-20261230-130000-1.dmp", Noise(300'000, 9));
    Request request{.logs = logs.path, .run = ListRuns(logs.path, "none", 5).at(0), .what = "x", .dump = true};

    CHECK(PackReport(request).left_out == "");
    Packed packed = PackReport(request, 650'000);
    CHECK(packed.left_out == "The crash dump was too big to include.");
    CHECK(packed.zip.size() <= 650'000);
    CHECK(FileIn(packed.zip, "crash.dmp") == "");
    packed = PackReport(request, 300'000);
    CHECK(packed.left_out == "The crash dump was too big to include. Only the end of the log fitted.");
    CHECK(packed.zip.size() <= 300'000);
    CHECK(Has(FileIn(packed.zip, "band3.log"), "the last line"));
    packed = PackReport(request, 100);
    CHECK(packed.zip == "");
    CHECK(packed.error == "The report is too big to send.");

    request.dump = true;
    fs::remove(logs.path / "crash-20261230-130000-1.dmp");
    CHECK(PackReport(request).left_out == "The crash dump couldn't be included.");
}

TEST_CASE("reports go only to an https address, or this PC") {
    using band3::report_sender::Usable;
    CHECK(Usable("https://rockband.example/api/reports"));
    CHECK(Usable("http://127.0.0.1:19534/reports"));
    CHECK(Usable("http://localhost:19534/reports"));
    for (const char* bad : {"", "https://", "http://rockband.example/api/reports", "http://127.0.0.1.example/", "ftp://x"}) {
        CHECK_FALSE(Usable(bad));
    }
}

TEST_CASE("the server's answers are read, and only its own words are shown") {
    using band3::report_sender::ReadReply;
    CHECK(ReadReply(202, R"({"number":"K7M2QX"})", "").number == "K7M2QX");
    CHECK(ReadReply(202, R"({"number":"K7M2QX"})", "").error == "");
    CHECK(ReadReply(429, R"({"error":"That's enough for today."})", "").error == "That's enough for today.");
    CHECK(ReadReply(413, "", "").error == "The report is too big for band3's server.");
    CHECK(ReadReply(502, "<html>Bad gateway</html>", "").error == "band3's server couldn't take the report (it answered 502).");
    CHECK(ReadReply(0, "", "couldn't connect").error == "band3's server didn't answer: couldn't connect.");
    // a page that isn't the server's
    for (const char* body : {"<html>Sign in to Wi-Fi</html>", "{}", R"({"number":""})", R"({"number":"<b>hello</b>"})"}) {
        CHECK(ReadReply(202, body, "").number == "");
        CHECK(ReadReply(202, body, "").error != "");
    }
    CHECK(ReadReply(200, R"({"number":"K7M2QX"})", "").number == "");
}
