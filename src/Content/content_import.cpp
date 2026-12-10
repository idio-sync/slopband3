#include "content_import.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>
#include "package_scan.h"
#include "song_dta.h"
#include "src/Net/json.h"
#include "src/Net/sha256.h"
#include "stfs_reader.h"

namespace band3::content_import {

namespace fs = std::filesystem;

namespace {

constexpr std::array<std::string_view, 11> kLayerOrder = {"rb2", "rb1", "bh", "ghwor", "gh5", "ghvh", "ghm", "ghwt", "gha", "gh3", "gh2"};
constexpr size_t kMaxSongsDta = size_t{16} << 20;

std::string LowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return out;
}

std::string PathToUtf8(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

fs::path PathFromUtf8(std::string_view s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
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

void AppendStringArray(std::string& out, const std::vector<std::string>& items) {
    out.push_back('[');
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out.push_back(',');
        AppendJsonString(out, items[i]);
    }
    out.push_back(']');
}

std::optional<std::string> ReadTextFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!in && !in.eof()) return std::nullopt;
    return ss.str();
}

std::string WriteTextAtomic(const fs::path& path, std::string_view content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return "Could not create folder: " + ec.message();

    const fs::path tmp = path.parent_path() / (path.filename().string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return "Could not open file for writing: " + PathToUtf8(tmp);
        out.write(content.data(), std::streamsize(content.size()));
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            return "Could not write file: " + PathToUtf8(tmp);
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        // On Windows, fs::rename may fail if target exists on some filesystems;
        // fall back to remove + rename while keeping failure visible.
        std::error_code rm_ec;
        fs::remove(path, rm_ec);
        ec.clear();
        fs::rename(tmp, path, ec);
        if (ec) {
            fs::remove(tmp, rm_ec);
            return "Could not replace file: " + ec.message();
        }
    }
    return {};
}

std::optional<std::string> HashFileSha256(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    band3::net::Sha256 hasher;
    std::array<uint8_t, 65536> buf{};
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), std::streamsize(buf.size()));
        const auto got = size_t(in.gcount());
        if (got > 0) hasher.Update({buf.data(), got});
    }
    if (!in.eof()) return std::nullopt;
    const auto digest = hasher.Finish();
    return band3::net::Hex(digest);
}

bool IsSafeRelativePath(std::string_view rel) {
    if (rel.empty() || rel.front() == '/' || rel.front() == '\\') return false;
    if (rel.size() >= 2 && rel[1] == ':') return false;
    size_t pos = 0;
    while (pos <= rel.size()) {
        const size_t sep = rel.find_first_of("/\\", pos);
        const std::string_view part =
            sep == std::string_view::npos ? rel.substr(pos) : rel.substr(pos, sep - pos);
        if (part == "..") return false;
        if (sep == std::string_view::npos) break;
        pos = sep + 1;
    }
    return true;
}

