#include "save_import.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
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
        const fs::path backups = BackupsFolder(user_data);
        fs::path backup = backups / fs::path(std::string(stamp));
        for (int n = 2; fs::exists(backup, ec); n++) {
            backup = backups / fs::path(std::string(stamp) + "-" + std::to_string(n));
        }
        fs::create_directories(backup, ec);
        if (ec) return fail("Couldn't make the backup folder: " + ec.message());
        fs::copy(package, backup / kPackageName, fs::copy_options::recursive, ec);
        if (ec) {
            fs::remove_all(backup, ec);
            return fail("Couldn't back up the current save: " + ec.message());
        }
        if (fs::is_regular_file(header, ec)) fs::copy_file(header, backup / (std::string(kPackageName) + ".header"), ec);
        WriteText(backup / kNoteFile, "before importing " + pending->source);
        // <XUID>/<title>/<type>/<package>: whose save it was
        if (const auto xuid = profiles::ParseXuid(Name(package.parent_path().parent_path().parent_path()))) {
            WriteText(backup / kXuidFile, profiles::XuidText(*xuid));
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
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d_%H%M%S", &local);
    return buf;
}

std::vector<Backup> Backups(const fs::path& user_data) {
    std::vector<Backup> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(BackupsFolder(user_data), ec)) {
        const fs::path save = entry.path() / kPackageName / kSaveFile;
        if (!fs::is_regular_file(save, ec)) continue;
        Backup b;
        b.folder = entry.path();
        b.stamp = Name(entry.path());
        b.size = fs::file_size(save, ec);
        b.note = ReadText(entry.path() / kNoteFile);
        b.xuid = profiles::ParseXuid(ReadText(entry.path() / kXuidFile)).value_or(0);
        out.push_back(std::move(b));
    }
    std::ranges::sort(out, std::greater{}, &Backup::stamp);
    return out;
}

std::string StageRestore(const fs::path& user_data, const Backup& backup, uint64_t xuid) {
    const auto save = ReadFile(backup.folder / kPackageName / kSaveFile, kMaxSaveBytes);
    if (!save) return "The backup's save couldn't be read.";
    return Stage(user_data, *save, "the backup from " + backup.stamp, xuid ? xuid : backup.xuid);
}

}
