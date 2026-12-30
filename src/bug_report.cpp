#include "src/bug_report.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <optional>
#include <random>
#include "src/Net/http_request.h"
#include "src/issue_report.h"

namespace band3::bug_report {

namespace {

bool Digit(char c) { return c >= '0' && c <= '9'; }
bool Alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }
bool Hex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }

std::string Upper(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = char(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

// how long the IPv4 address at `at` is; 0 for none
size_t Ipv4At(std::string_view s, size_t at) {
    // not the middle of a longer dotted number
    if (at > 1 && s[at - 1] == '.' && Digit(s[at - 2])) return 0;
    size_t i = at;
    for (int part = 0; part < 4; part++) {
        if (part > 0) {
            if (i >= s.size() || s[i] != '.') return 0;
            i++;
        }
        int value = 0, digits = 0;
        while (i < s.size() && Digit(s[i]) && digits < 4) {
            value = value * 10 + (s[i] - '0');
            digits++;
            i++;
        }
        if (digits == 0 || digits > 3 || value > 255) return 0;
    }
    if (i < s.size() && (Alnum(s[i]) || s[i] == '_')) return 0;
    if (i + 1 < s.size() && s[i] == '.' && Digit(s[i + 1])) return 0;
    return i - at;
}

// the same for IPv6: eight groups, or fewer around a "::" with some on it (so
// not "::1", nor a time, nor a C++ name)
size_t Ipv6At(std::string_view s, size_t at) {
    if (at > 0 && (s[at - 1] == ':' || s[at - 1] == '_')) return 0;
    size_t end = at;
    while (end < s.size() && (Hex(s[end]) || s[end] == ':')) end++;
    if (end < s.size() && (Alnum(s[end]) || s[end] == '_')) return 0;
    const std::string_view run = s.substr(at, end - at);
    int groups = 0;
    size_t digits = 0;
    for (const char c : run) {
        if (c == ':') {
            digits = 0;
            continue;
        }
        if (digits++ == 0) groups++;
        if (digits > 4) return 0;
    }
    const bool gap = run.find("::") != std::string_view::npos;
    if (gap ? groups < 2 || groups > 7 : groups != 8) return 0;
    return run.back() == ':' && !run.ends_with("::") ? run.size() - 1 : run.size();
}

// six pairs of hex digits, all parted by ':' or all by '-'
size_t MacAt(std::string_view s, size_t at) {
    constexpr size_t kLength = 17;
    if (at + kLength > s.size()) return 0;
    const char part = s[at + 2];
    if (part != ':' && part != '-') return 0;
    for (size_t i = 0; i < kLength; i++) {
        if (i % 3 == 2 ? s[at + i] != part : !Hex(s[at + i])) return 0;
    }
    const size_t end = at + kLength;
    return end < s.size() && (Alnum(s[end]) || s[end] == part) ? 0 : kLength;
}

bool Hex16At(std::string_view s, size_t at) {
    if (at + 16 > s.size()) return false;
    for (size_t i = at; i < at + 16; i++) {
        if (!Hex(s[i])) return false;
    }
    return at + 16 == s.size() || !Alnum(s[at + 16]);
}

// where a log line gives a profile's name (or a friend's): what comes before
// it, and what ends it, or the line's end
struct NamePlace {
    std::string_view before, after;
};
constexpr NamePlace kNamePlaces[] = {
    {"XamUserGetName(", ""},  // "...(0) -> Sam": the arrow is found below
    {"signed in as ", ""},
    {"profiles: made ", " ("},
    {"Rock Central goes to ", ""},  // "...203.0.113.7, as Sam"
    {"Join request: ", " asks to join"},
    {"Rooms menu: joining ", " on the LAN"},
};

struct Span {
    size_t at = 0, size = 0;
};

std::vector<Span> NamesIn(std::string_view line) {
    std::vector<Span> out;
    const auto add = [&](size_t at, size_t end) {
        while (end > at && (line[end - 1] == '\r' || line[end - 1] == ' ')) end--;
        if (end > at) out.push_back({at, end - at});
    };
    for (const NamePlace& place : kNamePlaces) {
        size_t at = line.find(place.before);
        if (at == std::string_view::npos) continue;
        at += place.before.size();
        for (const auto& [start, then] : {std::pair<std::string_view, std::string_view>{"XamUserGetName(", ") -> "},
                                          {"Rock Central goes to ", ", as "}}) {
            if (place.before != start || at == std::string_view::npos) continue;
            at = line.find(then, at);
            if (at != std::string_view::npos) at += then.size();
        }
        if (at == std::string_view::npos) continue;
        const size_t end = place.after.empty() ? line.size() : line.find(place.after, at);
        if (end != std::string_view::npos) add(at, end);
    }
    // "player 1 is Sam (B13EBABEBABEBABE)", for each player
    for (size_t at = line.find("player "); at != std::string_view::npos; at = line.find("player ", at + 1)) {
        const size_t name = at + 12;
        if (name >= line.size() || !Digit(line[at + 7]) || line.substr(at + 8, 4) != " is ") continue;
        const size_t end = line.find(" (", name);
        if (end != std::string_view::npos && Hex16At(line, end + 2)) add(name, end);
    }
    // "profiles: Sam moved from player 1 to player 2"
    constexpr std::string_view kProfiles = "profiles: ";
    if (const size_t moved = line.find(" moved from player "); moved != std::string_view::npos) {
        const size_t at = line.find(kProfiles);
        if (at != std::string_view::npos && at < moved) add(at + kProfiles.size(), moved);
    }
    return out;
}

// the SDK's name for a profile without one: nobody's
bool OwnName(std::string_view name) { return !name.empty() && name != "User" && name != "?"; }

template <typename F>
void ForLines(std::string_view text, F&& each) {
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const size_t size = end == std::string_view::npos ? text.size() : end;
        each(text.substr(0, size), end != std::string_view::npos);
        text.remove_prefix(end == std::string_view::npos ? size : size + 1);
    }
}

void ReplaceAll(std::string& text, std::string_view what, std::string_view with) {
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size())) {
        text.replace(at, what.size(), with);
    }
}