bool IsValidGameId(std::string_view game) {
    if (game.empty() || game.size() > 24) return false;
    for (char c : game) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

CopyInfo ParseCopyObject(const band3::json::Value& obj) {
    CopyInfo c;
    c.game = obj["game"].Text();
    c.display_name = obj["display_name"].Text();
    c.format = obj["format"].Text();
    c.path = obj["path"].Text();
    c.title_id = obj["title_id"].Text();
    c.fingerprint = obj["fingerprint"].Text();
    c.tested = obj["tested"].Bool(false);
    c.ark_version = int(obj["ark_version"].Number(0));
    return c;
}

std::vector<ManifestFile> ParseFileList(const band3::json::Value& arr) {
    std::vector<ManifestFile> files;
    for (const auto& item : arr.Items()) {
        if (!item.IsObject()) continue;
        ManifestFile f;
        f.path = item["path"].Text();
        f.sha256 = LowerAscii(item["sha256"].Text());
        const double sz = item["size"].Number(0);
        f.size = sz > 0 ? uint64_t(sz) : 0;
        if (!f.path.empty()) files.push_back(std::move(f));
    }
    return files;
}

void AppendCopyJson(std::string& out, const CopyInfo& c) {
    out += "{\"game\":";
    AppendJsonString(out, c.game);
    out += ",\"display_name\":";
    AppendJsonString(out, c.display_name);
    out += ",\"format\":";
    AppendJsonString(out, c.format);
    out += ",\"path\":";
    AppendJsonString(out, c.path);
    out += ",\"title_id\":";
    AppendJsonString(out, c.title_id);
    out += ",\"fingerprint\":";
    AppendJsonString(out, c.fingerprint);
    out += ",\"tested\":";
    out += c.tested ? "true" : "false";
    out += ",\"ark_version\":";
    out += std::to_string(c.ark_version);
    out.push_back('}');
}

bool IsPathUnder(const fs::path& child, const fs::path& root) {
    if (root.empty()) return false;
    std::error_code ec;
    const fs::path c = fs::weakly_canonical(child, ec);
    const fs::path r = fs::weakly_canonical(root, ec);
    if (ec) return false;
    auto ci = c.begin(), ri = r.begin();
    for (; ri != r.end(); ++ri, ++ci) {
        if (ci == c.end()) return false;
#ifdef _WIN32
        if (LowerAscii(PathToUtf8(*ci)) != LowerAscii(PathToUtf8(*ri))) return false;
#else
        if (*ci != *ri) return false;
#endif
    }
    return true;
}

std::optional<std::string> ReadSongsDtaFromStfs(const fs::path& package_path) {
    std::string err;
    auto reader = content::StfsReader::Open(package_path, &err);
    if (!reader) return std::nullopt;

    const auto& nodes = reader->nodes();
    int32_t songs_dir = -1;
    for (const auto& n : nodes) {
        if (n.directory && n.parent == content::StfsReader::kNoParent &&
            LowerAscii(n.name) == "songs") {
            songs_dir = int32_t(n.index);
            break;
        }
    }
    if (songs_dir < 0) return std::nullopt;

    const content::StfsReader::Node* dta_node = nullptr;
    for (const auto& n : nodes) {
        if (!n.directory && n.parent == uint16_t(songs_dir) && LowerAscii(n.name) == "songs.dta") {
            dta_node = &n;
            break;
        }
    }
    if (!dta_node || dta_node->length == 0 || dta_node->length > kMaxSongsDta) {
        return std::nullopt;
    }

    content::StfsReader::Blocks blocks;
    if (!reader->FileBlocks(*dta_node, &blocks)) return std::nullopt;
    std::string text(dta_node->length, '\0');
    size_t got = 0;
    if (!reader->Read(blocks, dta_node->length, 0,
                      {reinterpret_cast<uint8_t*>(text.data()), text.size()}, &got)) {
        return std::nullopt;
    }
    text.resize(got);
    return text;
}

}  // namespace

std::span<const std::string_view> GameLayerOrder() { return kLayerOrder; }

fs::path ImportsRoot(const fs::path& user_data) { return user_data / "imports"; }

fs::path GameFolder(const fs::path& user_data, std::string_view game) {
    return ImportsRoot(user_data) / PathFromUtf8(game);
}

fs::path StagingFolder(const fs::path& user_data, std::string_view game) {
    return ImportsRoot(user_data) / PathFromUtf8(std::string(game) + ".new");
}

fs::path BackupFolder(const fs::path& user_data, std::string_view game) {
    return ImportsRoot(user_data) / PathFromUtf8(std::string(game) + ".old");
}

fs::path ManifestPath(const fs::path& user_data, std::string_view game) {
    return GameFolder(user_data, game) / "manifest.json";
}

fs::path PendingPath(const fs::path& user_data) { return ImportsRoot(user_data) / "pending.json"; }

