#include "save_import.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <ctime>
#include <exception>
#include <fstream>
#include <functional>
#include <system_error>
#include "package_scan.h"
#include "profiles.h"
#include "stfs_reader.h"

namespace band3::save_import {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kSdkXuid = "B13EBABEBABEBABE";
constexpr std::string_view kTitle = "45410914";
constexpr std::string_view kSaveType = "00000001";
constexpr std::string_view kPackageName = "band3";
constexpr std::string_view kSaveFile = "save.dat";
// in a staged import and a backup: where it came from, written last, so a
// staged import without it is one cut short
constexpr std::string_view kSourceFile = "source.txt";
constexpr std::string_view kNoteFile = "note.txt";
// in a staged import and a backup: the profile's XUID (profiles.h)
constexpr std::string_view kXuidFile = "xuid.txt";
// in a backup: when its save was last written
constexpr std::string_view kWrittenFile = "written.txt";
// in a backup a start made: its number. Without it a backup is never deleted.
constexpr std::string_view kAutomaticFile = "automatic.txt";
// where a start makes a backup before giving it its name, and moves one it
// deletes: not a backup, and whatever is there is from a start cut short
constexpr std::string_view kUnfinishedFolder = "automatic.incomplete";

fs::path ImportFolder(const fs::path& user_data) { return user_data / "save_import"; }
fs::path PendingFolder(const fs::path& user_data) { return ImportFolder(user_data) / "pending"; }
fs::path LastResultFile(const fs::path& user_data) { return ImportFolder(user_data) / "last_result.txt"; }
fs::path BackupsFolder(const fs::path& user_data) { return user_data / "save_backups"; }

fs::path HeaderFile(const fs::path& package) {
    // <title>/00000001/band3 -> <title>/Headers/00000001/band3.header
    const fs::path title = package.parent_path().parent_path();
    return title / "Headers" / fs::path(kSaveType) / (std::string(kPackageName) + ".header");
}

std::optional<std::vector<uint8_t>> ReadFile(const fs::path& path, uint64_t max) {
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec || size > max) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<uint8_t> bytes(size);
    if (size && !in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size))) return std::nullopt;
    return bytes;
}

bool WriteFile(const fs::path& path, std::span<const uint8_t> bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    out.close();
    return bool(out);
}

bool WriteText(const fs::path& path, std::string_view text) {
    return WriteFile(path, std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

std::string ReadText(const fs::path& path) {
    auto bytes = ReadFile(path, 64 * 1024);
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
}

std::string Hex8(uint32_t v) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out(8, '0');
    for (int i = 7; i >= 0; i--, v >>= 4) out[size_t(i)] = kHex[v & 0xF];
    return out;
}

bool EqualsIgnoringCase(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// a path's last part as UTF-8 (string() throws on Windows for what the code page lacks)
std::string Name(const fs::path& path) {
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

bool IsXuidFolder(const std::string& name) {
    return name.size() == 16 && std::ranges::all_of(name, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); });
}

// a time as a backup's name; "" when it can't be told
std::string StampOf(std::time_t time) {
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &time) != 0) return "";
#else
    if (!localtime_r(&time, &local)) return "";
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d_%H%M%S", &local);
    return buf;
}

// when a file was last written, as StampOf's
std::string WrittenStamp(const fs::path& path) {
    std::error_code ec;
    const auto time = fs::last_write_time(path, ec);
    if (ec) return "";
#ifdef _LIBCPP_VERSION
    // libc++ (macOS's) has no clock_cast; its file_clock converts itself
    const auto system_time = std::chrono::file_clock::to_sys(time);
#else
    const auto system_time = std::chrono::clock_cast<std::chrono::system_clock>(time);
#endif
    return StampOf(std::time_t(
        std::chrono::duration_cast<std::chrono::seconds>(system_time.time_since_epoch()).count()));
}

// a folder in save_backups no backup has yet: <stamp>, or <stamp>-2 ...
fs::path FreeBackupFolder(const fs::path& user_data, std::string_view stamp) {
    std::error_code ec;
    const fs::path backups = BackupsFolder(user_data);
    fs::path folder = backups / fs::path(std::string(stamp));
    for (int n = 2; fs::exists(folder, ec); n++) {
        folder = backups / fs::path(std::string(stamp) + "-" + std::to_string(n));
    }
    return folder;
}