// seconds since 1970, as if "2026-12-30 10:24:32" were UTC
std::optional<long long> Seconds(std::string_view time) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (std::sscanf(std::string(time).c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6) return std::nullopt;
    using namespace std::chrono;
    const sys_days day = year(y) / mo / d;
    return day.time_since_epoch().count() * 86400LL + h * 3600 + mi * 60 + s;
}

}  // namespace

Cleaner::Cleaner(Known known) : secrets_(std::move(known.secrets)) {
    for (std::string& name : known.names) {
        if (OwnName(name)) names_.push_back(std::move(name));
    }
    for (const std::string& xuid : known.xuids) xuids_.push_back(Upper(xuid));
    // one that holds another goes first
    std::ranges::stable_sort(secrets_, [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });
}

void Cleaner::Learn(std::string_view text) {
    ForLines(text, [&](std::string_view line, bool) {
        for (const Span& s : NamesIn(line)) {
            std::string name(line.substr(s.at, s.size));
            if (OwnName(name) && std::ranges::find(names_, name) == names_.end()) names_.push_back(std::move(name));
        }
    });
}

std::string Cleaner::StandIn(const char* kind, const std::string& value) {
    std::string& out = stand_ins_[{kind, value}];
    if (out.empty()) out = "<" + std::string(kind) + "-" + std::to_string(++counts_[kind]) + ">";
    return out;
}

std::string Cleaner::CleanLine(std::string_view line) {
    constexpr std::string_view kScript = "Web server: running script ";
    if (const size_t at = line.find(kScript); at != std::string_view::npos) {
        return std::string(line.substr(0, at + kScript.size())) + "<script>";
    }
    // the names where the line gives them, however short
    std::string named(line);
    std::vector<Span> spans = NamesIn(line);
    std::ranges::sort(spans, std::greater{}, &Span::at);
    for (const Span& s : spans) {
        const std::string name(line.substr(s.at, s.size));
        if (OwnName(name)) named.replace(s.at, s.size, StandIn("profile", name));
    }
    // the rest anywhere, as whole words: one or two letters would take words apart
    std::vector<std::string> names = names_;
    std::ranges::stable_sort(names, std::greater{}, &std::string::size);
    for (const std::string& name : names) {
        if (name.size() < 3) continue;
        for (size_t at = named.find(name); at != std::string::npos; at = named.find(name, at + 1)) {
            const size_t end = at + name.size();
            if ((at > 0 && Alnum(named[at - 1])) || (end < named.size() && Alnum(named[end]))) continue;
            named.replace(at, name.size(), StandIn("profile", name));
        }
    }

    constexpr std::string_view kPico = "Stage Kit Pico ";
    std::string out;
    const std::string_view s = named;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '@') {
            const auto local = [](char c) { return Alnum(c) || std::string_view("._%+-").find(c) != std::string_view::npos; };
            size_t from = out.size(), end = i + 1;
            while (from > 0 && local(out[from - 1])) from--;
            while (end < s.size() && (Alnum(s[end]) || s[end] == '.' || s[end] == '-')) end++;
            while (end > i + 1 && s[end - 1] == '.') end--;
            const std::string_view domain = s.substr(i + 1, end - i - 1);
            const size_t dot = domain.rfind('.');
            if (from < out.size() && dot != std::string_view::npos && dot > 0 && domain.size() - dot > 2) {
                const std::string address = out.substr(from) + "@" + std::string(domain);
                out.resize(from);
                out += StandIn("email", address);
                i = end;
                continue;
            }
        }
        const bool starts = i == 0 || !Alnum(s[i - 1]);
        if (starts && (Hex(s[i]) || s[i] == ':')) {
            if (const size_t n = MacAt(s, i)) {
                std::string mac = Upper(s.substr(i, n));
                std::ranges::replace(mac, '-', ':');
                out += StandIn("mac", mac);
                i += n;
                continue;
            }
            if (const size_t n = Ipv6At(s, i)) {
                out += StandIn("ip", Upper(s.substr(i, n)));
                i += n;
                continue;
            }
            const bool prefixed = s.substr(i, 2) == "0x" || s.substr(i, 2) == "0X";
            if (const size_t at = prefixed ? i + 2 : i; Hex16At(s, at)) {
                const std::string id = Upper(s.substr(at, 16));
                // band3's first profile's, and the console's online and offline ones
                const bool looks = !prefixed && (id.starts_with("B13EBABE") || id.starts_with("0009") || id.starts_with("E000"));
                if (looks || std::ranges::find(xuids_, id) != xuids_.end()) {
                    out += StandIn("xuid", id);
                    i = at + 16;
                    continue;
                }
            }
            if (const size_t n = Digit(s[i]) ? Ipv4At(s, i) : 0) {
                const std::string ip(s.substr(i, n));
                out += ip.starts_with("127.") || ip == "0.0.0.0" ? ip : StandIn("ip", ip);
                i += n;
                continue;
            }
        }
        out += s[i++];
        if (out.ends_with(kPico)) {
            size_t end = i;
            while (end < s.size() && (Hex(s[end]) || s[end] == ':')) end++;
            if (end > i) out += "<pico>";
            i = end;
        }
    }
    return out;
}