std::string FormatManifest(const Manifest& m) {
    std::string out;
    out.reserve(512);
    out += "{\"schema_version\":";
    out += std::to_string(m.schema_version);
    out += ",\"game\":";
    AppendJsonString(out, m.game);
    out += ",\"copy\":";
    AppendCopyJson(out, m.copy);
    out += ",\"rb3_fingerprint\":";
    AppendJsonString(out, m.rb3_fingerprint);
    out += ",\"rb2_fingerprint\":";
    AppendJsonString(out, m.rb2_fingerprint);
    out += ",\"band3_build\":";
    AppendJsonString(out, m.band3_build);
    out += ",\"runtime_lock_hash\":";
    AppendJsonString(out, m.runtime_lock_hash);
    out += ",\"last_error\":";
    AppendJsonString(out, m.last_error);
    out += ",\"last_error_time\":";
    AppendJsonString(out, m.last_error_time);
    out += ",\"types\":{";
    bool first_type = true;
    for (const auto& [type_id, rec] : m.types) {
        if (!first_type) out.push_back(',');
        first_type = false;
        AppendJsonString(out, type_id);
        out += ":{\"enabled\":";
        out += rec.enabled ? "true" : "false";
        out += ",\"recipe_version\":";
        out += std::to_string(rec.recipe_version);
        out += ",\"built_time\":";
        AppendJsonString(out, rec.built_time);
        out += ",\"items_built\":";
        AppendStringArray(out, rec.items_built);
        out += ",\"items_skipped\":";
        AppendStringArray(out, rec.items_skipped);
        out += ",\"items_failed\":{";
        bool first_fail = true;
        for (const auto& [item, err] : rec.items_failed) {
            if (!first_fail) out.push_back(',');
            first_fail = false;
            AppendJsonString(out, item);
            out.push_back(':');
            AppendJsonString(out, err);
        }
        out += "},\"files\":[";
        for (size_t i = 0; i < rec.files.size(); ++i) {
            if (i) out.push_back(',');
            out += "{\"path\":";
            AppendJsonString(out, rec.files[i].path);
            out += ",\"sha256\":";
            AppendJsonString(out, rec.files[i].sha256);
            out += ",\"size\":";
            out += std::to_string(rec.files[i].size);
            out.push_back('}');
        }
        out += "]}";
    }
    out += "}}\n";
    return out;
}

std::optional<Manifest> ParseManifest(std::string_view json) {
    const auto parsed = band3::json::Parse(json);
    if (!parsed || !parsed->IsObject()) return std::nullopt;
    const auto& root = *parsed;

    const int ver = int(root["schema_version"].Number(0));
    if (ver != kSchemaVersion) return std::nullopt;

    Manifest m;
    m.schema_version = ver;
    m.game = root["game"].Text();
    if (!IsValidGameId(m.game)) return std::nullopt;

    if (root["copy"].IsObject()) m.copy = ParseCopyObject(root["copy"]);
    if (m.copy.game.empty()) m.copy.game = m.game;
    m.rb3_fingerprint = root["rb3_fingerprint"].Text();
    m.rb2_fingerprint = root["rb2_fingerprint"].Text();
    m.band3_build = root["band3_build"].Text();
    m.runtime_lock_hash = root["runtime_lock_hash"].Text();
    m.last_error = root["last_error"].Text();
    m.last_error_time = root["last_error_time"].Text();

    if (root["types"].IsObject()) {
        for (const auto& [type_id, val] : root["types"].Members()) {
            if (!val.IsObject()) continue;
            TypeRecord rec;
            rec.enabled = val["enabled"].Bool(true);
            rec.recipe_version = int(val["recipe_version"].Number(0));
            rec.built_time = val["built_time"].Text();
            for (const auto& it : val["items_built"].Items()) rec.items_built.push_back(it.Text());
            for (const auto& it : val["items_skipped"].Items()) {
                rec.items_skipped.push_back(it.Text());
            }
            for (const auto& [k, v] : val["items_failed"].Members()) {
                rec.items_failed[k] = v.Text();
            }
            rec.files = ParseFileList(val["files"]);
            m.types[type_id] = std::move(rec);
        }
    }
    return m;
}

std::optional<Manifest> ReadManifest(const fs::path& path) {
    const auto text = ReadTextFile(path);
    if (!text) return std::nullopt;
    return ParseManifest(*text);
}

std::optional<Manifest> ReadGameManifest(const fs::path& user_data, std::string_view game) {
    if (!IsValidGameId(game)) return std::nullopt;
    return ReadManifest(ManifestPath(user_data, game));
}

std::string WriteManifest(const fs::path& path, const Manifest& manifest) {
    return WriteTextAtomic(path, FormatManifest(manifest));
}

std::vector<fs::path> ImportedSongFolders(const fs::path& user_data) {
    std::vector<fs::path> folders;
    if (user_data.empty()) return folders;
    std::error_code ec;
    for (std::string_view game : kLayerOrder) {
        if (!ReadGameManifest(user_data, game)) continue;
        const fs::path songs = GameFolder(user_data, game) / "songs";
        if (fs::is_directory(songs, ec)) folders.push_back(songs);
    }
    return folders;
}