// makes `folder` a backup of `package`: a copy of it and its header, and the
// files that say what it is. "" or why not, with what was copied left there.
std::string CopyToBackup(const fs::path& package, const fs::path& folder, const std::string& note) {
    // a copy isn't written when the save was, on every system
    const std::string written = WrittenStamp(package / kSaveFile);
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) return "Couldn't make the backup folder: " + ec.message();
    fs::copy(package, folder / kPackageName, fs::copy_options::recursive, ec);
    if (ec) return "Couldn't back up the current save: " + ec.message();
    const fs::path header = HeaderFile(package);
    if (fs::is_regular_file(header, ec)) fs::copy_file(header, folder / (std::string(kPackageName) + ".header"), ec);
    // <XUID>/<title>/<type>/<package>: whose save it was
    const auto xuid = profiles::ParseXuid(Name(package.parent_path().parent_path().parent_path()));
    if (!WriteText(folder / kNoteFile, note) || !WriteText(folder / kWrittenFile, written) ||
        (xuid && !WriteText(folder / kXuidFile, profiles::XuidText(*xuid)))) {
        return "Couldn't back up the current save: the notes with it couldn't be written.";
    }
    return "";
}

std::optional<uint64_t> AutomaticNumber(const fs::path& backup) {
    const std::string text = ReadText(backup / kAutomaticFile);
    uint64_t number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error != std::errc() || end != text.data() + text.size()) return std::nullopt;
    return number;
}

// a folder itself, not a link or a junction to one elsewhere
bool IsRealFolder(const fs::path& path) {
    std::error_code ec;
    return fs::symlink_status(path, ec).type() == fs::file_type::directory;
}

// makes kUnfinishedFolder free; false when what's there can't go
bool ClearUnfinished(const fs::path& user_data) {
    const fs::path unfinished = BackupsFolder(user_data) / kUnfinishedFolder;
    std::error_code ec;
    if (IsRealFolder(unfinished)) fs::remove_all(unfinished, ec);
    return !fs::exists(fs::symlink_status(unfinished, ec));
}

// deletes an automatic backup, and nothing else; "" or why not
std::string DeleteAutomatic(const fs::path& user_data, const fs::path& backup) {
    if (backup.parent_path() != BackupsFolder(user_data) || !IsRealFolder(backup) || !AutomaticNumber(backup)) {
        return "it isn't an automatic backup any more";
    }
    // out of the list whole first: one half deleted would look like a backup
    // that's never deleted
    if (!ClearUnfinished(user_data)) return "an unfinished one is in the way";
    std::error_code ec;
    fs::rename(backup, BackupsFolder(user_data) / kUnfinishedFolder, ec);
    if (ec) return ec.message();
    ClearUnfinished(user_data);
    return "";
}