std::string Cleaner::Clean(std::string_view text) {
    std::string whole(text);
    for (const auto& [name, value] : secrets_) {
        if (value.size() >= 4) ReplaceAll(whole, value, "<" + name + ">");
    }
    whole = issue_report::ScrubUserPaths(whole);
    std::string out;
    out.reserve(whole.size());
    ForLines(whole, [&](std::string_view line, bool ended) {
        out += CleanLine(line);
        if (ended) out += '\n';
    });
    return out;
}

bool PrivateSetting(std::string_view name) {
    constexpr std::string_view kPrivate[] = {"username",     "lastfm_user", "ha_mqtt_username", "ha_mqtt_host",
                                             "wifi_hotspot_name", "requests_bot_id", "requests_game_id"};
    if (std::ranges::find(kPrivate, name) != std::end(kPrivate)) return true;
    constexpr std::string_view kWords[] = {"password", "token", "secret", "webhook", "api_key", "session"};
    return std::ranges::any_of(kWords, [&](std::string_view word) { return name.find(word) != std::string_view::npos; });
}

std::string SettingsText(std::vector<SettingValue> settings) {
    std::ranges::sort(settings, {}, &SettingValue::name);
    std::string out;
    for (const SettingValue& s : settings) {
        if (s.value == s.default_value) continue;
        out += s.name + " = " + (PrivateSetting(s.name) ? std::string("(set)") : s.value) + "\n";
    }
    return out.empty() ? "(none)\n" : out;
}

std::string DescribeRun(const Run& run, std::string_view today) {
    const std::string_view started = run.started;
    if (started.size() < 16) return run.current ? "This one" : "An earlier one";
    const std::string time(started.substr(11, 5));
    if (run.current) return "This one, started at " + time;
    std::string out;
    if (started.substr(0, 10) == today) {
        out = "Today at " + time;
    } else {
        constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                           "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const int month = std::atoi(std::string(started.substr(5, 2)).c_str());
        const int day = std::atoi(std::string(started.substr(8, 2)).c_str());
        out = std::string(kMonths[std::clamp(month, 1, 12) - 1]) + " " + std::to_string(day) + " at " + time;
    }
    const auto from = Seconds(run.started), to = Seconds(run.ended);
    if (from && to && *to - *from >= 60) {
        const long long minutes = (*to - *from) / 60;
        out += ", for " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes");
    }
    if (!run.crash.empty()) out += ", crashed";
    return out;
}

int DefaultRun(const std::vector<Run>& runs, Opened from, std::string_view crash_id) {
    if (runs.empty()) return -1;
    for (size_t i = 0; i < runs.size() && !crash_id.empty(); i++) {
        if (runs[i].id == crash_id) return int(i);
    }
    if (from == Opened::kInGame) return 0;
    for (size_t i = 0; i < runs.size(); i++) {
        if (!runs[i].current) return int(i);
    }
    return 0;
}