std::vector<fs::path> ImportedGameLayers(const fs::path& user_data) {
    std::vector<fs::path> layers;
    if (user_data.empty()) return layers;
    std::error_code ec;
    for (std::string_view game : kLayerOrder) {
        if (!ReadGameManifest(user_data, game)) continue;
        const fs::path layer = GameFolder(user_data, game) / "game";
        if (fs::is_directory(layer, ec)) layers.push_back(layer);
    }
    return layers;
}

bool IsTypeStale(const TypeRecord& record, const TypeSpec& spec,
                 std::string_view manifest_rb3_fp, std::string_view current_rb3_fp,
                 std::string_view manifest_rb2_fp, std::string_view current_rb2_fp) {
    if (!record.enabled) return false;
    if (record.recipe_version < spec.recipe_version) return true;
    if (spec.uses_rb3 && !current_rb3_fp.empty() && manifest_rb3_fp != current_rb3_fp) return true;
    if (spec.uses_rb2 && manifest_rb2_fp != current_rb2_fp) return true;
    return false;
}

GameStatus EvaluateStatus(const std::optional<Manifest>& manifest,
                          std::span<const TypeSpec> specs,
                          std::string_view current_rb3_fp,
                          std::string_view current_rb2_fp,
                          bool copy_exists,
                          std::optional<PendingOpKind> pending_op) {
    if (pending_op.has_value()) {
        return {GameStatusKind::kPendingApply, {},
                *pending_op == PendingOpKind::kRemove ? "Removal pending restart"
                                                      : "Rebuild pending restart"};
    }
    if (!manifest) {
        if (!copy_exists) return {GameStatusKind::kCopyNotFound, {}, "Copy not found"};
        return {GameStatusKind::kNotImported, {}, "Not imported"};
    }
    bool any_built = false;
    for (const auto& [_, rec] : manifest->types) {
        if (!rec.built_time.empty() || !rec.items_built.empty() || !rec.items_skipped.empty()) {
            any_built = true;
            break;
        }
    }
    if (!manifest->last_error.empty() && !any_built) {
        return {GameStatusKind::kLastImportFailed, {}, manifest->last_error};
    }
    if (!copy_exists) {
        return {GameStatusKind::kCopyNotFound, {}, "Copy not found at " + manifest->copy.path};
    }
    if (!any_built) {
        return {GameStatusKind::kNotImported, {}, "Not imported"};
    }
    std::vector<std::string> stale;
    for (const auto& spec : specs) {
        const auto it = manifest->types.find(spec.id);
        if (it == manifest->types.end() || !it->second.enabled) continue;
        if (IsTypeStale(it->second, spec, manifest->rb3_fingerprint, current_rb3_fp,
                        manifest->rb2_fingerprint, current_rb2_fp)) {
            stale.push_back(spec.id);
        }
    }
    if (!stale.empty()) {
        return {GameStatusKind::kNewerBuildAvailable, std::move(stale), "Newer build available"};
    }
    if (!manifest->last_error.empty()) {
        return {GameStatusKind::kLastImportFailed, {}, manifest->last_error};
    }
    return {GameStatusKind::kUpToDate, {}, "Up to date"};
}

