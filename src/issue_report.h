#pragma once

#include <cctype>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "src/crash_report.h"

// The GitHub issues band3 offers the player to file: a crash, from the next
// start's notice (crash_trace's ShowLastCrashNotice), and any other bug, from
// the launcher's menu and the pause menu. Each is a link to the repository's
// new-issue page with one of its issue forms (.github/ISSUE_TEMPLATE) partly
// filled in, which the Report a Bug screen (Launcher/ui/report_screen.h) opens
// beside the zip it made, so nothing reaches GitHub until the player submits it
// themselves. Kept to plain
// data so the unit tests can check it.

namespace band3::issue_report {

// where a build that doesn't know its repository (update::Repo) reports to
inline constexpr std::string_view kDefaultRepo = "idio-sync/slopband3";

// `repo` (update::Repo()), or kDefaultRepo when the build doesn't know one
inline std::string_view RepoOr(std::string_view repo) { return repo.empty() ? kDefaultRepo : repo; }

// a link no longer than this: GitHub turns away much longer ones
inline constexpr size_t kMaxUrl = 8000;

// the system band3 was built for, as the issue says it
inline constexpr std::string_view kOs =
#if defined(_WIN32)
    "Windows";
#elif defined(__APPLE__)
    "macOS";
#else
    "Linux";
#endif

// percent-encoded for a query value: all but A-Z a-z 0-9 - . _ ~
inline std::string Encode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) || c == '-' || c == '.' || c == '_' || c == '~') {
            out += c;
        } else {
            out += '%';
            out += kHex[byte >> 4];
            out += kHex[byte & 15];
        }
    }
    return out;
}

// as much of `text` as takes up to `max` characters percent-encoded, cut
// between characters
inline std::string FitEncoded(std::string_view text, size_t max) {
    size_t used = 0, at = 0;
    while (at < text.size()) {
        size_t end = at + 1;
        while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) end++;
        used += Encode(text.substr(at, end - at)).size();
        if (used > max) break;
        at = end;
    }
    return std::string(text.substr(0, at));
}

// the player's account name out of the paths in `text`:
// "C:\Users\Sam\band3" -> "C:\Users\<user>\band3", "/home/sam/" -> "/home/<user>/"
inline std::string ScrubUserPaths(std::string_view text) {
    const auto is_sep = [](char c) { return c == '\\' || c == '/'; };
    const auto lower = [](char c) { return char(std::tolower(static_cast<unsigned char>(c))); };
    std::string out;
    size_t at = 0;
    while (at < text.size()) {
        bool scrubbed = false;
        if (is_sep(text[at])) {
            for (const std::string_view home : {std::string_view("users"), std::string_view("home")}) {
                const size_t name = at + 1 + home.size() + 1;
                if (name > text.size() || !is_sep(text[name - 1])) continue;
                bool match = true;
                for (size_t i = 0; i < home.size() && match; i++) match = lower(text[at + 1 + i]) == home[i];
                if (!match) continue;
                size_t end = name;
                // a script's "C:\\Users\\Sam" has each separator twice
                while (end < text.size() && is_sep(text[end])) end++;
                const size_t account = end;
                while (end < text.size() && !is_sep(text[end]) && text[end] != '\n' && text[end] != '\r' &&
                       text[end] != '"' && text[end] != '\'') {
                    end++;
                }
                if (end == account) continue;
                out.append(text.substr(at, account - at));
                out += "<user>";
                at = end;
                scrubbed = true;
                break;
            }
        }
        if (!scrubbed) out += text[at++];
    }
    return out;
}

// one of an issue form's fields, by its id, and what it starts with
struct Field {
    std::string id;
    std::string value;
};

