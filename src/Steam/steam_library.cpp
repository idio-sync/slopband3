#include "steam_library.h"
#include <algorithm>
#include <charconv>
#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>
#include "artwork.h"
#include "shortcuts.h"

namespace band3::steam {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}
fs::path FromUtf8(std::string_view text) { return fs::path(std::u8string(text.begin(), text.end())); }

bool Exists(const std::string& path) {
    std::error_code ec;
    return fs::exists(FromUtf8(path), ec);
}

// a file's bytes; nullopt when it's there and can't be read
std::optional<std::string> ReadIfThere(const fs::path& file) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return ec ? std::nullopt : std::optional<std::string>("");
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad()) return std::nullopt;
    return bytes;
}

// Valve's text key-values, a token at a time: "text", { or }
struct Tokens {
    std::string_view text;
    size_t at = 0;

    // false at the end
    bool Next(std::string& token, bool& quoted) {
        token.clear();
        quoted = false;
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\r' || text[at] == '\n')) at++;
        if (at >= text.size()) return false;
        if (text[at] != '"') {
            token = text[at++];
            return true;
        }
        quoted = true;
        for (at++; at < text.size() && text[at] != '"'; at++) {
            if (text[at] == '\\' && at + 1 < text.size()) at++;
            token += text[at];
        }
        at++;
        return true;
    }
};

bool SameKey(std::string_view a, std::string_view b) { return SamePath(a, b, true); }

// what's known of band3's entry in a list
struct Mine {
    std::optional<size_t> index;
    bool moved = false;
    uint32_t appid = 0;
};
Mine FindMine(const ShortcutList& list, const fs::path& executable) {
    const std::string exe = Utf8(executable);
    Mine mine{.index = FindShortcut(list, exe, kWindows)};
    if (!mine.index) {
        mine.index = FindMovedShortcut(list, Utf8(executable.filename()), kWindows, Exists);
        mine.moved = mine.index.has_value();
    }
    if (!mine.index) {
        mine.appid = ShortcutAppId(exe, kEntryName);
        return mine;
    }
    const Shortcut& s = list.shortcuts[*mine.index];
    // Steam gives an entry without an id the one it works out
    mine.appid = s.appid ? *s.appid : ShortcutAppId(ShortcutPath(s.exe), s.name);
    return mine;
}

}

std::vector<Login> ParseLogins(std::string_view text) {
    std::vector<Login> out;
    Tokens tokens{text};
    std::string token, key;
    bool quoted = false, have_key = false;
    int depth = 0;
    while (tokens.Next(token, quoted)) {
        if (!quoted) {
            if (token == "{") {
                depth++;
                if (depth == 2 && have_key) {
                    // named by the account's 64-bit id, whose low half its folder is named by
                    uint64_t id = 0;
                    std::from_chars(key.data(), key.data() + key.size(), id);
                    out.push_back({.id = uint32_t(id)});
                }
            } else if (token == "}") {
                depth--;
            }
            have_key = false;
        } else if (!have_key) {
            key = token;
            have_key = true;
        } else {
            have_key = false;
            if (depth != 2 || out.empty()) continue;
            if (SameKey(key, "PersonaName")) out.back().name = token;
            if (SameKey(key, "MostRecent")) out.back().most_recent = token == "1";
            if (SameKey(key, "Timestamp")) {
                std::from_chars(token.data(), token.data() + token.size(), out.back().time);
            }
        }
    }
    std::erase_if(out, [](const Login& l) { return l.id == 0; });
    return out;
}

std::optional<Login> PickLogin(const std::vector<Login>& logins, uint32_t active,
                               const std::function<bool(uint32_t)>& has_folder) {
    if (active != 0 && has_folder(active)) {
        const auto it = std::ranges::find(logins, active, &Login::id);
        return it == logins.end() ? Login{.id = active} : *it;
    }
    const Login* best = nullptr;
    for (const Login& l : logins) {
        if (!has_folder(l.id)) continue;
        if (!best || std::pair(l.most_recent, l.time) > std::pair(best->most_recent, best->time)) best = &l;
    }
    return best ? std::optional(*best) : std::nullopt;
}

std::optional<Library> OpenLibrary(const fs::path& root, uint32_t active, const fs::path& executable) {
    const auto folder = [&root](uint32_t id) { return root / "userdata" / std::to_string(id); };
    const auto login = PickLogin(ParseLogins(ReadIfThere(root / "config" / "loginusers.vdf").value_or("")), active,
                                 [&](uint32_t id) {
                                     std::error_code ec;
                                     return fs::is_directory(folder(id), ec);
                                 });
    if (!login) return std::nullopt;
    return Library{.config = folder(login->id) / "config", .account = login->name, .executable = executable};
}

Standing LookAt(const Library& library) {
    Standing out;
    const auto bytes = ReadIfThere(library.List());
    if (!bytes) {
        out.shelf = Shelf::kUnreadable;
        out.problem = "it can't be opened";
        return out;
    }
    const auto list = ParseShortcuts(*bytes, out.problem);
    if (!list) {
        out.shelf = Shelf::kUnreadable;
        return out;
    }
    const Mine mine = FindMine(*list, library.executable);
    if (mine.index) {
        out.shelf = mine.moved ? Shelf::kMoved : Shelf::kAdded;
        if (mine.moved) out.old_path = ShortcutPath(list->shortcuts[*mine.index].exe);
    }
    out.art_missing = !MissingArt(library.Grid(), mine.appid).empty();
    return out;
}

