#include "update_apply.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#include "sha256.h"
#include "zip_reader.h"

#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace band3::update {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kUpdate = "update";
constexpr std::string_view kNew = "update/new/";
constexpr std::string_view kPrevious = "update/previous/";
constexpr std::string_view kPreviousTmp = "update/previous.tmp/";
constexpr std::string_view kJournal = "update/swap.toml";
constexpr std::string_view kProgress = "update/swap.done";
constexpr std::string_view kState = "update/state.toml";
constexpr std::string_view kStateNext = "update/state.toml.next";
constexpr std::string_view kStateBefore = "update/state.toml.before";
constexpr std::string_view kDownload = "update/download.zip";
constexpr std::string_view kDownloadPart = "update/download.zip.part";
constexpr std::string_view kProbe = "update/.probe";
constexpr std::string_view kLinkProbe = "update/.link-probe";

// a path relative to `base` as a string with forward slashes
std::string RelativeString(const fs::path& path, const fs::path& base) {
    const std::u8string u8 = path.lexically_relative(base).generic_u8string();
    return std::string(u8.begin(), u8.end());
}

// a folder's constant above, without its trailing slash, for the file system
std::string_view Folder(std::string_view dir) { return dir.substr(0, dir.size() - 1); }

std::string Join(std::string_view a, std::string_view b) { return std::string(a) + std::string(b); }

bool Exists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

std::optional<std::string> ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream text;
    text << in.rdbuf();
    if (in.bad()) return std::nullopt;
    return std::move(text).str();
}

// `text` written to `path` (made anew) and flushed to the disk, so a journal
// is there before the moves it lists, even after a power cut
bool WriteDurably(const fs::path& path, std::string_view text) {
#ifdef _WIN32
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0) f = nullptr;
#else
    FILE* f = std::fopen(path.c_str(), "wb");
#endif
    if (!f) return false;
    bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size() && std::fflush(f) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(f)) == 0;
#else
    ok = ok && fsync(fileno(f)) == 0;
#endif
    return std::fclose(f) == 0 && ok;
}

// a folder's entries made durable: on Linux a rename or a new file is only
// sure to be on the disk once its folder is flushed. Nothing on Windows.
void SyncFolder(const fs::path& dir) {
#ifdef _WIN32
    (void)dir;
#else
    const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd < 0) return;
    (void)::fsync(fd);
    ::close(fd);
#endif
}

