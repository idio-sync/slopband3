#include "clonehero_songs.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include "package_scan.h"
#include "src/Net/json.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace band3::content::clonehero {

namespace fs = std::filesystem;

namespace {

std::string Utf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

fs::path FromUtf8(std::string_view s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string LowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return out;
}

void AppendJsonString(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", unsigned(c));
                    out += buf;
                } else {
                    out.push_back(char(c));
                }
                break;
        }
    }
    out.push_back('"');
}

std::optional<std::string> ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string WriteTextAtomic(const fs::path& path, std::string_view content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return "couldn't make " + Utf8(path.parent_path()) + ": " + ec.message();
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return "couldn't write " + Utf8(tmp);
        out.write(content.data(), std::streamsize(content.size()));
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            return "couldn't write " + Utf8(tmp);
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        std::error_code rm;
        fs::remove(tmp, rm);
        return "couldn't replace " + Utf8(path) + ": " + ec.message();
    }
    return {};
}

int64_t UnixSeconds(fs::file_time_type time) {
#ifdef _LIBCPP_VERSION
    const auto system_time = std::chrono::file_clock::to_sys(time);
#else
    const auto system_time = std::chrono::clock_cast<std::chrono::system_clock>(time);
#endif
    return std::chrono::floor<std::chrono::seconds>(system_time.time_since_epoch()).count();
}

// a folder's or file's name that makes it left out, as a package in its place would be
bool LeftAside(const fs::path& path) { return IsSetAside(path); }

// the path as compared: lexically normal, without a trailing separator, and
// (on Windows, whose file systems mostly ignore case) in lower case
std::string Comparable(const fs::path& p) {
    fs::path n = p.lexically_normal();
    std::string s = Utf8(n);
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) s.pop_back();
#ifdef _WIN32
    std::replace(s.begin(), s.end(), '/', '\\');
    s = LowerAscii(s);
#endif
    return s;
}

bool IsUnder(const std::string& child, const std::string& root) {
    if (root.empty() || child.size() < root.size()) return false;
    if (child.compare(0, root.size(), root) != 0) return false;
    if (child.size() == root.size()) return true;
    const char next = child[root.size()];
    const char last = root.back();
    return next == '/' || next == '\\' || last == '/' || last == '\\';
}

bool IsSng(const fs::path& path) { return LowerAscii(Utf8(path.extension())) == ".sng"; }

struct FolderFind {
    std::vector<FoundSong> songs;
    std::vector<std::string> problems;
};

// one folder and its subfolders, a folder at a time (as package_scan.cpp's
// ScanFolder, so one folder that can't be listed doesn't end the walk)
FolderFind FindInFolder(const fs::path& folder, const std::string& exclude) {
    FolderFind out;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return out;
    if (!exclude.empty() && IsUnder(Comparable(folder), exclude)) return out;
    std::vector<fs::path> dirs{folder};
    while (!dirs.empty()) {
        const fs::path dir = std::move(dirs.back());
        dirs.pop_back();
        fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
        if (ec) {
            out.problems.push_back(Utf8(dir) + ": " + ec.message());
            continue;
        }
        std::vector<std::string> names;
        uint64_t size = 0;
        int64_t mtime = 0;
        std::vector<fs::path> subdirs;
        for (; it != fs::directory_iterator(); it.increment(ec)) {
            if (ec) break;
            const fs::directory_entry& entry = *it;
            std::error_code e;
            const auto type = entry.symlink_status(e).type();
            if (type == fs::file_type::directory) {
                if (LeftAside(entry.path())) continue;
                if (!exclude.empty() && IsUnder(Comparable(entry.path()), exclude)) continue;
                subdirs.push_back(entry.path());
                continue;
            }
            if (type != fs::file_type::regular) continue;
            const uintmax_t file_size = entry.file_size(e);
            if (e) continue;
            const auto time = entry.last_write_time(e);
            const int64_t file_mtime = e ? 0 : UnixSeconds(time);
            names.push_back(Utf8(entry.path().filename()));
            size += file_size;
            mtime = std::max(mtime, file_mtime);
            if (IsSng(entry.path()) && !LeftAside(entry.path())) {
                out.songs.push_back({entry.path(), SourceKind::kSng, uint64_t(file_size), file_mtime});
            }
        }
        if (ec) {
            out.problems.push_back(Utf8(dir) + ": " + ec.message());
            ec.clear();
        }
        if (IsSongFolderListing(names)) out.songs.push_back({dir, SourceKind::kFolder, size, mtime});
        // in name order, so the walk doesn't depend on the order the file system lists
        std::sort(subdirs.begin(), subdirs.end(), std::greater<>());
        for (auto& sub : subdirs) dirs.push_back(std::move(sub));
    }
    return out;
}