ToggleOutcome ApplyToggle(const std::set<std::string>& current_enabled,
                          std::span<const TypeSpec> specs,
                          std::string_view type_id,
                          bool turn_on,
                          bool cascade_off) {
    ToggleOutcome out;
    out.enabled = current_enabled;

    auto find_spec = [&](std::string_view id) -> const TypeSpec* {
        for (const auto& s : specs) {
            if (s.id == id) return &s;
        }
        return nullptr;
    };

    if (turn_on) {
        std::vector<std::string> stack{std::string(type_id)};
        while (!stack.empty()) {
            const std::string cur = std::move(stack.back());
            stack.pop_back();
            const bool inserted = out.enabled.insert(cur).second;
            if (inserted && cur != type_id) out.auto_enabled.push_back(cur);
            if (const auto* sp = find_spec(cur)) {
                for (const auto& dep : sp->depends_on) {
                    if (!out.enabled.contains(dep)) stack.push_back(dep);
                }
            }
        }
        std::sort(out.auto_enabled.begin(), out.auto_enabled.end());
        return out;
    }

    // Turning OFF: find enabled types that transitively depend on type_id.
    std::set<std::string> dependents;
    bool changed = true;
    std::set<std::string> targets{std::string(type_id)};
    while (changed) {
        changed = false;
        for (const auto& sp : specs) {
            if (!current_enabled.contains(sp.id) || sp.id == type_id || dependents.contains(sp.id)) {
                continue;
            }
            for (const auto& dep : sp.depends_on) {
                if (targets.contains(dep)) {
                    dependents.insert(sp.id);
                    targets.insert(sp.id);
                    changed = true;
                    break;
                }
            }
        }
    }

    if (!dependents.empty() && !cascade_off) {
        out.blocking_dependents.assign(dependents.begin(), dependents.end());
        return out;
    }

    out.enabled.erase(std::string(type_id));
    for (const auto& dep : dependents) {
        out.enabled.erase(dep);
        out.auto_disabled.push_back(dep);
    }
    return out;
}

std::string SwapStagedLayer(const fs::path& user_data, std::string_view game) {
    if (!IsValidGameId(game)) return "Invalid game identifier";
    const fs::path staged = StagingFolder(user_data, game);
    const fs::path target = GameFolder(user_data, game);
    const fs::path backup = BackupFolder(user_data, game);

    std::error_code ec;
    if (!fs::is_directory(staged, ec)) {
        return "Staged import folder does not exist: " + PathToUtf8(staged);
    }
    const auto manifest = ReadManifest(staged / "manifest.json");
    if (!manifest || manifest->game != game) {
        return "Staged import has a missing or invalid manifest.json";
    }

    // Clear any leftover backup from an interrupted earlier swap.
    if (fs::exists(backup, ec)) {
        fs::remove_all(backup, ec);
        if (ec) return "Could not clean up previous backup folder: " + ec.message();
    }

    const bool had_target = fs::exists(target, ec);
    if (had_target) {
        fs::rename(target, backup, ec);
        if (ec) return "Could not move current import aside: " + ec.message();
    }

    fs::rename(staged, target, ec);
    if (ec) {
        const std::string problem = "Could not move new import into place: " + ec.message();
        if (had_target) {
            std::error_code rb_ec;
            fs::rename(backup, target, rb_ec);
        }
        return problem;
    }

    if (had_target) {
        fs::remove_all(backup, ec);
        // Old backup deletion failure is non-fatal once the new layer is live.
    }
    return {};
}

std::string RemoveGameLayer(const fs::path& user_data, std::string_view game) {
    if (!IsValidGameId(game)) return "Invalid game identifier";
    std::error_code ec;
    for (const fs::path& dir : {GameFolder(user_data, game), StagingFolder(user_data, game),
                                BackupFolder(user_data, game)}) {
        if (fs::exists(dir, ec)) {
            fs::remove_all(dir, ec);
            if (ec) return "Could not remove " + PathToUtf8(dir) + ": " + ec.message();
        }
    }
    return {};
}

std::string CopyUntouchedFiles(const fs::path& current_dir,
                               const fs::path& staged_dir,
                               const Manifest& current,
                               const std::set<std::string>& preserved_types) {
    std::error_code ec;
    for (const auto& type_id : preserved_types) {
        const auto it = current.types.find(type_id);
        if (it == current.types.end()) continue;
        for (const auto& f : it->second.files) {
            if (!IsSafeRelativePath(f.path)) {
                return "Unsafe file path in manifest: " + f.path;
            }
            const fs::path src = current_dir / PathFromUtf8(f.path);
            const fs::path dst = staged_dir / PathFromUtf8(f.path);
            if (!fs::is_regular_file(src, ec)) {
                return "Missing existing file for " + type_id + ": " + f.path;
            }
            if (!f.sha256.empty()) {
                const auto actual = HashFileSha256(src);
                if (!actual || *actual != LowerAscii(f.sha256)) {
                    return "File changed or corrupted for " + type_id + ": " + f.path;
                }
            }
            fs::create_directories(dst.parent_path(), ec);
            if (ec) return "Could not create folder for " + f.path + ": " + ec.message();
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            if (ec) return "Could not copy " + f.path + ": " + ec.message();
        }
    }
    return {};
}