// the start's backup of one profile's save, `backups` being those there are
// and `number` the one it gets; nullopt for a profile without a save
std::optional<StartBackup> BackUpSave(const fs::path& user_data, uint64_t xuid, std::string_view stamp,
                                      const std::vector<Backup>& backups, uint64_t number) {
    const fs::path package = user_data / profiles::XuidText(xuid) / kTitle / kSaveType / kPackageName;
    std::error_code ec;
    if (!fs::is_regular_file(package / kSaveFile, ec)) return std::nullopt;
    StartBackup out;
    out.xuid = xuid;
    const uint64_t size = fs::file_size(package / kSaveFile, ec);
    const auto save = ReadFile(package / kSaveFile, kMaxSaveBytes);
    if (!save && (ec || size <= kMaxSaveBytes)) {
        out.problem = "The save couldn't be read.";
        return out;
    }
    uint32_t revision = 0;
    if (!save || !CheckSave(*save, &revision).empty()) {
        out.damaged = true;
        out.problem = "The save isn't one the game can read whole (" + std::to_string(size) +
                      " bytes, revision 0x" + Hex8(revision) + ").";
        return out;
    }

    // this profile's, newest first; of the automatic ones, by their numbers
    std::vector<const Backup*> own, automatic;
    for (const Backup& b : backups) {
        if (b.xuid != xuid) continue;
        own.push_back(&b);
        if (b.automatic) automatic.push_back(&b);
    }
    std::ranges::stable_sort(automatic, std::greater{}, [](const Backup* b) { return *b->automatic; });
    // starting without playing mustn't push the older saves out
    const auto has_save = [&](const std::vector<const Backup*>& list) {
        if (list.empty() || list[0]->size != save->size()) return false;
        const auto kept = ReadFile(list[0]->folder / kPackageName / kSaveFile, kMaxSaveBytes);
        return kept && SameProgress(*kept, *save);
    };
    if (has_save(automatic) || has_save(own)) return out;

    if (!ClearUnfinished(user_data)) {
        out.problem = "An unfinished backup is in the way, and couldn't be deleted.";
        return out;
    }
    const fs::path unfinished = BackupsFolder(user_data) / kUnfinishedFolder;
    out.problem = CopyToBackup(package, unfinished, "made when the game started");
    if (out.problem.empty() && ReadFile(unfinished / kPackageName / kSaveFile, kMaxSaveBytes) != save) {
        out.problem = "The copy isn't the same as the save.";
    }
    if (out.problem.empty() && !WriteText(unfinished / kAutomaticFile, std::to_string(number))) {
        out.problem = "Couldn't write the backup's number.";
    }
    if (out.problem.empty()) {
        const fs::path folder = FreeBackupFolder(user_data, stamp);
        fs::rename(unfinished, folder, ec);
        if (ec) {
            out.problem = "Couldn't give the backup its name: " + ec.message();
        } else {
            out.folder = folder;
        }
    }
    if (!out.problem.empty()) {
        ClearUnfinished(user_data);
        return out;
    }

    // the new one is in place: the oldest over the most kept go
    for (size_t i = kAutomaticKept - 1; i < automatic.size(); i++) {
        if (std::string why = DeleteAutomatic(user_data, automatic[i]->folder); why.empty()) {
            out.deleted++;
        } else {
            out.problem = "Couldn't delete the old backup " + automatic[i]->stamp + ": " + why;
        }
    }
    return out;
}

// the game's Rand2 (rb3-xenon, src/system/math/Rand2.cpp), whose low bytes
// scramble a save's scores
class ScoreScrambler {
public:
    // from the seed in the save, little-endian
    explicit ScoreScrambler(std::span<const uint8_t> seed)
        : state_(int32_t(uint32_t(seed[0]) | uint32_t(seed[1]) << 8 | uint32_t(seed[2]) << 16 |
                         uint32_t(seed[3]) << 24)) {
        if (state_ == 0) state_ = 1;
        if (state_ < 0) state_ = -state_;
    }
    uint8_t Next() {
        state_ = (state_ % 127773) * 16807 - (state_ / 127773) * 2836;
        if (state_ <= 0) state_ += 0x7FFFFFFF;
        return uint8_t(state_);
    }

private:
    int64_t state_;
};

// 2026-11-12_143005 as 2026-11-12 14:30:05 (a -2 after it stays)
std::string When(const std::string& stamp) {
    if (stamp.size() < 17 || stamp[10] != '_') return stamp;
    return stamp.substr(0, 10) + " " + stamp.substr(11, 2) + ":" + stamp.substr(13, 2) + ":" +
           stamp.substr(15, 2) + stamp.substr(17);
}

Inspection Problem(std::string why) {
    Inspection out;
    out.problem = std::move(why);
    return out;
}

Inspection InspectPackage(const fs::path& file, const content::PackageHeader& header) {
    if (header.title_id != content::kRb3TitleId) {
        if (header.title_id == 0x45410829) return Problem("This is a Rock Band package, not Rock Band 3's.");
        if (header.title_id == 0x45410869) return Problem("This is a Rock Band 2 package, not Rock Band 3's.");
        return Problem("This package is another game's (title " + Hex8(header.title_id) +
                       "), not Rock Band 3's (45410914).");
    }
    if (header.content_type != 1) {
        return Problem("This is a Rock Band 3 package, but not a save: it's downloadable content or "
                       "a song pack (content type " +
                       std::to_string(header.content_type) + ").");
    }
    std::string error;
    auto reader = content::StfsReader::Open(file, &error);
    if (!reader) return Problem("This package couldn't be read: " + error);
    const content::StfsReader::Node* save = nullptr;
    for (const auto& node : reader->nodes()) {
        if (!node.directory && node.parent == content::StfsReader::kNoParent &&
            EqualsIgnoringCase(node.name, kSaveFile)) {
            save = &node;
        }
    }
    if (!save) {
        return Problem("There's no save.dat in this package. Rock Band 3's own save is the package "
                       "named band3.");
    }
    if (save->length > kMaxSaveBytes) return Problem("The save.dat in this package is too big to be a save.");
    content::StfsReader::Blocks blocks;
    std::vector<uint8_t> bytes(save->length);
    size_t got = 0;
    if (!reader->FileBlocks(*save, &blocks) || !reader->Read(blocks, save->length, 0, bytes, &got) ||
        got != bytes.size()) {
        return Problem("The save.dat in this package couldn't be read: the package is damaged.");
    }
    Inspection out;
    out.package = true;
    out.problem = CheckSave(bytes, &out.revision);
    out.ok = out.problem.empty();
    if (out.ok) out.save = std::move(bytes);
    return out;
}

}  // namespace