std::optional<SourceKind> ParseKind(std::string_view text) {
    if (text == "folder") return SourceKind::kFolder;
    if (text == "sng") return SourceKind::kSng;
    return std::nullopt;
}

uint64_t ToU64(double d) { return d > 0 ? uint64_t(d) : 0; }

}  // namespace

fs::path Folder(const fs::path& user_data) { return user_data / "imports" / "clonehero"; }
fs::path SongsFolder(const fs::path& user_data) { return Folder(user_data) / "songs"; }
fs::path ManifestPath(const fs::path& user_data) { return Folder(user_data) / "clonehero_manifest.json"; }
fs::path SettingsPath(const fs::path& user_data) { return Folder(user_data) / "settings.json"; }
fs::path RequestPath(const fs::path& user_data) { return Folder(user_data) / "songs_request.json"; }
fs::path SkipSongsPath(const fs::path& user_data) { return Folder(user_data) / "skip_songs.json"; }

std::string_view KindName(SourceKind kind) { return kind == SourceKind::kSng ? "sng" : "folder"; }

std::string SourceKey(const fs::path& source) { return Utf8(source); }
fs::path SourcePath(std::string_view key) { return FromUtf8(key); }

bool IsSongFolderListing(const std::vector<std::string>& names) {
    bool ini = false, chart = false;
    for (const std::string& name : names) {
        const std::string lower = LowerAscii(name);
        if (lower == "song.ini") ini = true;
        // as the converter's find_chart (tools/content_import/clonehero/__init__.py)
        if (lower == "notes.mid" || lower == "notes.midi" || lower.ends_with(".chart")) chart = true;
    }
    return ini && chart;
}

std::optional<FoundSong> ReadSource(const fs::path& source, SourceKind kind) {
    std::error_code ec;
    if (kind == SourceKind::kSng) {
        if (!fs::is_regular_file(source, ec)) return std::nullopt;
        const uintmax_t size = fs::file_size(source, ec);
        if (ec) return std::nullopt;
        const auto time = fs::last_write_time(source, ec);
        if (ec) return std::nullopt;
        return FoundSong{source, kind, uint64_t(size), UnixSeconds(time)};
    }
    if (!fs::is_directory(source, ec)) return std::nullopt;
    fs::directory_iterator it(source, fs::directory_options::skip_permission_denied, ec);
    if (ec) return std::nullopt;
    FoundSong song{source, kind, 0, 0};
    std::vector<std::string> names;
    for (; it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) return std::nullopt;
        std::error_code e;
        if (it->symlink_status(e).type() != fs::file_type::regular) continue;
        const uintmax_t size = it->file_size(e);
        if (e) continue;
        const auto time = it->last_write_time(e);
        names.push_back(Utf8(it->path().filename()));
        song.size += size;
        if (!e) song.mtime = std::max(song.mtime, UnixSeconds(time));
    }
    if (!IsSongFolderListing(names)) return std::nullopt;
    return song;
}

std::vector<FoundSong> FindSongs(const std::vector<fs::path>& folders, const fs::path& exclude_root,
                                 std::vector<std::string>* problems) {
    const std::string exclude = exclude_root.empty() ? std::string() : Comparable(exclude_root);
    // a thread a folder, so a slow network folder doesn't hold up a local one
    std::vector<FolderFind> finds(folders.size());
    {
        std::vector<std::thread> threads;
        for (size_t i = 0; i < folders.size(); i++) {
            threads.emplace_back([&, i] { finds[i] = FindInFolder(folders[i], exclude); });
        }
        for (auto& thread : threads) thread.join();
    }
    std::vector<FoundSong> out;
    std::set<std::string> seen;
    for (auto& find : finds) {
        for (auto& song : find.songs) {
            if (seen.insert(Comparable(song.source)).second) out.push_back(std::move(song));
        }
        if (problems) problems->insert(problems->end(), find.problems.begin(), find.problems.end());
    }
    std::sort(out.begin(), out.end(), [](const FoundSong& a, const FoundSong& b) { return a.source < b.source; });
    return out;
}