// written whole or not at all: to a .tmp beside it, then renamed over it
bool WriteReplacing(const fs::path& path, std::string_view text) {
    fs::path tmp = path;
    tmp += ".tmp";
    if (!WriteDurably(tmp, text)) {
        std::error_code ec;
        fs::remove(tmp, ec);
        return false;
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    SyncFolder(path.parent_path());
    return true;
}

std::string Lowered(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return out;
}

// whether two commits are the same, one maybe longer: 7 hex digits at least
bool SameCommit(std::string_view a, std::string_view b) {
    const std::string x = Lowered(a), y = Lowered(b);
    if (x.size() < 7 || y.size() < 7) return false;
    return x.starts_with(y) || y.starts_with(x);
}

// the folders above `rel` (a path relative to root) that are left empty,
// deleted, up to root and never update/ itself
void PruneEmptyFolders(const fs::path& root, std::string_view rel) {
    std::string dir(rel);
    while (true) {
        const size_t slash = dir.rfind('/');
        if (slash == std::string::npos) return;
        dir.resize(slash);
        if (dir == kUpdate) return;
        const fs::path p = PathIn(root, dir);
        std::error_code ec;
        if (!fs::is_directory(p, ec) || ec || !fs::is_empty(p, ec) || ec) return;
        if (!fs::remove(p, ec) || ec) return;
    }
}

// one rename of a swap: never onto a file that's there, into a folder made
// for it if need be
std::error_code MoveOne(const fs::path& root, const Move& move, const Mover& mover) {
    const fs::path from = PathIn(root, move.from), to = PathIn(root, move.to);
    if (Exists(to)) return std::make_error_code(std::errc::file_exists);
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    if (ec) return ec;
    return mover(from, to);
}

// a replacing move (Move::keep): `to`'s file hard-linked at `keep`, the link
// flushed, then `from` renamed over `to`, which so always holds one of them
std::error_code ReplaceOne(const fs::path& root, const Move& move, const Mover& rename) {
    const fs::path from = PathIn(root, move.from), to = PathIn(root, move.to), keep = PathIn(root, move.keep);
    if (Exists(keep)) return std::make_error_code(std::errc::file_exists);
    if (!Exists(to) || !Exists(from)) return std::make_error_code(std::errc::no_such_file_or_directory);
    std::error_code ec;
    fs::create_directories(keep.parent_path(), ec);
    if (ec) return ec;
    fs::create_hard_link(to, keep, ec);
    if (ec) return ec;
    SyncFolder(keep.parent_path());
    return rename(from, to);
}

// a replacing move undone from whatever part of it (or of undoing it) was
// made: `to`'s file (the incoming one) linked back at `from`, then the kept
// one renamed back over `to`. Nothing to do without the kept one. `reverted`
// is set when `to` held the incoming file and holds the kept one again.
std::error_code UndoReplace(const fs::path& root, const Move& move, const Mover& rename, bool* reverted) {
    const fs::path from = PathIn(root, move.from), to = PathIn(root, move.to), keep = PathIn(root, move.keep);
    if (!Exists(keep)) return {};
    std::error_code ec;
    if (Exists(to)) {
        if (fs::equivalent(keep, to, ec) && !ec) {
            // linked, not yet replaced
            fs::remove(keep, ec);
            return ec;
        }
        if (!Exists(from)) {
            fs::create_directories(from.parent_path(), ec);
            if (ec) return ec;
            fs::create_hard_link(to, from, ec);
            if (ec) return ec;
            SyncFolder(from.parent_path());
        } else if (!fs::equivalent(from, to, ec) || ec) {
            // a third file: not this move's doing
            return std::make_error_code(std::errc::file_exists);
        }
    }
    if (const std::error_code failed = rename(keep, to)) return failed;
    if (reverted) *reverted = true;
    return {};
}

std::string Describe(const Move& move, std::error_code ec) {
    if (!move.keep.empty()) return "couldn't replace " + move.to + " with " + move.from + ": " + ec.message();
    return "couldn't move " + move.from + " to " + move.to + ": " + ec.message();
}

// every file a journal moves and where it is now, a line apiece
std::string WhereFilesAre(const fs::path& root, const std::vector<Move>& moves) {
    std::string out;
    for (const Move& m : moves) {
        if (Exists(PathIn(root, m.from))) {
            out += "  " + m.from + " is where it was\n";
        } else if (Exists(PathIn(root, m.to))) {
            out += "  " + m.from + " is at " + m.to + "\n";
        } else {
            out += "  " + m.from + " is in neither " + m.from + " nor " + m.to + "\n";
        }
        if (!m.keep.empty() && Exists(PathIn(root, m.keep))) out += "  " + m.to + "'s old file is at " + m.keep + "\n";
    }
    return out;
}

// whether the file system shows `move` made: its `to` is there and its
// `from` isn't, or, replacing, its kept copy is there. Only true of a move
// made and not undone when the moves after it in the journal are undone
// already, or weren't made.
bool LooksMade(const fs::path& root, const Move& move) {
    if (!move.keep.empty()) return Exists(PathIn(root, move.keep));
    return Exists(PathIn(root, move.to)) && !Exists(PathIn(root, move.from));
}

// moves[0, made) undone, newest first, each one only when LooksMade (an undo
// cut off partway left some undone already). `undid_executable` is set when
// a move of `executable` into place is undone. "" or why not.
std::string Undo(const fs::path& root, const std::vector<Move>& moves, size_t made, const Mover& mover,
                 std::string_view executable = {}, bool* undid_executable = nullptr) {
    while (made > 0) {
        const Move& m = moves[--made];
        if (!m.keep.empty()) {
            bool reverted = false;
            if (const std::error_code ec = UndoReplace(root, m, mover, &reverted)) {
                return "couldn't put " + m.keep + " back at " + m.to + ": " + ec.message();
            }
            if (reverted && undid_executable && !executable.empty() && m.to == executable) *undid_executable = true;
            PruneEmptyFolders(root, m.keep);
            continue;
        }
        if (LooksMade(root, m)) {
            const Move back{m.to, m.from};
            if (const std::error_code ec = MoveOne(root, back, mover)) return Describe(back, ec);
            if (undid_executable && !executable.empty() && m.to == executable) *undid_executable = true;
        }
        // its folders, even when it wasn't made: they may have been
        PruneEmptyFolders(root, m.to);
    }
    return "";
}

// update/swap.done: a byte appended for each move made, flushed to the disk
// after the rename, so RecoverIfInterrupted knows how many were made. Going
// back moves files round a circle (into place, previous/, previous.tmp/), so
// the file system alone can't say which moves were made.
class Progress {
public:
    explicit Progress(const fs::path& path) {
#ifdef _WIN32
        if (_wfopen_s(&file_, path.c_str(), L"wb") != 0) file_ = nullptr;
#else
        file_ = std::fopen(path.c_str(), "wb");
#endif
        ok_ = file_ != nullptr && Flush();
        SyncFolder(path.parent_path());
    }
    ~Progress() { Close(); }
    Progress(const Progress&) = delete;
    Progress& operator=(const Progress&) = delete;
    bool ok() const { return ok_; }
    // one more move made
    bool Mark() { return ok_ = ok_ && std::fputc('.', file_) != EOF && Flush(); }
    // before it's deleted, which Windows refuses while it's open
    void Close() {
        if (file_) std::fclose(file_);
        file_ = nullptr;
        ok_ = false;
    }

private:
    bool Flush() {
        if (std::fflush(file_) != 0) return false;
#ifdef _WIN32
        return _commit(_fileno(file_)) == 0;
#else
        return fsync(fileno(file_)) == 0;
#endif
    }
    FILE* file_ = nullptr;
    bool ok_ = false;
};

// what moves other than the executable's are made with: options.rename, tried
// again for options.retry_for
Mover Patient(const MoveOptions& options) {
    return options.retry_for.count() > 0 ? Retrying(options.rename, options.retry_for) : options.rename;
}

// A swap's moves made, journaled, then `state` put in place as two more
// moves: state.toml to state.toml.before (when there is one), and
// state.toml.next, written first, to state.toml. The executable's moves are
// made once, without retrying. A failed move undoes those made; see Swap.
std::string RunMoves(const fs::path& root, std::vector<Move> moves, const State& state, const MoveOptions& options) {
    const Mover patient = Patient(options);
    const std::string& executable = options.executable;
    const fs::path next = PathIn(root, kStateNext), journal = PathIn(root, kJournal);
    std::error_code ec;
    fs::remove(PathIn(root, kStateBefore), ec);
    if (!WriteDurably(next, WriteState(state))) {
        fs::remove(next, ec);
        return "couldn't write " + std::string(kStateNext);
    }
    if (Exists(PathIn(root, kState))) moves.push_back(Move{std::string(kState), std::string(kStateBefore)});
    moves.push_back(Move{std::string(kStateNext), std::string(kState)});

    const fs::path progress_path = PathIn(root, kProgress);
    // a stale one would say moves were made
    fs::remove(progress_path, ec);
    if (ec || !WriteReplacing(journal, WriteJournal(moves))) {
        fs::remove(next, ec);
        return "couldn't write " + std::string(kJournal);
    }
    Progress progress(progress_path);
    for (size_t i = 0; i < moves.size(); i++) {
        const Move& m = moves[i];
        const bool moves_executable = m.from == executable || m.to == executable;
        std::string error;
        size_t made = i;
        if (!progress.ok()) {
            error = "couldn't write " + std::string(kProgress);
        } else if (const std::error_code failed = m.keep.empty()
                                                      ? MoveOne(root, m, moves_executable ? options.rename : patient)
                                                      : ReplaceOne(root, m, options.rename)) {
            error = Describe(m, failed);
            // a replacing move's link may be there
            if (!m.keep.empty()) made = i + 1;
        } else if (!progress.Mark()) {
            error = "couldn't write " + std::string(kProgress);
            made = i + 1;
        } else {
            if (moves_executable) SyncFolder(root);
            continue;
        }
        progress.Close();
        if (made == i) PruneEmptyFolders(root, m.to);
        if (const std::string undo = Undo(root, moves, made, patient); !undo.empty()) {
            return error + ", and undoing the update failed too (" + undo +
                   "). band3 tries again when it starts. Where each file is:\n" + WhereFilesAre(root, moves);
        }
        SyncFolder(root);
        fs::remove(next, ec);
        fs::remove(journal, ec);
        fs::remove(progress_path, ec);
        return error;
    }
    progress.Close();
    SyncFolder(root);
    SyncFolder(PathIn(root, kUpdate));
    fs::remove(journal, ec);
    if (ec) {
        return "the update was made, but " + std::string(kJournal) + " couldn't be deleted (" + ec.message() +
               "), so band3 will undo it when it starts";
    }
    fs::remove(progress_path, ec);
    fs::remove(PathIn(root, kStateBefore), ec);
    for (const Move& m : moves) PruneEmptyFolders(root, m.from);
    return "";
}

// `path` read to its end: an antivirus scan of a fresh executable holds it
// until the scan's done, so after this its renames don't wait on one. "" or
// why not.
std::string ReadWhole(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return "it isn't there";
    std::ifstream in(path, std::ios::binary);
    if (!in) return "it can't be opened";
    std::vector<char> buffer(1 << 20);
    while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0) {
    }
    return in.bad() ? "it can't be read" : "";
}