std::string FormatPending(const PendingState& state) {
    std::string out = "{\"schema_version\":";
    out += std::to_string(kSchemaVersion);
    out += ",\"ops\":[";
    for (size_t i = 0; i < state.ops.size(); ++i) {
        if (i) out.push_back(',');
        out += "{\"game\":";
        AppendJsonString(out, state.ops[i].game);
        out += ",\"op\":";
        AppendJsonString(out, state.ops[i].kind == PendingOpKind::kRemove ? "remove" : "swap");
        out.push_back('}');
    }
    out += "],\"last_problem\":";
    AppendJsonString(out, state.last_problem);
    out += "}\n";
    return out;
}

std::optional<PendingState> ParsePending(std::string_view json) {
    const auto parsed = band3::json::Parse(json);
    if (!parsed || !parsed->IsObject()) return std::nullopt;
    const auto& root = *parsed;
    if (int(root["schema_version"].Number(0)) != kSchemaVersion) return std::nullopt;

    PendingState s;
    s.last_problem = root["last_problem"].Text();
    for (const auto& item : root["ops"].Items()) {
        if (!item.IsObject()) continue;
        const std::string game = item["game"].Text();
        const std::string op = item["op"].Text();
        if (!IsValidGameId(game)) continue;
        if (op == "swap") {
            s.ops.push_back({game, PendingOpKind::kSwap});
        } else if (op == "remove") {
            s.ops.push_back({game, PendingOpKind::kRemove});
        }
    }
    return s;
}

PendingState ReadPending(const fs::path& user_data) {
    const auto text = ReadTextFile(PendingPath(user_data));
    if (!text) return {};
    const auto parsed = ParsePending(*text);
    return parsed ? *parsed : PendingState{};
}

namespace {

std::string UpsertPendingOp(const fs::path& user_data, std::string_view game, PendingOpKind kind) {
    if (!IsValidGameId(game)) return "Invalid game identifier";
    PendingState state = ReadPending(user_data);
    state.last_problem.clear();
    bool updated = false;
    for (auto& op : state.ops) {
        if (op.game == game) {
            op.kind = kind;
            updated = true;
            break;
        }
    }
    if (!updated) state.ops.push_back({std::string(game), kind});
    return WriteTextAtomic(PendingPath(user_data), FormatPending(state));
}

}  // namespace

std::string StagePendingSwap(const fs::path& user_data, std::string_view game) {
    return UpsertPendingOp(user_data, game, PendingOpKind::kSwap);
}

std::string StagePendingRemove(const fs::path& user_data, std::string_view game) {
    return UpsertPendingOp(user_data, game, PendingOpKind::kRemove);
}

bool CancelPending(const fs::path& user_data, std::string_view game) {
    PendingState state = ReadPending(user_data);
    const size_t before = state.ops.size();
    std::erase_if(state.ops, [&](const PendingOp& op) { return op.game == game; });
    if (state.ops.size() == before) return false;
    std::error_code ec;
    if (state.ops.empty()) {
        fs::remove(PendingPath(user_data), ec);
    } else {
        WriteTextAtomic(PendingPath(user_data), FormatPending(state));
    }
    return true;
}

ApplyPendingResult ApplyPending(const fs::path& user_data) {
    ApplyPendingResult res;
    if (user_data.empty()) return res;
    const fs::path pending_file = PendingPath(user_data);
    std::error_code ec;
    if (!fs::is_regular_file(pending_file, ec)) return res;

    PendingState state = ReadPending(user_data);
    if (state.ops.empty()) {
        fs::remove(pending_file, ec);
        return res;
    }

    res.nothing = false;
    PendingState remaining;
    for (const auto& op : state.ops) {
        const std::string err = op.kind == PendingOpKind::kRemove
                                    ? RemoveGameLayer(user_data, op.game)
                                    : SwapStagedLayer(user_data, op.game);
        if (err.empty()) {
            res.applied++;
            res.applied_games.push_back(op.game);
        } else {
            res.failed++;
            if (!res.problem.empty()) res.problem += "; ";
            res.problem += op.game + ": " + err;
            remaining.ops.push_back(op);
        }
    }

    if (remaining.ops.empty()) {
        fs::remove(pending_file, ec);
    } else {
        remaining.last_problem = res.problem;
        WriteTextAtomic(pending_file, FormatPending(remaining));
    }
    return res;
}