std::optional<Manifest> ParseManifest(std::string_view json) {
    const auto parsed = band3::json::Parse(json);
    if (!parsed || !parsed->IsObject()) return std::nullopt;
    const auto& root = *parsed;
    if (int(root["schema_version"].Number(0)) != kSchemaVersion) return std::nullopt;
    Manifest m;
    m.recipe_version = int(root["recipe_version"].Number(0));
    for (const auto& [key, val] : root["songs"].Members()) {
        if (!val.IsObject() || key.empty()) continue;
        const auto kind = ParseKind(val["kind"].Text());
        if (!kind) continue;
        ManifestEntry e;
        e.kind = *kind;
        e.size = ToU64(val["size"].Number(0));
        e.mtime = int64_t(val["mtime"].Number(0));
        e.status = val["status"].Text();
        e.reason = val["reason"].Text();
        e.shortname = val["shortname"].Text();
        e.song_id = int64_t(val["song_id"].Number(0));
        e.package = val["package"].Text();
        e.sha256 = val["sha256"].Text();
        e.recipe_version = int(val["recipe_version"].Number(0));
        e.name = val["name"].Text();
        e.artist = val["artist"].Text();
        m.songs[key] = std::move(e);
    }
    return m;
}

std::string FormatManifest(const Manifest& m) {
    std::string out = "{\"schema_version\":" + std::to_string(kSchemaVersion) +
                      ",\"recipe_version\":" + std::to_string(m.recipe_version) + ",\"songs\":{";
    bool first = true;
    for (const auto& [key, e] : m.songs) {
        if (!first) out.push_back(',');
        first = false;
        AppendJsonString(out, key);
        out += ":{\"kind\":";
        AppendJsonString(out, KindName(e.kind));
        out += ",\"size\":" + std::to_string(e.size);
        out += ",\"mtime\":" + std::to_string(e.mtime);
        out += ",\"status\":";
        AppendJsonString(out, e.status);
        out += ",\"reason\":";
        AppendJsonString(out, e.reason);
        out += ",\"shortname\":";
        AppendJsonString(out, e.shortname);
        out += ",\"song_id\":" + std::to_string(e.song_id);
        out += ",\"package\":";
        AppendJsonString(out, e.package);
        out += ",\"sha256\":";
        AppendJsonString(out, e.sha256);
        out += ",\"recipe_version\":" + std::to_string(e.recipe_version);
        out += ",\"name\":";
        AppendJsonString(out, e.name);
        out += ",\"artist\":";
        AppendJsonString(out, e.artist);
        out.push_back('}');
    }
    out += "}}\n";
    return out;
}

Manifest ReadManifest(const fs::path& user_data) {
    bool ok = false;
    return ReadManifest(user_data, &ok);
}

Manifest ReadManifest(const fs::path& user_data, bool* read_ok) {
    *read_ok = false;
    if (user_data.empty()) return {};
    std::error_code ec;
    const fs::path path = ManifestPath(user_data);
    if (!fs::exists(path, ec)) {
        *read_ok = !ec;
        return {};
    }
    const auto text = ReadText(path);
    if (!text) return {};
    auto parsed = ParseManifest(*text);
    if (!parsed) return {};
    *read_ok = true;
    return std::move(*parsed);
}

std::string WriteManifest(const fs::path& user_data, const Manifest& manifest) {
    return WriteTextAtomic(ManifestPath(user_data), FormatManifest(manifest));
}

fs::path PackagePath(const fs::path& user_data, const ManifestEntry& entry) {
    const std::string_view rel = entry.package;
    // exactly songs/<name>, with nothing that climbs out or names another drive
    constexpr std::string_view kPrefix = "songs/";
    if (!rel.starts_with(kPrefix)) return {};
    const std::string_view name = rel.substr(kPrefix.size());
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != std::string_view::npos) {
        return {};
    }
    return SongsFolder(user_data) / FromUtf8(name);
}

bool IsUpToDate(const ManifestEntry& entry, const FoundSong& song, const fs::path& user_data) {
    if (entry.kind != song.kind || entry.size != song.size || entry.mtime != song.mtime ||
        entry.recipe_version != kCloneHeroRecipeVersion) {
        return false;
    }
    if (entry.status == "built") return PackageKept(user_data, entry);
    // a skipped song (its id another song's) is looked at again every run: the
    // other song may be gone
    return entry.status == "failed";
}

bool PackageKept(const fs::path& user_data, const ManifestEntry& entry) {
    const fs::path package = PackagePath(user_data, entry);
    if (package.empty()) return false;
    std::error_code ec;
    if (fs::is_regular_file(package, ec)) return true;
    for (const std::string_view suffix : {kSetAsideSuffix, kSetAsideRequestSuffix}) {
        fs::path aside = package;
        aside += suffix;
        if (fs::is_regular_file(aside, ec)) return true;
    }
    return false;
}