std::string SaveList(const fs::path& list, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(list.parent_path(), ec);
    if (ec) return "Steam's folder couldn't be made: " + ec.message();
    fs::path fresh = list, backup = list;
    fresh += ".band3-new";
    backup += ".band3-backup";
    const auto fail = [&fresh](std::string why) {
        std::error_code ignored;
        fs::remove(fresh, ignored);
        return why;
    };
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.close();
        if (!out) return fail("Steam's list of games couldn't be written");
    }
    if (ReadIfThere(fresh) != bytes) return fail("Steam's list of games wasn't written as it should be");
    if (fs::exists(list, ec)) {
        fs::copy_file(list, backup, fs::copy_options::overwrite_existing, ec);
        if (ec) return fail("Steam's list of games couldn't be backed up: " + ec.message());
    }
    fs::rename(fresh, list, ec);
    if (ec) return fail("Steam's list of games couldn't be replaced: " + ec.message());
    return "";
}

AddJob::AddJob(Library library, System system, fs::path scratch)
    : library_(std::move(library)), system_(std::move(system)), scratch_(std::move(scratch)) {
    thread_ = std::thread([this] {
        try {
            Run();
        } catch (const std::exception& e) {
            result_.error = std::string("something went wrong: ") + e.what();
        }
        std::error_code ec;
        fs::remove_all(scratch_, ec);
        done_.store(true, std::memory_order_release);
    });
}

AddJob::~AddJob() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

void AddJob::Download() {
    // by the entry as it is now; what's put there is worked out again once
    // Steam has closed
    std::string why;
    const auto list = ParseShortcuts(ReadIfThere(library_.List()).value_or(""), why);
    if (!list) return;
    const auto missing = MissingArt(library_.Grid(), FindMine(*list, library_.executable).appid);
    int64_t total = 0;
    for (const ArtPiece* piece : missing) total += piece->asset.size;
    total_ = total;
    std::error_code ec;
    fs::create_directories(scratch_, ec);
    int64_t before = 0;
    int failed = 0;
    for (const ArtPiece* piece : missing) {
        const std::string error = system_.download(
            piece->asset, scratch_ / piece->asset.name,
            [this, before](int64_t received, int64_t) {
                bytes_ = before + received;
                return !cancel_;
            },
            &cancel_);
        before += piece->asset.size;
        bytes_ = before;
        if (cancel_) return;
        failed = error.empty() ? 0 : failed + 1;
        // the site can't be reached: the entry goes without
        if (failed == 2) return;
    }
}

bool AddJob::WaitForSteamToClose() {
    const auto end = std::chrono::steady_clock::now() + system_.patience;
    while (system_.steam_running()) {
        if (std::chrono::steady_clock::now() >= end) return false;
        std::this_thread::sleep_for(std::min(system_.patience, std::chrono::milliseconds(200)));
    }
    return true;
}

std::string AddJob::Write() {
    const auto bytes = ReadIfThere(library_.List());
    if (!bytes) return "Steam's list of games can't be opened";
    std::string why;
    const auto list = ParseShortcuts(*bytes, why);
    if (!list) return "Steam's list of games can't be read: " + why;
    const Mine mine = FindMine(*list, library_.executable);
    const std::vector<fs::path> made = PutArt(scratch_, library_.Grid(), mine.appid);
    result_.art_missing = !MissingArt(library_.Grid(), mine.appid).empty();

    NewShortcut game{.name = std::string(kEntryName),
                     .exe = Utf8(library_.executable),
                     .start_dir = Utf8(library_.executable.parent_path())};
    // an icon the player chose stays
    if (mine.index) {
        const std::string& now = list->shortcuts[*mine.index].icon;
        const std::string started = ShortcutPath(list->shortcuts[*mine.index].exe);
        if (!now.empty() && !SamePath(now, started, kWindows) && Exists(now)) game.icon = now;
    }
    if (game.icon.empty()) {
        for (const ArtPiece& piece : ArtSet()) {
            if (piece.what == kIconPiece) game.icon = Utf8(ArtThere(library_.Grid(), mine.appid, piece));
        }
    }
    if (game.icon.empty()) game.icon = game.exe;

    const std::string after = !mine.index  ? AddShortcut(*list, game)
                              : mine.moved ? RepointShortcut(*list, *mine.index, game)
                                           : SetShortcutIcon(*list, *mine.index, game.icon);
    if (after == *bytes) return "";
    const std::string error = SaveList(library_.List(), after);
    if (!error.empty()) {
        // no artwork for an entry that isn't there
        std::error_code ec;
        for (const fs::path& file : made) fs::remove(file, ec);
    }
    return error;
}

void AddJob::Run() {
    Download();
    if (cancel_) {
        result_.cancelled = true;
        return;
    }
    const bool was_running = system_.steam_running();
    if (was_running) {
        stage_ = Stage::kClosing;
        if (!system_.close_steam()) {
            result_.error = "Steam couldn't be asked to close";
            return;
        }
        if (!WaitForSteamToClose()) {
            result_.error = "Steam didn't close";
            return;
        }
    }
    stage_ = Stage::kWriting;
    try {
        result_.error = Write();
    } catch (const std::exception& e) {
        result_.error = std::string("something went wrong: ") + e.what();
    }
    // whatever happened: it was running before
    if (was_running) result_.start_steam_by_hand = !system_.start_steam();
}

}