// the new-issue page for `repo` ("owner/name") with its `form` (the file in
// .github/ISSUE_TEMPLATE) and `title`, `fields` filled in. The last field is
// cut at a line's end, with a note saying so, to keep the link within kMaxUrl.
inline std::string IssueUrl(std::string_view repo, std::string_view form, std::string_view title,
                            const std::vector<Field>& fields) {
    std::string url = "https://github.com/" + std::string(repo) + "/issues/new?template=" + Encode(form);
    if (!title.empty()) url += "&title=" + Encode(title);
    for (size_t i = 0; i + 1 < fields.size(); i++) {
        url += "&" + Encode(fields[i].id) + "=" + Encode(fields[i].value);
    }
    if (fields.empty()) return url;
    const Field& last = fields.back();
    url += "&" + Encode(last.id) + "=";
    const std::string whole = Encode(last.value);
    if (url.size() + whole.size() <= kMaxUrl) return url + whole;
    const std::string note = Encode("\n[cut short: the rest is in the attached files]");
    // whole lines, as many as fit beside the note
    std::string kept;
    std::string_view rest = last.value;
    while (!rest.empty()) {
        const size_t end = rest.find('\n');
        const std::string line = Encode(rest.substr(0, end == std::string_view::npos ? rest.size() : end + 1));
        if (url.size() + kept.size() + line.size() + note.size() > kMaxUrl) break;
        kept += line;
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
    }
    return url + kept + note;
}

// both forms' fields: what happened, in the player's words (half the link at
// most: the zip has the rest), then the details
inline std::vector<Field> WithWhat(std::string_view what, std::string details) {
    std::vector<Field> fields;
    if (!what.empty()) fields.push_back({"what-happened", FitEncoded(what, kMaxUrl / 2)});
    fields.push_back({"details", std::move(details)});
    return fields;
}

// a crash's kind, as the issue's title says it
inline std::string_view KindTitle(crash_report::Kind kind) {
    switch (kind) {
        case crash_report::Kind::kGpuHang: return "the graphics card stopped responding";
        case crash_report::Kind::kTerminate: return "an uncaught C++ exception";
        case crash_report::Kind::kException: return "an unhandled exception";
        case crash_report::Kind::kAbort: break;
    }
    return "abort()";
}

// the crash form (crash.yml) for the run `crash` tells of: its title names the
// kind and build; its details give the report's name and as much of `report`
// (the report file's text) as fits, user paths scrubbed
inline std::string CrashUrl(std::string_view repo, const crash_report::LastCrash& crash,
                            std::string_view report, std::string_view what = {}) {
    std::string title = "Crash: " + std::string(KindTitle(crash.kind));
    if (!crash.build.empty()) title += " (" + crash.build + ")";
    // the report's name, not where it is
    const size_t slash = crash.report.find_last_of("\\/");
    const std::string name = slash == std::string::npos ? crash.report : crash.report.substr(slash + 1);
    std::string details = "OS: " + std::string(kOs) + "\nKind: " + crash_report::KindName(crash.kind) +
                          "\nReport: " + name + "\n\n" + std::string(report);
    return IssueUrl(repo, "crash.yml", title, WithWhat(what, ScrubUserPaths(details)));
}

// what a bug report says about the setup it happened on; "" for unknown
struct Setup {
    std::string build;     // band3::BuildTag()
    std::string renderer;  // the renderer setting
    std::string gpu;       // the Direct3D 12 device's adapter
    std::string where;     // what it was reported from: "launcher", "pause menu"
};

// it as text, a line each
inline std::string SetupText(const Setup& setup) {
    const auto line = [](std::string_view name, const std::string& value) {
        return std::string(name) + ": " + (value.empty() ? std::string("unknown") : value) + "\n";
    };
    std::string details = line("Build", setup.build) + line("OS", std::string(kOs)) +
                          line("Renderer", setup.renderer);
    if (!setup.gpu.empty()) details += line("GPU", setup.gpu);
    if (!setup.where.empty()) details += line("Reported from", setup.where);
    return ScrubUserPaths(details);
}

// the bug form (bug.yml), its details filled in from `setup` and, when the
// player has said, what happened
inline std::string BugUrl(std::string_view repo, const Setup& setup, std::string_view what = {}) {
    return IssueUrl(repo, "bug.yml", "", WithWhat(what, SetupText(setup)));
}

}  // namespace band3::issue_report