// whether root's file `rel` can be hard-linked into update/, as a replacing
// move does: not on every file system (FAT, some network shares)
bool CanHardLink(const fs::path& root, std::string_view rel) {
    const fs::path probe = PathIn(root, kLinkProbe);
    std::error_code ec;
    fs::remove(probe, ec);
    fs::create_hard_link(PathIn(root, rel), probe, ec);
    if (ec) return false;
    fs::remove(probe, ec);
    return true;
}

// every file under `dir`, relative to it
std::vector<std::string> FilesUnder(const fs::path& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (it->is_regular_file(ec)) out.push_back(RelativeString(it->path(), dir));
    }
    std::ranges::sort(out);
    return out;
}

bool Contains(const std::vector<std::string>& list, std::string_view item) {
    return std::ranges::find(list, item) != list.end();
}

}

std::error_code Rename(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::rename(from, to, ec);
    return ec;
}

Mover Retrying(Mover mover, std::chrono::milliseconds how_long) {
    return [mover = std::move(mover), how_long](const fs::path& from, const fs::path& to) {
        const auto until = std::chrono::steady_clock::now() + how_long;
        while (true) {
            const std::error_code ec = mover(from, to);
            if (!ec || std::chrono::steady_clock::now() >= until) return ec;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    };
}

std::string_view ExecutableName() {
#ifdef _WIN32
    return "band3.exe";
#else
    return "band3";
#endif
}

fs::path PathIn(const fs::path& root, std::string_view relative) {
    return root / fs::path(std::u8string(reinterpret_cast<const char8_t*>(relative.data()), relative.size()));
}

bool Writable(const fs::path& root, std::string* why) {
    auto fail = [&](std::string reason) {
        if (why) *why = std::move(reason);
        return false;
    };
    std::error_code ec;
    fs::create_directories(PathIn(root, kUpdate), ec);
    if (ec) return fail("couldn't make band3's update folder: " + ec.message());
    const fs::path probe = PathIn(root, kProbe);
    {
        std::ofstream out(probe, std::ios::binary | std::ios::trunc);
        out << "band3";
        out.close();
        if (!out) {
            fs::remove(probe, ec);
            return fail("couldn't write a file in band3's update folder");
        }
    }
    fs::remove(probe, ec);
    if (ec) return fail("couldn't delete a file in band3's update folder: " + ec.message());
    if (why) why->clear();
    return true;
}

std::vector<std::string> InstalledFiles(const fs::path& root) {
    if (const auto files_txt = ReadText(PathIn(root, "files.txt"))) {
        auto list = ParseFileList(*files_txt);
        if (!list) return {};
        if (!Contains(*list, "files.txt")) list->push_back("files.txt");
        return *list;
    }
    std::vector<std::string> existing;
    std::error_code ec;
    for (auto it = fs::directory_iterator(root, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (it->is_regular_file(ec)) existing.push_back(RelativeString(it->path(), root));
    }
    for (const std::string& f : FilesUnder(PathIn(root, "licenses"))) existing.push_back("licenses/" + f);
#ifdef _WIN32
    return LegacyFileList(existing, true);
#else
    return LegacyFileList(existing, false);
#endif
}

SwapPlan PlanInstall(const fs::path& root, const std::vector<std::string>& new_files) {
    return PlanSwap(InstalledFiles(root), new_files, [&](const std::string& f) { return Exists(PathIn(root, f)); });
}

Unpacked Unpack(const fs::path& root, std::string_view zip, std::string_view expected_commit) {
    const fs::path into = PathIn(root, Folder(kNew));
    Unpacked out;
    std::error_code ec;
    auto fail = [&](std::string why) {
        std::error_code ignored;
        fs::remove_all(into, ignored);
        out.files.clear();
        out.commit.clear();
        out.error = std::move(why);
        return out;
    };
    fs::remove_all(into, ec);
    if (ec) return fail("couldn't empty " + std::string(kNew) + ": " + ec.message());

    std::string error;
    const auto entries = zip::List(zip, &error);
    if (!entries) return fail("the download isn't a zip band3 can read: " + error);

    // every entry checked before anything is written
    struct Item {
        std::string rel;
        const zip::Entry* entry;
        bool folder;
    };
    std::vector<Item> items;
    for (const zip::Entry& e : *entries) {
        if (e.name == "band3/") continue;
        const bool folder = e.name.ends_with('/');
        const auto rel = SafeEntry(folder ? std::string_view(e.name).substr(0, e.name.size() - 1) : e.name);
        if (!rel) return fail("the download has a file band3 won't unpack: " + e.name);
        items.push_back(Item{*rel, &e, folder});
    }

    fs::create_directories(into, ec);
    if (ec) return fail("couldn't make " + std::string(kNew) + ": " + ec.message());
    std::vector<std::string> extracted;
    std::set<std::string, std::less<>> seen;
    std::optional<std::string> files_txt, readme;
    for (const Item& item : items) {
        const fs::path path = PathIn(into, item.rel);
        if (item.folder) {
            fs::create_directories(path, ec);
            if (ec) return fail("couldn't make " + item.rel + ": " + ec.message());
            continue;
        }
        auto data = zip::Extract(zip, *item.entry, &error);
        if (!data) return fail("couldn't unpack " + item.rel + ": " + error);
        fs::create_directories(path.parent_path(), ec);
        if (ec) return fail("couldn't make the folder of " + item.rel + ": " + ec.message());
        if (!WriteDurably(path, *data)) return fail("couldn't write " + item.rel);
#ifndef _WIN32
        if (item.entry->unix_mode && (*item.entry->unix_mode & 0777)) {
            const auto mode = static_cast<fs::perms>(*item.entry->unix_mode & 0777) | fs::perms::owner_read |
                              fs::perms::owner_write;
            fs::permissions(path, mode, fs::perm_options::replace, ec);
            if (ec) return fail("couldn't set the permissions of " + item.rel + ": " + ec.message());
        }
        if (item.rel == ExecutableName()) {
            fs::permissions(path, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                            fs::perm_options::add, ec);
            if (ec) return fail("couldn't make " + item.rel + " executable: " + ec.message());
        }
#endif
        if (item.rel == "files.txt") files_txt = *data;
        if (item.rel == "README.txt") readme = *data;
        if (seen.insert(item.rel).second) extracted.push_back(item.rel);
    }

    if (files_txt) {
        auto list = ParseFileList(*files_txt);
        if (!list) return fail("the download's files.txt names a file band3 won't install");
        for (const std::string& f : *list) {
            if (!seen.contains(f)) return fail("the download's files.txt names " + f + ", which it hasn't got");
        }
        if (!Contains(*list, "files.txt")) list->push_back("files.txt");
        out.files = std::move(*list);
    } else {
        out.files = std::move(extracted);
    }

    if (!readme) return fail("the download has no README.txt to say which build it is");
    const auto commit = CommitOfReadme(*readme);
    if (!commit) return fail("the download's README.txt doesn't say which build it is");
    if (!SameCommit(*commit, expected_commit)) {
        return fail("the download is of " + *commit + ", not " + std::string(expected_commit));
    }
    out.commit = *commit;
    return out;
}

Unpacked UnpackDownload(const fs::path& root, std::string_view expected_commit) {
    const auto zip = ReadText(PathIn(root, kDownload));
    if (!zip) {
        Unpacked out;
        out.error = "couldn't read " + std::string(kDownload);
        return out;
    }
    return Unpack(root, *zip, expected_commit);
}

std::string Swap(const fs::path& root, const SwapPlan& plan, const State& state, const MoveOptions& options) {
    const std::string& exe = options.executable;
    const bool exe_out = Contains(plan.move_out, exe), exe_in = Contains(plan.move_in, exe);
    if (exe_out && !exe_in) return "the new build has no " + exe;
    if (exe_in) {
        if (const std::string why = ReadWhole(PathIn(root, Join(kNew, exe))); !why.empty()) {
            return "couldn't read the new build's " + exe + ": " + why;
        }
    }
    if (Exists(PathIn(root, kJournal))) return "an earlier update hasn't been undone yet (" + std::string(kJournal) + ")";

    // previous/ goes, so state.toml can't say it holds a build any more
    const fs::path state_path = PathIn(root, kState);
    if (const auto text = ReadText(state_path)) {
        if (auto old = ReadState(*text); old && old->complete) {
            old->complete = false;
            if (!WriteReplacing(state_path, WriteState(*old))) return "couldn't write " + std::string(kState);
        }
    }
    std::error_code ec;
    for (const std::string_view dir : {kPrevious, kPreviousTmp}) {
        fs::remove_all(PathIn(root, Folder(dir)), ec);
        if (ec) return "couldn't delete " + std::string(dir) + ": " + ec.message();
    }

    std::vector<Move> moves;
    for (const std::string& f : plan.move_out) {
        if (f != exe) moves.push_back(Move{f, Join(kPrevious, f)});
    }
    for (const std::string& f : plan.move_in) {
        if (f != exe) moves.push_back(Move{Join(kNew, f), f});
    }
    if (exe_out && exe_in && options.replace_executable && CanHardLink(root, exe)) {
        moves.push_back(Move{.from = Join(kNew, exe), .to = exe, .keep = Join(kPrevious, exe)});
    } else {
        if (exe_out) moves.push_back(Move{exe, Join(kPrevious, exe)});
        if (exe_in) moves.push_back(Move{Join(kNew, exe), exe});
    }
    return RunMoves(root, std::move(moves), state, options);
}

std::string GoBack(const fs::path& root, std::string_view date, const MoveOptions& options) {
    const std::string& exe = options.executable;
    const auto text = ReadText(PathIn(root, kState));
    const auto state = text ? ReadState(*text) : std::nullopt;
    if (!CanGoBack(state)) return "there's no build to go back to";
    if (Exists(PathIn(root, kJournal))) return "an earlier update hasn't been undone yet (" + std::string(kJournal) + ")";

    std::vector<std::string> current;
    for (const std::string& f : InstalledFiles(root)) {
        if (Exists(PathIn(root, f))) current.push_back(f);
    }
    const std::vector<std::string> previous = FilesUnder(PathIn(root, Folder(kPrevious)));
    if (current.empty() || previous.empty()) return "there's no build to go back to";
    const bool exe_out = Contains(current, exe), exe_in = Contains(previous, exe);
    if (exe_out && !exe_in) return "the build to go back to has no " + exe;
    if (exe_in) {
        if (const std::string why = ReadWhole(PathIn(root, Join(kPrevious, exe))); !why.empty()) {
            return "couldn't read the previous build's " + exe + ": " + why;
        }
    }

    std::error_code ec;
    fs::remove_all(PathIn(root, Folder(kPreviousTmp)), ec);
    if (ec) return "couldn't delete " + std::string(kPreviousTmp) + ": " + ec.message();

    std::vector<Move> moves;
    for (const std::string& f : current) {
        if (f != exe) moves.push_back(Move{f, Join(kPreviousTmp, f)});
    }
    for (const std::string& f : previous) {
        if (f != exe) moves.push_back(Move{Join(kPrevious, f), f});
    }
    if (exe_out && exe_in && options.replace_executable && CanHardLink(root, exe)) {
        moves.push_back(Move{.from = Join(kPrevious, exe), .to = exe, .keep = Join(kPreviousTmp, exe)});
    } else {
        if (exe_out) moves.push_back(Move{exe, Join(kPreviousTmp, exe)});
        if (exe_in) moves.push_back(Move{Join(kPrevious, exe), exe});
    }
    for (const std::string& f : current) moves.push_back(Move{Join(kPreviousTmp, f), Join(kPrevious, f)});

    const State back{
        .previous = state->current,
        .current = state->previous,
        .date = std::string(date),
        .complete = true,
    };
    return RunMoves(root, std::move(moves), back, options);
}

Recovery RecoverIfInterrupted(const fs::path& root, const MoveOptions& options) {
    Recovery out;
    const fs::path journal = PathIn(root, kJournal);
    if (!Exists(journal)) return out;
    out.recovered = true;
    const auto text = ReadText(journal);
    const auto moves = text ? ReadJournal(*text) : std::nullopt;
    if (!moves) {
        out.error = "band3's last update was cut off, and " + std::string(kJournal) +
                    ", which lists its moves, can't be read, so they can't be undone";
        return out;
    }
    // the moves swap.done counts, and the one after them when the file
    // system shows it made: cut off between its rename and swap.done's byte
    std::error_code ec;
    const fs::path progress = PathIn(root, kProgress);
    const uintmax_t counted = Exists(progress) ? fs::file_size(progress, ec) : 0;
    size_t made = static_cast<size_t>(std::min<uintmax_t>(ec ? 0 : counted, moves->size()));
    if (made < moves->size() && LooksMade(root, (*moves)[made])) made++;
    // and any folders made for a move that wasn't
    for (size_t i = moves->size(); i-- > made;) {
        PruneEmptyFolders(root, (*moves)[i].to);
        if (!(*moves)[i].keep.empty()) PruneEmptyFolders(root, (*moves)[i].keep);
    }
    const std::string undo = Undo(root, *moves, made, Patient(options), options.executable, &out.restart_needed);
    SyncFolder(root);
    if (!undo.empty()) {
        out.error = "band3's last update was cut off, and undoing it failed (" + undo + "). Where each file is:\n" +
                    WhereFilesAre(root, *moves);
        return out;
    }
    fs::remove(PathIn(root, kStateNext), ec);
    fs::remove(journal, ec);
    if (ec) {
        out.error = "band3's last update was undone, but " + std::string(kJournal) + " couldn't be deleted: " + ec.message();
    } else {
        fs::remove(progress, ec);
    }
    SyncFolder(PathIn(root, kUpdate));
    if (const auto readme = ReadText(PathIn(root, "README.txt"))) out.commit = CommitOfReadme(*readme).value_or("");
    return out;
}

std::string CleanUpAfterStart(const fs::path& root) {
    if (Exists(PathIn(root, kJournal))) return "";
    std::string first;
    for (const std::string_view rel : {Folder(kNew), Folder(kPreviousTmp), kDownload, kDownloadPart, kProbe, kStateNext, kStateBefore,
                                       kProgress, kLinkProbe, std::string_view("update/swap.toml.tmp")}) {
        std::error_code ec;
        fs::remove_all(PathIn(root, rel), ec);
        if (ec && first.empty()) first = "couldn't delete " + std::string(rel) + ": " + ec.message();
    }
    return first;
}

std::string FinishDownload(const fs::path& root, const Asset& asset) {
    return FinishFile(PathIn(root, kDownloadPart), PathIn(root, kDownload), asset);
}

std::string FinishFile(const fs::path& part, const fs::path& file, const Asset& asset) {
    std::error_code ec;
    auto fail = [&](std::string why) {
        std::error_code ignored;
        fs::remove(part, ignored);
        return why;
    };
    const uintmax_t size = fs::file_size(part, ec);
    if (ec) return fail("the download isn't there: " + ec.message());
    if (size != static_cast<uintmax_t>(asset.size)) {
        return fail("the download is " + std::to_string(size) + " bytes, not " + std::to_string(asset.size));
    }
    if (Sha256OfFile(part) != asset.sha256) return fail("the download doesn't match the SHA-256 it should have");
    fs::remove(file, ec);
    fs::rename(part, file, ec);
    if (ec) return fail("couldn't rename the download: " + ec.message());
    return "";
}

std::string Sha256OfFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    net::Sha256 hash;
    std::vector<char> buffer(1 << 20);
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto got = in.gcount();
        if (got > 0) hash.Update(std::string_view(buffer.data(), static_cast<size_t>(got)));
    }
    if (in.bad()) return "";
    return net::Hex(hash.Finish());
}

}