DiskSpaceCheck CheckDiskSpace(const fs::path& user_data, uint64_t required_bytes) {
    DiskSpaceCheck out;
    out.required_bytes = required_bytes;
    fs::path probe = user_data;
    std::error_code ec;
    while (!probe.empty() && !fs::exists(probe, ec)) {
        const fs::path parent = probe.parent_path();
        if (parent == probe) break;
        probe = parent;
    }
    const auto info = fs::space(probe.empty() ? fs::current_path(ec) : probe, ec);
    if (ec) {
        out.problem = "Could not check free disk space: " + ec.message();
        return out;
    }
    out.available_bytes = info.available;
    out.ok = info.available >= required_bytes;
    if (!out.ok) {
        out.problem = "Not enough free disk space on the user-data drive";
    }
    return out;
}

std::optional<RunnerEvent> ParseRunnerLine(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.remove_suffix(1);
    if (!line.starts_with(kProtocolPrefix)) return std::nullopt;
    const auto parsed = band3::json::Parse(line.substr(kProtocolPrefix.size()));
    if (!parsed || !parsed->IsObject()) return std::nullopt;
    const auto& obj = *parsed;

    RunnerEvent ev;
    ev.stage = obj["stage"].Text();
    if (ev.stage.empty()) return std::nullopt;
    ev.game = obj["game"].Text();
    ev.type = obj["type"].Text();
    ev.done = int(obj["done"].Number(0));
    ev.total = int(obj["total"].Number(0));
    ev.built = int(obj["built"].Number(0));
    ev.skipped_count = int(obj["skipped"].IsNumber() ? obj["skipped"].Number(0) : 0);
    ev.failed_count = int(obj["failed"].Number(0));
    ev.recipe_version = int(obj["recipe_version"].Number(0));
    ev.item = obj["item"].Text();
    if (obj["skipped"].IsString()) ev.skipped_reason = obj["skipped"].Text();
    if (obj["skipped_reason"].IsString()) ev.skipped_reason = obj["skipped_reason"].Text();
    ev.error = obj["error"].Text();
    ev.rb3_fingerprint = obj["rb3_fingerprint"].Text();
    ev.rb2_fingerprint = obj["rb2_fingerprint"].Text();
    ev.package = obj["package"].Text();
    ev.shortname = obj["shortname"].Text();
    ev.song_id = int64_t(obj["song_id"].Number(0));
    ev.name = obj["name"].Text();
    ev.artist = obj["artist"].Text();

    if (obj["copy"].IsObject()) ev.copy = ParseCopyObject(obj["copy"]);
    if (obj["copies"].IsArray()) {
        for (const auto& c : obj["copies"].Items()) {
            if (c.IsObject()) ev.copies.push_back(ParseCopyObject(c));
        }
    }
    if (obj["types"].IsObject()) {
        for (const auto& [type_id, val] : obj["types"].Members()) {
            if (!val.IsObject()) continue;
            RunnerTypeSummary s;
            s.recipe_version = int(val["recipe_version"].Number(0));
            for (const auto& it : val["built"].Items()) s.built.push_back(it.Text());
            for (const auto& it : val["skipped"].Items()) s.skipped.push_back(it.Text());
            for (const auto& [k, v] : val["failed"].Members()) s.failed[k] = v.Text();
            s.files = ParseFileList(val["files"]);
            ev.type_summaries[type_id] = std::move(s);
        }
    }
    return ev;
}

ExistingSongs CollectExistingSongs(std::span<const fs::path> content_folders,
                                   const fs::path& exclude_root) {
    ExistingSongs out;
    if (content_folders.empty()) return out;

    std::vector<fs::path> folders;
    std::error_code ec;
    for (const auto& f : content_folders) {
        if (!f.empty() && fs::is_directory(f, ec)) folders.push_back(f);
    }
    if (folders.empty()) return out;

    const auto packages = content::ScanFolders(folders, content::kRb3TitleIds, nullptr);
    for (const auto& pkg : packages) {
        if (!exclude_root.empty() && IsPathUnder(pkg.path, exclude_root)) continue;
        const auto dta = ReadSongsDtaFromStfs(pkg.path);
        if (!dta) continue;
        for (const auto& song : content::ParseSongsDta(*dta)) {
            if (song.song_id != 0) out.song_ids.insert(song.song_id);
            if (!song.shortname.empty()) out.shortnames.insert(LowerAscii(song.shortname));
        }
    }
    return out;
}