std::string CheckSave(std::span<const uint8_t> save, uint32_t* revision) {
    if (save.size() < 8) return "This file is too small to be a Rock Band 3 save.";
    if (save.size() > kMaxSaveBytes) return "This file is too big to be a Rock Band 3 save.";
    // little-endian on the 360 as well: FixedSizeSaveableStream writes it so
    const uint32_t rev = uint32_t(save[0]) | uint32_t(save[1]) << 8 | uint32_t(save[2]) << 16 |
                         uint32_t(save[3]) << 24;
    if (revision) *revision = rev;
    // far from any revision: not a save at all
    if (rev < 0x40 || rev > 0x200) {
        return "This doesn't look like a Rock Band 3 save. Pick the band3 save package copied from "
               "the 360, or the save.dat inside it.";
    }
    if (rev < kOldestRevision) {
        return "This save is from an older version of Rock Band 3 (revision 0x" + Hex8(rev).substr(6) +
               "). Load it once on the 360 with the game updated, then copy it again.";
    }
    if (rev > kNewestRevision) {
        return "This save is newer (revision 0x" + Hex8(rev).substr(6) +
               ") than the Rock Band 3 band3 runs can read.";
    }
    if (rev == kNewestRevision && save.size() < kNewestSaveBytes) {
        return "This save isn't whole: it has " + std::to_string(save.size()) + " of its " +
               std::to_string(kNewestSaveBytes) + " bytes.";
    }
    return "";
}

Inspection Inspect(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return Problem("That isn't a file band3 can open.");
    std::vector<uint8_t> head(content::kHeaderBytes);
    {
        std::ifstream in(file, std::ios::binary);
        if (!in) return Problem("The file couldn't be opened.");
        in.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
        head.resize(size_t(in.gcount()));
    }
    if (auto header = content::ParsePackageHeader(head)) return InspectPackage(file, *header);
    auto bytes = ReadFile(file, kMaxSaveBytes);
    if (!bytes) {
        return Problem(fs::file_size(file, ec) > kMaxSaveBytes ? "This file is too big to be a Rock Band 3 save."
                                                               : "The file couldn't be read.");
    }
    Inspection out;
    out.problem = CheckSave(*bytes, &out.revision);
    out.ok = out.problem.empty();
    if (out.ok) out.save = std::move(*bytes);
    return out;
}

std::string Stage(const fs::path& user_data, std::span<const uint8_t> save, std::string_view source,
                  uint64_t xuid) {
    if (std::string why = CheckSave(save); !why.empty()) return why;
    std::error_code ec;
    const fs::path staging = ImportFolder(user_data) / "staging";
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec) return "Couldn't make the import folder: " + ec.message();
    if (!WriteFile(staging / kSaveFile, save) ||
        (xuid && !WriteText(staging / kXuidFile, profiles::XuidText(xuid))) ||
        !WriteText(staging / kSourceFile, source)) {
        fs::remove_all(staging, ec);
        return "Couldn't write the import to the user data folder.";
    }
    const fs::path pending = PendingFolder(user_data);
    fs::remove_all(pending, ec);
    fs::rename(staging, pending, ec);
    if (ec) {
        fs::remove_all(staging, ec);
        return "Couldn't stage the import: " + ec.message();
    }
    fs::remove(LastResultFile(user_data), ec);
    return "";
}

std::optional<Pending> FindPending(const fs::path& user_data) {
    const fs::path pending = PendingFolder(user_data);
    std::error_code ec;
    if (!fs::is_regular_file(pending / kSaveFile, ec) || !fs::is_regular_file(pending / kSourceFile, ec)) {
        return std::nullopt;
    }
    return Pending{ReadText(pending / kSourceFile),
                   profiles::ParseXuid(ReadText(pending / kXuidFile)).value_or(0)};
}