crash_report::Kind KindOf(std::string_view report) {
    using crash_report::Kind;
    const auto has = [&](std::string_view part) { return report.find(part) != std::string_view::npos; };
    if (has("] unhandled exception") || has("signal ") || has("(SIG")) return Kind::kException;
    if (has("std::terminate")) return Kind::kTerminate;
    if (has("DRED") || has("device removed") || has("device was removed")) return Kind::kGpuHang;
    return Kind::kAbort;
}

namespace {

// a report's last trace, which is the one that ended the run
std::string_view LastTrace(std::string_view report) {
    constexpr std::string_view kStart = "[crash-trace] ";
    const size_t at = report.rfind(kStart);
    return at == std::string_view::npos ? report : report.substr(at + kStart.size());
}

}  // namespace

std::string CrashWord(std::string_view report) {
    const crash_report::Kind kind = KindOf(report);
    std::string word = crash_report::KindName(kind);
    if (kind != crash_report::Kind::kException) return word;
    std::string_view line = LastTrace(report);
    line = line.substr(0, line.find('\n'));
    std::string_view name;
    constexpr std::string_view kUnhandled = "unhandled exception: ";
    if (const size_t signal = line.find("(SIG"); signal != std::string_view::npos) {
        name = line.substr(signal + 1, line.find(')', signal) - signal - 1);
    } else if (line.starts_with(kUnhandled)) {
        name = line.substr(kUnhandled.size());
        name = name.substr(0, name.find(" (0x"));
    }
    if (name.empty() || name.size() > 40) return word;
    word.clear();
    for (const char c : name) {
        if (Alnum(c)) {
            word += char(std::tolower(static_cast<unsigned char>(c)));
        } else if (!word.empty() && word.back() != '-') {
            word += '-';
        }
    }
    while (word.ends_with('-')) word.pop_back();
    return word.empty() ? "exception" : word;
}

std::string Signature(std::string_view report) {
    constexpr size_t kFunctions = 3, kAtLeast = 2;
    if (KindOf(report) == crash_report::Kind::kGpuHang) return {};
    std::vector<std::string> functions;
    ForLines(LastTrace(report), [&](std::string_view line, bool) {
        // "  #03 guest 0x82803F00 (band3.exe+0x30E1C49)"
        constexpr std::string_view kStart = "  #", kGuest = "guest 0x", kIn = " (fn+";
        if (functions.size() == kFunctions || !line.starts_with(kStart)) return;
        const size_t space = line.find(' ', kStart.size());
        if (space == std::string_view::npos) return;
        line.remove_prefix(space + 1);
        if (line.starts_with(kGuest)) {
            const std::string_view address = line.substr(kGuest.size(), 8);
            if (address.size() == 8 && std::ranges::all_of(address, Hex)) functions.push_back(Upper(address));
            return;
        }
        // "  #02 band3.exe+0x3B2D03 (fn+0x53 of 0x1A4)": not by its place in the module
        const size_t in = line.find(kIn), plus = line.find('+');
        if (in == std::string_view::npos || plus > in) return;
        const size_t end = line.find(')', in);
        if (end == std::string_view::npos) return;
        // FNV-1a
        uint32_t hash = 2166136261u;
        for (const std::string_view part : {line.substr(0, plus), line.substr(in, end - in)}) {
            for (const char c : part) hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
        }
        // the game's code isn't at F0000000
        char text[16];
        std::snprintf(text, sizeof(text), "F%07X", hash & 0x0FFFFFFF);
        functions.emplace_back(text);
    });
    if (functions.size() < kAtLeast) return {};
    functions.resize(kFunctions, "00000000");
    std::string out = CrashWord(report);
    for (const std::string& f : functions) out += ":" + f;
    return out;
}

std::string InfoJson(const Info& info) {
    std::string out = "{\"format\":1";
    const std::pair<const char*, const std::string*> fields[] = {
        {"id", &info.id},       {"what", &info.what}, {"contact", &info.contact},   {"build", &info.build},
        {"os", &info.os},       {"renderer", &info.renderer}, {"gpu", &info.gpu},   {"from", &info.from},
        {"run", &info.run},     {"crash", &info.crash},       {"signature", &info.signature},
    };
    for (const auto& [name, value] : fields) {
        if (!value->empty()) out += std::string(",\"") + name + "\":" + http::JsonString(*value);
    }
    return out + "}\n";
}

std::string NewId() {
    std::random_device random;
    std::string out;
    for (int i = 0; i < 4; i++) {
        char part[16];
        std::snprintf(part, sizeof(part), "%08x", static_cast<unsigned>(random()));
        out += part;
    }
    return out;
}

}  // namespace band3::bug_report