std::string FormatSongsJson(const std::vector<FoundSong>& songs) {
    std::string out = "{\"schema_version\":" + std::to_string(kSchemaVersion) + ",\"songs\":[";
    for (size_t i = 0; i < songs.size(); i++) {
        if (i) out.push_back(',');
        out += "{\"source\":";
        AppendJsonString(out, SourceKey(songs[i].source));
        out += ",\"kind\":";
        AppendJsonString(out, KindName(songs[i].kind));
        out += ",\"size\":" + std::to_string(songs[i].size);
        out += ",\"mtime\":" + std::to_string(songs[i].mtime);
        out.push_back('}');
    }
    out += "]}\n";
    return out;
}

ConversionPlan PlanConversion(const std::vector<FoundSong>& found, const Manifest& manifest,
                              const fs::path& user_data) {
    ConversionPlan plan;
    for (const FoundSong& song : found) {
        const auto it = manifest.songs.find(SourceKey(song.source));
        if (it == manifest.songs.end()) {
            plan.convert.push_back(song);
            continue;
        }
        if (IsUpToDate(it->second, song, user_data)) {
            plan.up_to_date++;
            continue;
        }
        const fs::path package = it->second.status == "built" ? PackagePath(user_data, it->second) : fs::path();
        std::error_code ec;
        if (!package.empty() && fs::is_regular_file(package, ec)) {
            plan.next_start.push_back(song);
        } else {
            plan.convert.push_back(song);
        }
    }
    return plan;
}

std::optional<Settings> ParseSettings(std::string_view json) {
    const auto parsed = band3::json::Parse(json);
    if (!parsed || !parsed->IsObject()) return std::nullopt;
    const auto& root = *parsed;
    Settings s;
    s.paused = root["paused"].Bool(false);
    const std::string consent = root["runtime_download"].Text();
    s.consent = consent == "yes" ? Consent::kYes : consent == "no" ? Consent::kNo : Consent::kUnasked;
    s.rebuild_pending = root["rebuild_pending"].Bool(false);
    return s;
}

std::string FormatSettings(const Settings& s) {
    std::string out = "{\"schema_version\":" + std::to_string(kSchemaVersion);
    out += ",\"paused\":";
    out += s.paused ? "true" : "false";
    out += ",\"runtime_download\":";
    AppendJsonString(out, s.consent == Consent::kYes ? "yes" : s.consent == Consent::kNo ? "no" : "");
    out += ",\"rebuild_pending\":";
    out += s.rebuild_pending ? "true" : "false";
    out += "}\n";
    return out;
}

Settings ReadSettings(const fs::path& user_data) {
    if (user_data.empty()) return {};
    const auto text = ReadText(SettingsPath(user_data));
    if (!text) return {};
    return ParseSettings(*text).value_or(Settings{});
}

std::string WriteSettings(const fs::path& user_data, const Settings& settings) {
    if (user_data.empty()) return "no user data folder";
    return WriteTextAtomic(SettingsPath(user_data), FormatSettings(settings));
}

StartupPlan PlanStartup(const Manifest& manifest, const std::vector<fs::path>& content_folders,
                        bool converting, bool rebuild_all) {
    StartupPlan plan;
    plan.rebuild_all = rebuild_all;
    if (rebuild_all) {
        for (const auto& [key, entry] : manifest.songs) plan.drop.push_back(key);
        return plan;
    }
    std::vector<std::pair<std::string, fs::path>> roots;
    for (const fs::path& folder : content_folders) roots.emplace_back(Comparable(folder), folder);
    for (const auto& [key, entry] : manifest.songs) {
        const fs::path source = SourcePath(key);
        const std::string comparable = Comparable(source);
        const fs::path* root = nullptr;
        for (const auto& [text, folder] : roots) {
            if (IsUnder(comparable, text)) {
                root = &folder;
                break;
            }
        }
        if (!root) {
            // in none of the content folders now: the player took that folder out
            plan.drop.push_back(key);
            plan.orphans++;
            continue;
        }
        std::error_code ec;
        // a folder that can't be reached now (a network share, a drive not
        // plugged in) says nothing about the songs in it
        if (!fs::is_directory(*root, ec)) continue;
        const auto now = ReadSource(source, entry.kind);
        if (!now) {
            plan.drop.push_back(key);
            plan.orphans++;
            continue;
        }
        const bool same_source = entry.kind == now->kind && entry.size == now->size && entry.mtime == now->mtime;
        if (converting && entry.status == "built" &&
            (!same_source || entry.recipe_version != kCloneHeroRecipeVersion)) {
            // its old package goes now, while nothing has it open, and the
            // song is converted again this run
            plan.drop.push_back(key);
            plan.changed++;
        }
    }
    return plan;
}