bool CancelPending(const fs::path& user_data) {
    std::error_code ec;
    const bool had = fs::exists(PendingFolder(user_data), ec);
    fs::remove_all(PendingFolder(user_data), ec);
    fs::remove(LastResultFile(user_data), ec);
    return had;
}

std::string LastProblem(const fs::path& user_data) { return ReadText(LastResultFile(user_data)); }

fs::path SavePackageFolder(const fs::path& user_data) {
    std::error_code ec;
    fs::path found;
    for (const auto& entry : fs::directory_iterator(user_data, ec)) {
        const std::string name = Name(entry.path());
        if (!entry.is_directory(ec) || !IsXuidFolder(name)) continue;
        if (!fs::is_directory(entry.path() / kTitle, ec)) continue;
        if (EqualsIgnoringCase(name, kSdkXuid)) return entry.path() / kTitle / kSaveType / kPackageName;
        if (found.empty()) found = entry.path();
    }
    const fs::path profile = found.empty() ? user_data / kSdkXuid : found;
    return profile / kTitle / kSaveType / kPackageName;
}

std::vector<uint8_t> SaveHeader() {
    // XCONTENT_AGGREGATE_DATA, big-endian: device ID, content type, display
    // name (UTF-16, 128), file name (42), padding, XUID (8, at 0x138), title ID
    std::vector<uint8_t> h(0x148, 0);
    h[3] = 1;  // the hard drive
    h[7] = 1;  // a save
    const std::string_view display = "Rock Band 3";
    for (size_t i = 0; i < display.size(); i++) h[8 + i * 2 + 1] = uint8_t(display[i]);
    for (size_t i = 0; i < kPackageName.size(); i++) h[0x108 + i] = uint8_t(kPackageName[i]);
    h[0x140] = 0x45;
    h[0x141] = 0x41;
    h[0x142] = 0x09;
    h[0x143] = 0x14;
    return h;
}

bool SameProgress(std::span<const uint8_t> a, std::span<const uint8_t> b) {
    if (std::ranges::equal(a, b)) return true;
    if (a.size() != kNewestSaveBytes || b.size() != kNewestSaveBytes) return false;
    uint32_t revision = 0;
    if (!CheckSave(a, &revision).empty() || revision != kNewestRevision) return false;
    constexpr size_t kSeedBytes = 4;
    constexpr size_t kScoresEnd = kScoresAt + kSeedBytes + kScoresBytes;
    static_assert(kScoresEnd < kNewestSaveBytes);
    // all but the scores (the revision too)
    if (!std::ranges::equal(a.first(kScoresAt), b.first(kScoresAt)) ||
        !std::ranges::equal(a.subspan(kScoresEnd), b.subspan(kScoresEnd))) {
        return false;
    }
    ScoreScrambler scramble_a(a.subspan(kScoresAt, kSeedBytes)), scramble_b(b.subspan(kScoresAt, kSeedBytes));
    for (size_t i = kScoresAt + kSeedBytes; i < kScoresEnd; i++) {
        if ((a[i] ^ scramble_a.Next()) != (b[i] ^ scramble_b.Next())) return false;
    }
    return true;
}

