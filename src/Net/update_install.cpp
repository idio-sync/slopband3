#include "update_install.h"

#include <algorithm>
#include <set>
#include <sstream>
#include <toml++/toml.hpp>
#include "json.h"
#include "update_release.h"

namespace band3::update {

namespace {

constexpr std::string_view kTop = "band3/";
constexpr std::string_view kDigestPrefix = "sha256:";
// downloaded as it is, so only ever from GitHub
constexpr std::string_view kDownloadHost = "https://github.com/";

bool IsLowerHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// a name Windows takes for a device whatever its folder or extension: CON,
// PRN, AUX, NUL, COM1-COM9 or LPT1-LPT9 before the first dot (or the end),
// spaces before the dot ignored as Windows ignores them
bool IsDeviceName(std::string_view part) {
    std::string_view stem = part.substr(0, part.find('.'));
    while (stem.ends_with(' ')) stem.remove_suffix(1);
    std::string lower(stem);
    std::ranges::transform(lower, lower.begin(), Lower);
    if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul") return true;
    return lower.size() == 4 && (lower.starts_with("com") || lower.starts_with("lpt")) && lower[3] >= '1' &&
           lower[3] <= '9';
}

// a path relative to band3's folder that names a file in it or below it, and
// nothing else, on Windows and on Linux: for update/swap.toml, whose moves go
// to and from update/
bool IsSafeRelative(std::string_view path) {
    if (path.empty()) return false;
    for (const char c : path) {
        const auto u = static_cast<unsigned char>(c);
        // a backslash is a separator on Windows, and a colon a drive or a stream
        if (u < 0x20 || u == 0x7f || c == '\\' || c == ':') return false;
    }
    size_t start = 0;
    while (true) {
        const size_t slash = path.find('/', start);
        const std::string_view part = path.substr(start, slash == std::string_view::npos ? path.npos : slash - start);
        // empty is a leading slash (absolute), a doubled one, or a trailing one
        // (a directory). Windows drops a trailing dot or space, which would
        // make another name for the same file
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') return false;
        if (IsDeviceName(part)) return false;
        if (slash == std::string_view::npos) return true;
        start = slash + 1;
    }
}

// IsSafeRelative, and not the player's: band3.toml (and band3.toml.bak, or
// any band3.toml...), band3_config.ini, or anything in logs/, assets/,
// update/, cache/ or screenshots/ beside the executable, in any case. For
// what a build's zip and files.txt may name.
bool IsInstallable(std::string_view path) {
    if (!IsSafeRelative(path)) return false;
    std::string top(path.substr(0, path.find('/')));
    std::ranges::transform(top, top.begin(), Lower);
    if (top == "logs" || top == "assets" || top == "update" || top == "cache" || top == "screenshots") return false;
    if (top.size() == path.size() && (top.starts_with("band3.toml") || top == "band3_config.ini")) return false;
    return true;
}

// nullopt when `text` isn't TOML
std::optional<toml::table> ParseToml(std::string_view text) {
#if TOML_EXCEPTIONS
    try {
        return toml::parse(text);
    } catch (const toml::parse_error&) {
        return std::nullopt;
    }
#else
    auto result = toml::parse(text);
    if (!result) return std::nullopt;
    return std::move(result).table();
#endif
}

std::string Format(std::string_view comment, const toml::table& table) {
    std::ostringstream out;
    out << comment << toml::toml_formatter{table, toml::format_flags::none} << "\n";
    return out.str();
}

}

std::optional<Asset> PickAsset(std::string_view release_json, std::string_view build) {
    const auto reply = json::Parse(release_json);
    if (!reply || !reply->IsObject()) return std::nullopt;
    const auto zip = ZipName((*reply)["tag_name"].Text(), build);
    if (!zip) return std::nullopt;
    for (const json::Value& asset : (*reply)["assets"].Items()) {
        if (asset["name"].Text() != *zip) continue;
        std::string digest = asset["digest"].Text();
        if (!digest.starts_with(kDigestPrefix)) return std::nullopt;
        digest.erase(0, kDigestPrefix.size());
        std::ranges::transform(digest, digest.begin(), Lower);
        if (digest.size() != 64 || !std::ranges::all_of(digest, IsLowerHex)) return std::nullopt;
        std::string url = asset["browser_download_url"].Text();
        if (!url.starts_with(kDownloadHost)) return std::nullopt;
        const double size = asset["size"].Number(-1);
        if (!(size > 0) || size != static_cast<double>(static_cast<int64_t>(size))) return std::nullopt;
        return Asset{.name = *zip, .url = std::move(url), .sha256 = std::move(digest), .size = static_cast<int64_t>(size)};
    }
    return std::nullopt;
}

std::optional<std::string> SafeEntry(std::string_view zip_path) {
    if (!zip_path.starts_with(kTop)) return std::nullopt;
    zip_path.remove_prefix(kTop.size());
    if (!IsInstallable(zip_path)) return std::nullopt;
    return std::string(zip_path);
}

std::optional<std::vector<std::string>> ParseFileList(std::string_view files_txt) {
    std::vector<std::string> out;
    std::set<std::string, std::less<>> seen;
    while (!files_txt.empty()) {
        const size_t newline = files_txt.find('\n');
        std::string_view line = files_txt.substr(0, newline);
        files_txt.remove_prefix(newline == std::string_view::npos ? files_txt.size() : newline + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.empty()) continue;
        if (!IsInstallable(line)) return std::nullopt;
        if (seen.insert(std::string(line)).second) out.emplace_back(line);
    }
    return out;
}

std::vector<std::string> LegacyFileList(const std::vector<std::string>& existing, bool windows) {
    std::vector<std::string> out;
    for (const std::string& path : existing) {
        if (!IsSafeRelative(path)) continue;
        bool packaged = false;
        if (path.starts_with("licenses/")) {
            packaged = true;
        } else if (path.find('/') == std::string::npos) {
            if (path == "README.txt" || path == "LICENSE.md" || path == "settings-reference.md") {
                packaged = true;
            } else if (windows) {
                std::string lower = path;
                std::ranges::transform(lower, lower.begin(), Lower);
                packaged = lower == "band3.exe" || lower.ends_with(".dll");
            } else {
                packaged = path == "band3" || path.ends_with(".so") || path.find(".so.") != std::string::npos ||
                           path.ends_with(".dylib");
            }
        }
        if (packaged) out.push_back(path);
    }
    return out;
}

SwapPlan PlanSwap(const std::vector<std::string>& old_files, const std::vector<std::string>& new_files,
                  const std::function<bool(const std::string&)>& exists) {
    SwapPlan plan;
    const std::set<std::string, std::less<>> incoming(new_files.begin(), new_files.end());
    std::set<std::string, std::less<>> moved_in, moved_out;
    for (const std::string& f : new_files) {
        if (moved_in.insert(f).second) plan.move_in.push_back(f);
    }
    for (const std::string& f : new_files) {
        if (!moved_out.contains(f) && exists(f)) {
            moved_out.insert(f);
            plan.move_out.push_back(f);
        }
    }
    for (const std::string& f : old_files) {
        if (!incoming.contains(f) && !moved_out.contains(f) && exists(f)) {
            moved_out.insert(f);
            plan.move_out.push_back(f);
        }
    }
    return plan;
}

std::optional<std::string> CommitOfReadme(std::string_view readme) {
    constexpr std::string_view kStart = "band3 ";
    if (!readme.starts_with(kStart)) return std::nullopt;
    readme.remove_prefix(kStart.size());
    const size_t digits = static_cast<size_t>(std::ranges::find_if_not(readme, IsLowerHex) - readme.begin());
    if (digits < 7) return std::nullopt;
    if (digits < readme.size()) {
        const char after = readme[digits];
        if (after != ':' && after != ' ' && after != '\r' && after != '\n') return std::nullopt;
    }
    return std::string(readme.substr(0, digits));
}

std::string WriteState(const State& state) {
    const toml::table table{
        {"previous", state.previous},
        {"current", state.current},
        {"date", state.date},
        {"complete", state.complete},
    };
    return Format("# band3's last update, written by band3: update/previous/ holds the\n"
                  "# previous build, which Settings > Game can go back to.\n",
                  table);
}

std::optional<State> ReadState(std::string_view text) {
    const auto table = ParseToml(text);
    if (!table) return std::nullopt;
    return State{
        .previous = (*table)["previous"].value<std::string>().value_or(""),
        .current = (*table)["current"].value<std::string>().value_or(""),
        .date = (*table)["date"].value<std::string>().value_or(""),
        .complete = (*table)["complete"].value<bool>().value_or(false),
    };
}

bool CanGoBack(const std::optional<State>& state) {
    return state && state->complete && state->previous.size() >= 7 && std::ranges::all_of(state->previous, IsLowerHex);
}

std::string WriteJournal(const std::vector<Move>& moves) {
    toml::array list;
    for (const Move& m : moves) {
        toml::table move{{"from", m.from}, {"to", m.to}};
        if (!m.keep.empty()) move.insert("keep", m.keep);
        list.push_back(std::move(move));
    }
    const toml::table table{{"move", std::move(list)}};
    return Format("# an update band3 was installing, written by band3: each move is a rename\n"
                  "# within band3's folder, in order. If band3 starts and finds this, it\n"
                  "# undoes the moves that were made.\n",
                  table);
}

std::optional<std::vector<Move>> ReadJournal(std::string_view text) {
    const auto table = ParseToml(text);
    if (!table) return std::nullopt;
    std::vector<Move> out;
    const toml::node_view list = (*table)["move"];
    if (!list) return out;
    const toml::array* items = list.as_array();
    if (!items) return std::nullopt;
    for (const toml::node& item : *items) {
        const toml::table* move = item.as_table();
        if (!move) return std::nullopt;
        auto from = (*move)["from"].value<std::string>();
        auto to = (*move)["to"].value<std::string>();
        if (!from || !to || !IsSafeRelative(*from) || !IsSafeRelative(*to)) return std::nullopt;
        std::string keep;
        if (const toml::node_view k = (*move)["keep"]) {
            const auto text = k.value<std::string>();
            if (!text || !IsSafeRelative(*text)) return std::nullopt;
            keep = *text;
        }
        out.push_back(Move{std::move(*from), std::move(*to), std::move(keep)});
    }
    return out;
}

bool MayInstall(std::string_view build_name, bool built_for_x86_64_v2) {
    return !built_for_x86_64_v2 || build_name.find("v2") != std::string_view::npos;
}

}