std::string FormatSkipSongsJson(const ExistingSongs& songs) {
    std::string out = "{\"song_ids\":[";
    bool first = true;
    for (int32_t id : songs.song_ids) {
        if (!first) out.push_back(',');
        first = false;
        out += std::to_string(id);
    }
    out += "],\"shortnames\":[";
    first = true;
    for (const auto& name : songs.shortnames) {
        if (!first) out.push_back(',');
        first = false;
        AppendJsonString(out, name);
    }
    out += "]}\n";
    return out;
}

std::vector<ShadowedFile> FindShadowedFiles(const fs::path& user_data,
                                            const fs::path& legacy_imports_dir) {
    std::vector<ShadowedFile> out;
    if (user_data.empty()) return out;

    std::error_code ec;
    const fs::path writes_dir = user_data / "game";
    const bool has_writes = fs::is_directory(writes_dir, ec);
    const bool has_legacy = !legacy_imports_dir.empty() && fs::is_directory(legacy_imports_dir, ec);
    if (!has_writes && !has_legacy) return out;

    // Collect relative paths under game:\ provided by active managed imports,
    // keeping first (highest-precedence) owning game for each relpath.
    std::map<std::string, std::string> provided;
    for (std::string_view game : GameLayerOrder()) {
        const auto m = ReadGameManifest(user_data, game);
        if (!m) continue;
        for (const auto& [type_id, rec] : m->types) {
            if (!rec.enabled) continue;
            for (const auto& f : rec.files) {
                if (!f.path.starts_with("game/")) continue;
                const std::string rel = f.path.substr(5);
                if (!rel.empty()) provided.emplace(rel, std::string(game));
            }
        }
    }

    for (const auto& [rel, game] : provided) {
        const fs::path rel_fs = PathFromUtf8(rel);
        if (has_writes) {
            const fs::path p = writes_dir / rel_fs;
            if (fs::is_regular_file(p, ec)) {
                out.push_back(ShadowedFile{"game", p, rel, game});
            }
        }
        if (has_legacy) {
            const fs::path p = legacy_imports_dir / rel_fs;
            if (fs::is_regular_file(p, ec)) {
                out.push_back(ShadowedFile{"legacy_imports", p, rel, game});
            }
        }
    }
    return out;
}

std::string BackupShadowedFiles(const fs::path& user_data,
                                std::span<const ShadowedFile> files,
                                std::string_view stamp,
                                fs::path* out_backup_dir) {
    if (files.empty()) return {};
    if (user_data.empty()) return "User data folder is not set";

    const std::string dir_name =
        "shadowed_backup_" + (stamp.empty() ? std::string("backup") : std::string(stamp));
    const fs::path backup_root = ImportsRoot(user_data) / PathFromUtf8(dir_name);
    std::error_code ec;
    fs::create_directories(backup_root, ec);
    if (ec) return "Could not create backup folder: " + ec.message();

    for (const auto& item : files) {
        if (!fs::is_regular_file(item.source_path, ec)) continue;
        const std::string origin = item.origin.empty() ? "game" : item.origin;
        const fs::path dst = backup_root / PathFromUtf8(origin) / PathFromUtf8(item.relpath);
        fs::create_directories(dst.parent_path(), ec);
        if (ec) return "Could not create backup subfolder for " + item.relpath + ": " + ec.message();
        fs::rename(item.source_path, dst, ec);
        if (ec) {
            // Cross-device fallback (e.g. legacy assets\imports on another drive)
            ec.clear();
            fs::copy_file(item.source_path, dst, fs::copy_options::overwrite_existing, ec);
            if (ec) return "Could not move " + item.relpath + " to backup: " + ec.message();
            fs::remove(item.source_path, ec);
            if (ec) return "Could not remove moved file " + item.relpath + ": " + ec.message();
        }
    }
    if (out_backup_dir) *out_backup_dir = backup_root;
    return {};
}

}  // namespace band3::content_import