ApplyResult ApplyPending(const fs::path& user_data, std::string_view stamp) {
    ApplyResult result;
    const auto pending = FindPending(user_data);
    if (!pending) return result;
    result.nothing = false;
    result.source = pending->source;
    std::error_code ec;
    auto fail = [&](std::string why) {
        result.problem = std::move(why);
        WriteText(LastResultFile(user_data), result.problem);
        return result;
    };

    const fs::path staged = PendingFolder(user_data) / kSaveFile;
    const auto save = ReadFile(staged, kMaxSaveBytes);
    if (!save) return fail("The staged save couldn't be read.");
    if (std::string why = CheckSave(*save); !why.empty()) return fail(why);

    const fs::path package = pending->xuid ? user_data / profiles::XuidText(pending->xuid) / kTitle /
                                                 kSaveType / kPackageName
                                           : SavePackageFolder(user_data);
    const fs::path header = HeaderFile(package);
    const fs::path current = package / kSaveFile;

    // the save it replaces, copied first; the original stays until the new
    // one is in place
    if (fs::is_regular_file(current, ec)) {
        const fs::path backup = FreeBackupFolder(user_data, stamp);
        if (std::string why = CopyToBackup(package, backup, "before importing " + pending->source); !why.empty()) {
            fs::remove_all(backup, ec);
            return fail(std::move(why));
        }
        result.backup = backup;
    }

    fs::create_directories(package, ec);
    if (ec) return fail("Couldn't make the save folder: " + ec.message());
    // the SDK lists content by its headers; a new profile has none yet
    if (!fs::is_regular_file(header, ec)) {
        fs::create_directories(header.parent_path(), ec);
        if (ec || !WriteFile(header, SaveHeader())) return fail("Couldn't write the save's header.");
    }
    const fs::path incoming = package / (std::string(kSaveFile) + ".new");
    if (!WriteFile(incoming, *save)) {
        fs::remove(incoming, ec);
        return fail("Couldn't write the imported save to the save folder.");
    }
    fs::rename(incoming, current, ec);
    if (ec) {
        const std::string why = ec.message();
        fs::remove(incoming, ec);
        return fail("Couldn't put the imported save in place: " + why);
    }
    fs::remove_all(PendingFolder(user_data), ec);
    fs::remove(LastResultFile(user_data), ec);
    result.applied = true;
    return result;
}

std::string NowStamp() {
    return StampOf(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
}

std::vector<Backup> Backups(const fs::path& user_data) {
    std::vector<Backup> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(BackupsFolder(user_data), ec)) {
        const fs::path save = entry.path() / kPackageName / kSaveFile;
        if (!fs::is_regular_file(save, ec) || Name(entry.path()) == kUnfinishedFolder) continue;
        Backup b;
        b.folder = entry.path();
        b.stamp = Name(entry.path());
        b.size = fs::file_size(save, ec);
        b.note = ReadText(entry.path() / kNoteFile);
        b.xuid = profiles::ParseXuid(ReadText(entry.path() / kXuidFile)).value_or(0);
        b.written = ReadText(entry.path() / kWrittenFile);
        b.automatic = AutomaticNumber(entry.path());
        out.push_back(std::move(b));
    }
    std::ranges::sort(out, std::greater{}, &Backup::stamp);
    return out;
}

BackupText Describe(const Backup& backup, std::string_view profile) {
    BackupText out;
    // which evening it's from is when the save was written, not copied
    out.label = backup.written.empty() ? "Backed up " + When(backup.stamp) : "Saved " + When(backup.written);
    if (!profile.empty()) out.label += " (" + std::string(profile) + ")";
    if (backup.automatic) {
        out.detail = "Automatic backup";
    } else {
        out.detail = backup.note.empty() ? "Backup" : "Backup " + backup.note;
    }
    // without the -2 of a second one made in the same start
    if (!backup.written.empty()) out.detail += ", made " + When(backup.stamp.substr(0, 17));
    return out;
}

std::vector<StartBackup> BackUpSaves(const fs::path& user_data, std::string_view stamp) {
    std::vector<StartBackup> out;
    // the start goes on whatever happens here: some of the standard library's
    // file functions throw though asked not to (a folder's next entry)
    const auto guarded = [&out](uint64_t xuid, const auto& work) {
        try {
            work();
        } catch (const std::exception& error) {
            out.push_back(StartBackup{.xuid = xuid, .problem = error.what()});
        }
    };
    guarded(0, [&] {
        ClearUnfinished(user_data);
        const std::vector<Backup> backups = Backups(user_data);
        uint64_t number = 0;
        for (const Backup& b : backups) number = std::max(number, b.automatic.value_or(0));
        for (const uint64_t xuid : profiles::ProfileFolders(user_data)) {
            // no profile's: 0 is a backup that doesn't say whose it was
            if (xuid == 0) continue;
            number++;
            guarded(xuid, [&] {
                if (auto done = BackUpSave(user_data, xuid, stamp, backups, number)) out.push_back(std::move(*done));
            });
        }
    });
    return out;
}

std::string StageRestore(const fs::path& user_data, const Backup& backup, uint64_t xuid) {
    const auto save = ReadFile(backup.folder / kPackageName / kSaveFile, kMaxSaveBytes);
    if (!save) return "The backup's save couldn't be read.";
    return Stage(user_data, *save, "the backup from " + backup.stamp, xuid ? xuid : backup.xuid);
}

}