std::string ApplyStartup(const fs::path& user_data, Manifest& manifest, const StartupPlan& plan, size_t* removed) {
    size_t count = 0;
    std::string problem;
    std::error_code ec;
    const fs::path songs = SongsFolder(user_data);
    auto remove_file = [&](const fs::path& file) {
        std::error_code e;
        if (fs::remove(file, e)) {
            count++;
        } else if (e && problem.empty()) {
            problem = "couldn't delete " + Utf8(file) + ": " + e.message();
        }
    };
    for (const std::string& key : plan.drop) {
        const auto it = manifest.songs.find(key);
        if (it == manifest.songs.end()) continue;
        const fs::path package = PackagePath(user_data, it->second);
        if (!package.empty()) {
            remove_file(package);
            // and the copy the player set aside, if any: its song is gone or built again
            for (const std::string_view suffix : {kSetAsideSuffix, kSetAsideRequestSuffix}) {
                fs::path aside = package;
                aside += suffix;
                std::error_code e;
                if (fs::is_regular_file(aside, e)) remove_file(aside);
            }
        }
        manifest.songs.erase(it);
    }
    if (fs::is_directory(songs, ec)) {
        // the packages the entries left name, set aside or not
        std::set<fs::path> named;
        for (const auto& [key, entry] : manifest.songs) {
            if (const fs::path package = PackagePath(user_data, entry); !package.empty()) named.insert(package);
        }
        std::vector<fs::path> files;
        for (fs::directory_iterator it(songs, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e;
            if (it->symlink_status(e).type() != fs::file_type::regular) continue;
            const fs::path ext = it->path().extension();
            const bool partial = ext == fs::path(kPartialSuffix);
            const bool stray = plan.remove_strays && ext == fs::path(".stfs") && !named.contains(it->path());
            if (plan.rebuild_all || partial || stray) files.push_back(it->path());
        }
        for (const fs::path& file : files) remove_file(file);
    }
    if (plan.rebuild_all) manifest.songs.clear();
    if (!plan.drop.empty() || plan.rebuild_all) {
        manifest.recipe_version = kCloneHeroRecipeVersion;
        if (std::string err = WriteManifest(user_data, manifest); !err.empty() && problem.empty()) problem = err;
    }
    if (removed) *removed = count;
    return problem;
}

std::vector<LeftOutSong> LeftOut(const Manifest& manifest) {
    std::vector<LeftOutSong> out;
    for (const auto& [key, e] : manifest.songs) {
        if (e.status == "built") continue;
        LeftOutSong song;
        if (!e.name.empty()) {
            song.title = e.artist.empty() ? e.name : e.artist + " - " + e.name;
        } else {
            const fs::path p = SourcePath(key);
            song.title = Utf8(p.filename().empty() ? p.parent_path().filename() : p.filename());
        }
        song.reason = e.reason.empty() ? (e.status == "skipped" ? "skipped" : "couldn't be converted") : e.reason;
        song.source = key;
        out.push_back(std::move(song));
    }
    std::sort(out.begin(), out.end(), [](const LeftOutSong& a, const LeftOutSong& b) {
        return LowerAscii(a.title) < LowerAscii(b.title);
    });
    return out;
}

size_t BuiltCount(const Manifest& manifest, const fs::path& user_data) {
    size_t n = 0;
    for (const auto& [key, e] : manifest.songs) {
        if (e.status != "built") continue;
        const fs::path package = PackagePath(user_data, e);
        std::error_code ec;
        if (!package.empty() && fs::is_regular_file(package, ec)) n++;
    }
    return n;
}

int ConverterJobs(unsigned hardware_threads) { return int(std::clamp(hardware_threads / 2, 1u, 4u)); }

ConvertLock::ConvertLock(const fs::path& user_data) {
    if (user_data.empty()) return;
    std::error_code ec;
    fs::create_directories(Folder(user_data), ec);
    const fs::path path = Folder(user_data) / fs::path(std::string(kLockFileName));
#ifdef _WIN32
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    OVERLAPPED at{};  // byte 0, as Python's msvcrt.locking takes it
    if (!LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at)) {
        CloseHandle(h);
        return;
    }
    handle_ = h;
#else
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        return;
    }
    fd_ = fd;
#endif
    held_ = true;
}

ConvertLock::~ConvertLock() {
    if (!held_) return;
#ifdef _WIN32
    OVERLAPPED at{};
    UnlockFileEx(static_cast<HANDLE>(handle_), 0, 1, 0, &at);
    CloseHandle(static_cast<HANDLE>(handle_));
#else
    ::close(fd_);  // lets go of the flock
#endif
}

}  // namespace band3::content::clonehero
