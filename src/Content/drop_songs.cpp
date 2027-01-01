#include "drop_songs.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <memory>
#include <span>
#include <thread>
#include <utility>
#include "clonehero_songs.h"
#include "package_files.h"
#include "package_scan.h"
#include "song_zip.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace band3::content::drop {

namespace fs = std::filesystem;
using song_zip::FromUtf8;
using song_zip::LowerAscii;
using song_zip::Utf8;

namespace {

constexpr size_t kChunk = size_t{1} << 20;
// a songs.dta bigger than this isn't one
constexpr uint64_t kMaxDta = uint64_t{16} << 20;
constexpr uint32_t kSavedGame = 1, kDiscGame = 0x7000, kInstalledGame = 0x4000, kTitleUpdate = 0xB0000;

enum class Format { kUnknown, kPackage, kSng, kZip, kArchive, kPs3Package };

Format FormatOf(std::string_view head) {
    using namespace std::string_view_literals;
    if (head.starts_with("CON "sv) || head.starts_with("LIVE"sv) || head.starts_with("PIRS"sv)) return Format::kPackage;
    if (head.starts_with("SNGPKG"sv)) return Format::kSng;
    if (head.starts_with("PK\x03\x04"sv) || head.starts_with("PK\x05\x06"sv)) return Format::kZip;
    if (head.starts_with("Rar!\x1a\x07"sv) || head.starts_with("7z\xbc\xaf\x27\x1c"sv)) return Format::kArchive;
    if (head.starts_with("\x7fPKG"sv)) return Format::kPs3Package;
    return Format::kUnknown;
}

bool EndsWithAny(std::string_view name, std::initializer_list<std::string_view> ends) {
    return std::ranges::any_of(ends, [&](std::string_view end) { return name.ends_with(end); });
}

// what a name says a file is, for those without a song in them
std::optional<Other> OtherByName(std::string_view name) {
    const std::string lower = LowerAscii(name);
    if (EndsWithAny(lower, {"_ps3", ".edat"})) return Other::kPs3;
    if (EndsWithAny(lower, {"_wii", ".wad"})) return Other::kWii;
    if (EndsWithAny(lower, {".iso", ".xiso"})) return Other::kDiscImage;
    if (EndsWithAny(lower, {".xex", ".xexp", ".ark", ".hdr"})) return Other::kGameVersion;
    if (EndsWithAny(lower, {".rar", ".7z"})) return Other::kArchive;
    return std::nullopt;
}

// what a Clone Hero song is converted from; its videos and pictures but the
// album's aren't used, so aren't copied
bool IsSongFile(std::string_view name) {
    const std::string lower = LowerAscii(name);
    if (EndsWithAny(lower, {".ini", ".mid", ".midi", ".chart", ".ogg", ".opus", ".mp3", ".wav", ".flac"})) return true;
    return lower == "album.png" || lower == "album.jpg" || lower == "album.jpeg";
}

// the names a content scan leaves out (package_scan.h's IsSetAside), of a file
// in a zip, whose name needn't be one a path can hold
bool IsLeftOut(std::string_view name) {
    return EndsWithAny(name, {kPartialSuffix, kPendingSuffix, kReplacedSuffix, kSetAsideSuffix, kSetAsideRequestSuffix});
}

// a song's name for the player: a file's without its extension
std::string SongName(std::string_view name, bool folder) {
    return folder ? std::string(name) : Utf8(FromUtf8(name).stem());
}

// what a system keeps at the top of a drive: deleted songs aren't songs
bool IsSystemFolder(std::string_view name) {
    const std::string lower = LowerAscii(name);
    return lower == "$recycle.bin" || lower == "system volume information" || lower.starts_with(".trash");
}

// a file no package or zip would be called, so it needn't be opened
bool IsPlainFile(std::string_view name) {
    return IsSongFile(name) || EndsWithAny(LowerAscii(name), {".txt", ".png", ".jpg", ".jpeg", ".mp4", ".webm", ".avi",
                                                              ".mkv", ".url", ".lnk", ".dll", ".exe", ".pdf", ".html"});
}

std::string ReadHead(const fs::path& path) {
    std::string head(kHeaderBytes, '\0');
    std::ifstream file(path, std::ios::binary);
    file.read(head.data(), std::streamsize(head.size()));
    head.resize(size_t(std::max<std::streamsize>(file.gcount(), 0)));
    return head;
}

std::optional<PackageHeader> HeaderOf(std::string_view head) {
    return ParsePackageHeader(std::span(reinterpret_cast<const uint8_t*>(head.data()), head.size()));
}

bool IsRb3Title(uint32_t title) { return std::ranges::find(kRb3TitleIds, title) != std::end(kRb3TitleIds); }

// a package's songs; none when it has no songs.dta. `save` is whether it's a
// saved game, which is a CON of RB3's as a custom song is.
std::vector<DtaSong> SongsOf(const fs::path& package, bool& save) {
    save = false;
    const auto files = PackageFiles::Open(package);
    if (!files) return {};
    const auto size = files->Size("songs\\songs.dta");
    if (!size || *size > kMaxDta) {
        save = files->Size("save.dat").has_value();
        return {};
    }
    std::string text(size_t(*size), '\0');
    if (!files->Read("songs\\songs.dta", 0, std::span(reinterpret_cast<uint8_t*>(text.data()), text.size()))) return {};
    return ParseSongsDta(text);
}

// a file's CRC-32, and none when it can't be read
std::optional<uint32_t> CrcOf(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    std::string bytes(kChunk, '\0');
    uint32_t crc = 0;
    while (file) {
        file.read(bytes.data(), std::streamsize(bytes.size()));
        crc = zip::Crc32(std::string_view(bytes.data(), size_t(file.gcount())), crc);
    }
    if (!file.eof()) return std::nullopt;
    return crc;
}

// whether path is folder or in it, however either is spelled
bool IsWithin(const fs::path& path, const fs::path& folder) {
    std::error_code ec;
    for (fs::path at = path; !at.empty(); at = at.parent_path()) {
        if (fs::equivalent(at, folder, ec) && !ec) return true;
        if (at == at.parent_path()) break;
    }
    return false;
}

// `name` with a number before its extension: "Song (2).sng"
std::string Numbered(std::string_view name, int number, bool folder) {
    const std::string suffix = " (" + std::to_string(number) + ")";
    const size_t dot = name.rfind('.');
    if (folder || dot == name.npos || dot == 0 || name.size() - dot > 6) return std::string(name) + suffix;
    return std::string(name.substr(0, dot)) + suffix + std::string(name.substr(dot));
}

// a song's name as compared: without case, or the number Numbered gave it
std::string BaseName(std::string_view name) {
    std::string lower = LowerAscii(name);
    if (const size_t open = lower.rfind(" ("); open != lower.npos && open > 0 && lower.ends_with(')')) {
        const std::string_view number = std::string_view(lower).substr(open + 2, lower.size() - open - 3);
        if (!number.empty() && std::ranges::all_of(number, [](char c) { return c >= '0' && c <= '9'; })) {
            lower.resize(open);
        }
    }
    return lower;
}

fs::path WithSuffix(const fs::path& path) {
    fs::path part = path;
    part += fs::path(kPartSuffix);
    return part;
}

// Windows can hold a file just written for a moment (a virus scanner)
std::error_code Rename(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    for (int tries = 0; tries < 10; tries++) {
        fs::rename(from, to, ec);
        if (!ec) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return ec;
}

// a folder of our own making: the files in it, then itself; never what's below
// (there's nothing), nor through a link
void RemovePart(const fs::path& part) {
    std::error_code ec;
    if (fs::symlink_status(part, ec).type() == fs::file_type::directory) {
        std::vector<fs::path> files;
        for (fs::directory_iterator it(part, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e;
            if (it->symlink_status(e).type() == fs::file_type::regular) files.push_back(it->path());
        }
        for (const fs::path& file : files) fs::remove(file, ec);
    }
    fs::remove(part, ec);
}

struct SongFile {
    std::string name;  // what it'll be called
    fs::path path;     // the file, or
    zip::Entry entry;  // what's in the zip
    uint64_t size = 0;
};

// something in a drop that may be a song
struct Found {
    enum class Kind { kPackage, kSng, kFolder };
    Kind kind = Kind::kPackage;
    fs::path source;  // the file or folder; the zip it's in
    bool zipped = false;
    std::vector<SongFile> files;  // one, but for kFolder
    std::string name;
    uint64_t size = 0;
    bool in_place = false;  // in a content folder already
    std::optional<PackageHeader> header;
    std::vector<DtaSong> songs;  // a package's, once read
};

struct InnerZip {
    fs::path zip;
    zip::Entry entry;
    std::string name;
};

// the content of a drop
struct Look {
    std::vector<Found> found;
    std::vector<InnerZip> inner;
    std::vector<fs::path> ask;
};

class Run {
public:
    Run(const Places& places, Report& report) : places_(places), report_(report) {}

    void Do(const std::vector<fs::path>& dropped, Choice choice);

private:
    bool Stop() const { return places_.stop && places_.stop(); }
    void Note(std::string line) { report_.log.push_back(std::move(line)); }
    void Failed(const std::string& name, const std::string& why, size_t songs = 1) {
        report_.failed += songs;
        report_.problems.push_back(name + ": " + why);
    }
    void NoteOther(Other other, const std::string& name) { report_.others.emplace(other, name); }

    bool InPlace(const fs::path& path) const;
    void LookAtFile(const fs::path& path, bool in_place, bool alone, Look& look);
    // false when there's too much, with `limit`
    bool LookInFolder(const fs::path& folder, bool in_place, bool limit, Look& look);
    void LookInZip(const fs::path& zip, const std::string& name, bool inner, Look& look);
    bool TooMuch(const Look& look, size_t from) const;

    const Library& TheLibrary();
    const std::vector<clonehero::FoundSong>& ConvertedSongs();
    // whether to leave it out, having counted why
    bool HavePackage(const Found& song);
    bool HaveSource(const Found& song);
    bool SameSong(const Found& song, const clonehero::FoundSong& known) const;
    void TakeInPlace(Found& song);

    void Take(std::vector<Found>& found, uint64_t also);
    void Copy(Found& song, song_zip::Budget& budget);
    std::string CopyFile(const fs::path& from, uint64_t size, const fs::path& to);
    std::string CopyOne(const Found& song, const SongFile& file, const fs::path& to, song_zip::Budget& budget);
    std::string FreeName(std::string name, bool folder, size_t inside) const;
    bool MakeFolder();

    const Places& places_;
    Report& report_;
    fs::path added_;  // LongPath
    std::unique_ptr<DropLock> lock_;
    std::optional<Library> library_;
    std::optional<std::vector<clonehero::FoundSong>> converted_;
    std::set<std::string> taken_;  // content IDs copied in this drop
    std::map<std::string, song_zip::Budget> budgets_;
    bool full_ = false;  // the drive
};

bool Run::InPlace(const fs::path& path) const {
    for (const auto* folders : {&places_.content_folders, &places_.own_folders}) {
        for (const fs::path& folder : *folders) {
            if (IsWithin(path, folder)) return true;
        }
    }
    return false;
}

void Run::LookAtFile(const fs::path& path, bool in_place, bool alone, Look& look) {
    const std::string name = Utf8(path.filename());
    if (IsSetAside(path) || (!alone && IsPlainFile(name))) return;
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec) {
        Failed(name, "it can't be read");
        return;
    }
    const std::string head = ReadHead(path);
    Found song{.source = path, .name = name, .size = size, .in_place = in_place};
    song.files.push_back({.name = name, .path = path, .size = size});
    switch (FormatOf(head)) {
        case Format::kPackage: {
            song.header = HeaderOf(head);
            if (!song.header) return;
            const uint32_t type = song.header->content_type;
            if (type == kDiscGame || type == kInstalledGame) return NoteOther(Other::kDiscImage, name);
            if (type == kTitleUpdate) return NoteOther(Other::kGameVersion, name);
            bool save = false;
            song.songs = SongsOf(path, save);
            if (save) return NoteOther(Other::kSave, name);
            if (song.songs.empty() || !IsRb3Title(song.header->title_id)) {
                Note(name + ": a package without songs for Rock Band 3");
                return;
            }
            break;
        }
        case Format::kSng:
            song.kind = Found::Kind::kSng;
            // what the look for Clone Hero songs goes by
            if (!LowerAscii(name).ends_with(".sng")) {
                song.name += ".sng";
                song.in_place = false;
            }
            break;
        case Format::kZip:
            return LookInZip(path, name, false, look);
        case Format::kArchive:
            return NoteOther(Other::kArchive, name);
        case Format::kPs3Package:
            return NoteOther(Other::kPs3, name);
        case Format::kUnknown:
            if (const auto other = OtherByName(name)) NoteOther(*other, name);
            return;
    }
    look.found.push_back(std::move(song));
}

bool Run::TooMuch(const Look& look, size_t from) const {
    size_t songs = 0;
    uint64_t bytes = 0;
    for (size_t i = from; i < look.found.size(); i++) {
        if (look.found[i].in_place) continue;
        songs++;
        bytes += look.found[i].size;
    }
    return songs > places_.ask_songs || bytes > places_.ask_bytes;
}

bool Run::LookInFolder(const fs::path& folder, bool in_place, bool limit, Look& look) {
    const size_t from = look.found.size();
    std::vector<std::pair<fs::path, bool>> folders{{folder, in_place}};
    while (!folders.empty() && !Stop()) {
        const auto [dir, there] = std::move(folders.back());
        folders.pop_back();
        std::error_code ec;
        fs::directory_iterator it(dir, ec);
        if (ec) {
            Failed(Utf8(dir.filename()), "the folder can't be read", 0);
            continue;
        }
        std::vector<std::pair<fs::path, bool>> below;
        std::vector<SongFile> files;
        std::vector<std::string> names;
        for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
            std::error_code e;
            // links and junctions aren't followed, as in a content scan
            const auto type = it->symlink_status(e).type();
            if (type == fs::file_type::directory) {
                if (IsSetAside(it->path()) || IsSystemFolder(Utf8(it->path().filename()))) continue;
                below.emplace_back(it->path(), there || InPlace(it->path()));
            } else if (type == fs::file_type::regular) {
                names.push_back(Utf8(it->path().filename()));
                files.push_back({.name = names.back(), .path = it->path(), .size = it->file_size(e)});
            }
        }
        if (ec) Failed(Utf8(dir.filename()), "some of the folder couldn't be read", 0);
        // in name order, whatever order the drive lists them in
        std::ranges::sort(files, {}, &SongFile::name);
        std::ranges::sort(below, std::greater<>());
        folders.insert(folders.end(), below.begin(), below.end());
        if (clonehero::IsSongFolderListing(names)) {
            std::erase_if(files, [](const SongFile& f) { return !IsSongFile(f.name); });
            Found song{.kind = Found::Kind::kFolder, .source = dir, .name = Utf8(dir.filename()), .in_place = there};
            for (const SongFile& f : files) song.size += f.size;
            song.files = std::move(files);
            look.found.push_back(std::move(song));
        } else {
            for (const SongFile& f : files) {
                if (Stop()) return true;
                LookAtFile(f.path, there, false, look);
                if (limit && TooMuch(look, from)) return false;
            }
        }
        if (limit && TooMuch(look, from)) return false;
    }
    return true;
}

void Run::LookInZip(const fs::path& zip, const std::string& name, bool inner, Look& look) {
    std::string error;
    const auto listing = song_zip::List(zip, &error);
    if (!listing) return Failed(name, error);
    if (listing->refused) {
        Note(name + ": " + std::to_string(listing->refused) + " files left out: " + listing->refused_why);
    }
    // its songs' folders: "" is the zip itself
    std::map<std::string, std::vector<const song_zip::File*>> folders;
    for (const auto& file : listing->files) folders[file.folder].push_back(&file);
    const size_t before = look.found.size() + look.inner.size() + report_.others.size();
    for (const auto& [folder, files] : folders) {
        std::vector<std::string> names;
        for (const auto* file : files) names.push_back(file->name);
        if (clonehero::IsSongFolderListing(names)) {
            const size_t slash = folder.rfind('/');
            Found song{.kind = Found::Kind::kFolder, .source = zip, .zipped = true};
            song.name = folder.empty() ? song_zip::SafeFileName(Utf8(FromUtf8(name).stem()))
                                       : folder.substr(slash == folder.npos ? 0 : slash + 1);
            std::set<std::string> seen;
            for (const auto* file : files) {
                // the second of two names that are one on Windows
                if (!IsSongFile(file->name) || !seen.insert(LowerAscii(file->name)).second) continue;
                song.files.push_back({.name = file->name, .entry = file->entry, .size = file->entry.size});
                song.size += file->entry.size;
            }
            look.found.push_back(std::move(song));
            continue;
        }
        for (const auto* file : files) {
            if (Stop()) return;
            if (IsPlainFile(file->name) || IsLeftOut(file->entry.name)) continue;
            if (!file->entry.problem.empty()) {
                Failed(name, file->name + ": " + song_zip::WhyNot(file->entry));
                continue;
            }
            const std::string head = song_zip::Peek(zip, file->entry, kHeaderBytes);
            Found song{.source = zip, .zipped = true, .name = file->name, .size = file->entry.size};
            song.files.push_back({.name = file->name, .entry = file->entry, .size = file->entry.size});
            switch (FormatOf(head)) {
                case Format::kPackage: {
                    song.header = HeaderOf(head);
                    if (!song.header) break;
                    const uint32_t type = song.header->content_type;
                    if (type == kDiscGame || type == kInstalledGame) {
                        NoteOther(Other::kDiscImage, name);
                    } else if (type == kTitleUpdate) {
                        NoteOther(Other::kGameVersion, name);
                    } else if (!IsRb3Title(song.header->title_id)) {
                        Note(name + ": " + file->name + " isn't for Rock Band 3");
                    } else {
                        look.found.push_back(std::move(song));
                    }
                    break;
                }
                case Format::kSng:
                    song.kind = Found::Kind::kSng;
                    if (!LowerAscii(song.name).ends_with(".sng")) song.name += ".sng";
                    look.found.push_back(std::move(song));
                    break;
                case Format::kZip:
                    if (inner) {
                        Note(name + ": " + file->name + " is a zip in a zip in a zip, so it isn't opened");
                    } else {
                        look.inner.push_back({zip, file->entry, file->name});
                    }
                    break;
                case Format::kArchive:
                    NoteOther(Other::kArchive, name);
                    break;
                case Format::kPs3Package:
                    NoteOther(Other::kPs3, name);
                    break;
                case Format::kUnknown:
                    if (const auto other = OtherByName(file->name)) NoteOther(*other, name);
                    break;
            }
        }
    }
    // a zip of nothing but refused names isn't one without songs
    if (listing->refused && look.found.size() + look.inner.size() + report_.others.size() == before) {
        Failed(name, "it has " + listing->refused_why + ", so nothing was taken from it");
    }
}

const Library& Run::TheLibrary() {
    if (!library_) library_ = places_.library ? places_.library() : Library{};
    return *library_;
}

const std::vector<clonehero::FoundSong>& Run::ConvertedSongs() {
    if (!converted_) converted_ = clonehero::FindSongs(places_.content_folders, clonehero::Folder(places_.user_data));
    return *converted_;
}

bool Run::HavePackage(const Found& song) {
    if (taken_.contains(song.header->content_id)) {
        Note(song.name + ": twice in this drop");
        return true;
    }
    const auto known = TheLibrary().packages.find(song.header->content_id);
    if (known != library_->packages.end()) {
        report_.already += song.songs.empty() ? known->second.songs : song.songs.size();
        Note(song.name + ": already in the library as " + Utf8(known->second.file));
        return true;
    }
    // not read yet (in a zip), so not known
    if (song.songs.empty()) return false;
    const bool all = std::ranges::all_of(song.songs, [&](const DtaSong& s) {
        return s.song_id != 0 && library_->song_ids.contains(s.song_id);
    });
    if (all) {
        report_.versions += song.songs.size();
        Note(song.name + ": another version of songs the library has");
    }
    return all;
}

bool Run::SameSong(const Found& song, const clonehero::FoundSong& known) const {
    const bool folder = song.kind == Found::Kind::kFolder;
    if ((known.kind == clonehero::SourceKind::kFolder) != folder) return false;
    const auto same_file = [](const SongFile& file, const fs::path& path, uint64_t size) {
        if (file.size != size) return false;
        const auto crc = CrcOf(path);
        return crc && crc == (file.path.empty() ? std::optional(file.entry.crc32) : CrcOf(file.path));
    };
    if (!folder) return known.size == song.size && same_file(song.files.front(), LongPath(known.source), known.size);
    if (BaseName(Utf8(known.source.filename())) != BaseName(song.name)) return false;
    std::map<std::string, std::pair<fs::path, uint64_t>> files;
    std::error_code ec;
    for (fs::directory_iterator it(LongPath(known.source), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        const std::string name = Utf8(it->path().filename());
        if (it->is_regular_file(e) && IsSongFile(name)) files[LowerAscii(name)] = {it->path(), it->file_size(e)};
    }
    return files.size() == song.files.size() && std::ranges::all_of(song.files, [&](const SongFile& file) {
               const auto it = files.find(LowerAscii(file.name));
               return it != files.end() && same_file(file, it->second.first, it->second.second);
           });
}

bool Run::HaveSource(const Found& song) {
    for (const auto& known : ConvertedSongs()) {
        if (!SameSong(song, known)) continue;
        report_.already++;
        Note(song.name + ": already in the library as " + Utf8(known.source));
        return true;
    }
    return false;
}

void Run::TakeInPlace(Found& song) {
    if (song.kind == Found::Kind::kPackage) {
        if (!taken_.insert(song.header->content_id).second) return;
        if (TheLibrary().packages.contains(song.header->content_id)) {
            report_.already += song.songs.size();
            Note(song.name + ": already in the library");
            return;
        }
        report_.added += song.songs.size();
        for (const DtaSong& s : song.songs) report_.names.push_back(s.title.empty() ? s.shortname : s.title);
        report_.packages.push_back(PlainPath(song.source));
        Note(song.name + ": in a content folder already, taken in where it is");
        return;
    }
    // converted already? Its key is its path as the look for songs finds it.
    const clonehero::Manifest manifest = clonehero::ReadManifest(places_.user_data);
    for (const auto& known : ConvertedSongs()) {
        std::error_code ec;
        if (!fs::equivalent(known.source, song.source, ec) || ec) continue;
        const auto entry = manifest.songs.find(clonehero::SourceKey(known.source));
        if (entry != manifest.songs.end() && clonehero::IsUpToDate(entry->second, known, places_.user_data)) {
            report_.already++;
            Note(song.name + ": already converted");
            return;
        }
        break;
    }
    report_.converting++;
    report_.names.push_back(SongName(song.name, song.kind == Found::Kind::kFolder));
    Note(song.name + ": in a content folder already, to be converted");
}

bool Run::MakeFolder() {
    if (!added_.empty()) return true;
    if (places_.content_folders.empty()) {
        report_.no_folder = true;
        return false;
    }
    const fs::path added = LongPath(places_.content_folders.front() / fs::path(kAddedFolder));
    std::error_code ec;
    fs::create_directories(added, ec);
    if (!fs::is_directory(added, ec)) {
        report_.problems.push_back("The folder " + Utf8(PlainPath(added)) + " can't be made");
        return false;
    }
    lock_ = std::make_unique<DropLock>(added);
    added_ = added;
    return true;
}

// a name nothing in `added` has, short enough that Windows opens what's in it
std::string Run::FreeName(std::string name, bool folder, size_t inside) const {
#ifdef _WIN32
    const size_t used = Utf8(PlainPath(added_)).size() + kPartSuffix.size() + 8 + (inside ? inside + 1 : 0);
    name = song_zip::LimitName(name, used >= 220 ? 20 : std::clamp<size_t>(250 - used, 20, 150));
#else
    name = song_zip::LimitName(name, 150);
#endif
    std::string free = name;
    for (int number = 2;; number++) {
        const fs::path path = added_ / FromUtf8(free);
        std::error_code ec;
        const auto there = [&](const fs::path& p) {
            return fs::symlink_status(p, ec).type() != fs::file_type::not_found;
        };
        if (!there(path) && !there(WithSuffix(path))) return free;
        free = Numbered(name, number, folder);
    }
}

std::string Run::CopyFile(const fs::path& from, uint64_t size, const fs::path& to) {
    std::ifstream in(from, std::ios::binary);
    if (!in) return "it can't be read";
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    if (!out) return "it can't be written";
    std::string bytes(kChunk, '\0');
    uint64_t copied = 0;
    while (in) {
        if (Stop()) return "stopped";
        in.read(bytes.data(), std::streamsize(bytes.size()));
        out.write(bytes.data(), in.gcount());
        if (!out) return "it can't be written";
        copied += uint64_t(in.gcount());
    }
    if (!in.eof()) return "it can't be read";
    out.close();
    if (!out) return "it can't be written";
    return copied == size ? "" : "it changed while it was copied";
}

std::string Run::CopyOne(const Found& song, const SongFile& file, const fs::path& to, song_zip::Budget& budget) {
    if (!song.zipped) return CopyFile(file.path, file.size, to);
    return song_zip::Extract(song.source, file.entry, to, budget, [&] { return Stop(); });
}

void Run::Copy(Found& song, song_zip::Budget& budget) {
    const bool folder = song.kind == Found::Kind::kFolder;
    const size_t songs = std::max<size_t>(song.songs.size(), 1);
    size_t inside = 0;
    if (folder) {
        for (const SongFile& file : song.files) inside = std::max(inside, file.name.size());
    }
    fs::path to = added_ / FromUtf8(FreeName(song.name, folder, inside));
    const fs::path part = WithSuffix(to);
    std::string problem;
    if (folder) {
        std::error_code ec;
        if (!fs::create_directory(part, ec) || ec) problem = "its folder can't be made";
        for (const SongFile& file : song.files) {
            if (!problem.empty()) break;
            problem = CopyOne(song, file, part / FromUtf8(file.name), budget);
            if (!problem.empty()) problem = file.name + ": " + problem;
        }
    } else {
        problem = CopyOne(song, song.files.front(), part, budget);
    }
    if (Stop()) {
        RemovePart(part);
        return;
    }
    if (problem.empty() && song.kind == Found::Kind::kPackage && song.zipped) {
        // now that it can be read
        bool save = false;
        song.songs = SongsOf(part, save);
        if (save) NoteOther(Other::kSave, song.name);
        if (song.songs.empty()) Note(song.name + ": a package without songs");
        if (song.songs.empty() || HavePackage(song)) {
            RemovePart(part);
            return;
        }
    }
    if (problem.empty()) {
        // something else may have come by the name since: a rename would replace it
        std::error_code there;
        if (fs::exists(to, there)) to = added_ / FromUtf8(FreeName(song.name, folder, inside));
        if (const auto ec = Rename(part, to)) problem = "it can't be renamed: " + ec.message();
    }
    if (!problem.empty()) {
        RemovePart(part);
        const auto free = places_.free_space ? places_.free_space(added_) : std::nullopt;
        if (free && *free < song.size) {
            full_ = true;
            problem = "the drive is full";
        }
        Failed(song.name, problem, songs);
        return;
    }
    const fs::path done = PlainPath(to);
    Note(song.name + ": added as " + Utf8(done));
    if (song.kind == Found::Kind::kPackage) {
        report_.added += song.songs.size();
        for (const DtaSong& s : song.songs) {
            report_.names.push_back(s.title.empty() ? s.shortname : s.title);
            // so the drop's next package of the same song is another version
            if (s.song_id) library_->song_ids.insert(s.song_id);
        }
        taken_.insert(song.header->content_id);
        report_.packages.push_back(done);
    } else {
        report_.converting++;
        report_.names.push_back(SongName(song.name, folder));
        const auto kind = folder ? clonehero::SourceKind::kFolder : clonehero::SourceKind::kSng;
        if (auto known = clonehero::ReadSource(done, kind)) converted_->push_back(std::move(*known));
    }
}

// Copies what the library doesn't have. `also` is what more the drop needs
// (its inner zips).
void Run::Take(std::vector<Found>& found, uint64_t also) {
    std::vector<Found*> copy;
    uint64_t needed = also;
    for (Found& song : found) {
        if (Stop()) return;
        if (song.in_place) {
            TakeInPlace(song);
            continue;
        }
        const bool have = song.kind == Found::Kind::kPackage ? HavePackage(song) : HaveSource(song);
        if (have) continue;
        copy.push_back(&song);
        needed += song.size;
    }
    if (needed == 0 || !MakeFolder()) {
        if (needed) {
            for (const Found* song : copy) report_.failed += std::max<size_t>(song->songs.size(), 1);
        }
        return;
    }
    const auto free = places_.free_space ? places_.free_space(added_) : std::nullopt;
    if (free && *free < needed + kSpareBytes) {
        report_.missing += needed + kSpareBytes - *free;
        for (const Found* song : copy) report_.failed += std::max<size_t>(song->songs.size(), 1);
        full_ = true;
        return;
    }
    for (Found* song : copy) {
        if (Stop()) return;
        const size_t songs = std::max<size_t>(song->songs.size(), 1);
        if (full_) {
            report_.failed += songs;
            continue;
        }
        // again: the drop's own songs are in the library by now
        if (song->kind == Found::Kind::kPackage ? HavePackage(*song) : HaveSource(*song)) continue;
        Copy(*song, budgets_[Utf8(song->source)]);
    }
}

void Run::Do(const std::vector<fs::path>& dropped, Choice choice) {
    Look look;
    for (const fs::path& path : dropped) {
        if (Stop()) break;
        const fs::path source = LongPath(path);
        const std::string name = path.has_filename() ? Utf8(path.filename()) : Utf8(path);
        std::error_code ec;
        const size_t found = look.found.size(), inner = look.inner.size();
        const size_t others = report_.others.size(), problems = report_.problems.size();
        if (fs::is_directory(source, ec)) {
            // not looked through before the player says to: it may be all there is
            if (choice == Choice::kAsk && IsDriveRoot(path)) {
                look.ask.push_back(path);
                continue;
            }
            const bool in_place = InPlace(source);
            const bool all = LookInFolder(source, in_place, choice == Choice::kAsk, look);
            if (!all) {
                look.ask.push_back(path);
                look.found.resize(found);
                look.inner.resize(inner);
                continue;
            }
        } else if (fs::is_regular_file(source, ec)) {
            LookAtFile(source, InPlace(source), true, look);
        } else {
            Failed(name, "it can't be read");
        }
        if (look.found.size() == found && look.inner.size() == inner && report_.others.size() == others &&
            report_.problems.size() == problems) {
            report_.nothing_in.push_back(name);
        }
    }
    if (!look.ask.empty()) {
        report_ = Report{.ask = std::move(look.ask)};
        return;
    }
    uint64_t inner_size = 0;
    for (const InnerZip& zip : look.inner) inner_size += zip.entry.size;
    Take(look.found, inner_size);
    for (const InnerZip& inner : look.inner) {
        if (Stop() || full_ || added_.empty()) break;
        const fs::path part = WithSuffix(added_ / FromUtf8(FreeName(inner.name, false, 0)));
        song_zip::Budget& budget = budgets_[Utf8(inner.zip)];
        const std::string problem = song_zip::Extract(inner.zip, inner.entry, part, budget, [&] { return Stop(); });
        if (Stop()) break;
        if (!problem.empty()) {
            Failed(inner.name, problem);
            continue;
        }
        Look inside;
        LookInZip(part, inner.name, true, inside);
        // one zip's limit, however many are in it
        budgets_[Utf8(part)] = budget;
        Take(inside.found, 0);
        budget = budgets_[Utf8(part)];
        budgets_.erase(Utf8(part));
        RemovePart(part);
    }
}

}  // namespace

Report AddDrop(const std::vector<fs::path>& dropped, Choice choice, const Places& places) {
    Report report;
    {
        Run run(places, report);
        run.Do(dropped, choice);
    }
    // the same thing can come of two zips
    const auto something = report.added + report.converting + report.already + report.versions + report.failed;
    if (!something && report.ask.empty() && report.others.empty() && report.nothing_in.empty() &&
        report.problems.empty()) {
        for (const fs::path& path : dropped) report.nothing_in.push_back(Utf8(path.filename()));
    }
    report.stopped = places.stop && places.stop();
    return report;
}

std::vector<DtaSong> SongsIn(const fs::path& package) {
    bool save = false;
    return SongsOf(LongPath(package), save);
}

size_t CleanLeftovers(const fs::path& added) {
    const fs::path folder = LongPath(added);
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return 0;
    const DropLock lock(folder);
    if (!lock.held()) return 0;
    std::vector<fs::path> parts;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        const auto type = it->symlink_status(e).type();
        if (type != fs::file_type::regular && type != fs::file_type::directory) continue;
        if (Utf8(it->path().filename()).ends_with(kPartSuffix)) parts.push_back(it->path());
    }
    for (const fs::path& part : parts) RemovePart(part);
    return parts.size();
}

fs::path LongPath(const fs::path& path) {
#ifdef _WIN32
    const std::wstring& text = path.native();
    if (text.starts_with(L"\\\\?\\") || text.starts_with(L"\\\\.\\")) return path;
    std::error_code ec;
    fs::path full = fs::absolute(path, ec).lexically_normal().make_preferred();
    if (ec) return path;
    const std::wstring& absolute = full.native();
    if (absolute.starts_with(L"\\\\")) return fs::path(L"\\\\?\\UNC" + absolute.substr(1));
    return fs::path(L"\\\\?\\" + absolute);
#else
    return path;
#endif
}

fs::path PlainPath(const fs::path& path) {
#ifdef _WIN32
    const std::wstring& text = path.native();
    if (text.starts_with(L"\\\\?\\UNC\\")) return fs::path(L"\\" + text.substr(7));
    if (text.starts_with(L"\\\\?\\")) return fs::path(text.substr(4));
#endif
    return path;
}

bool IsDriveRoot(const fs::path& path) {
    const fs::path normal = PlainPath(path).lexically_normal();
    if (!normal.is_absolute()) return false;
#ifdef _WIN32
    // "D:\", or "\\server\share" with or without a last "\"
    const fs::path below = normal.relative_path();
    if (below.empty()) return true;
    if (!normal.native().starts_with(L"\\\\")) return false;
    return (below.has_filename() ? below : below.parent_path()).parent_path().empty();
#else
    if (normal == normal.root_path()) return true;
    // where another drive is mounted
    const fs::path folder = normal.has_filename() ? normal : normal.parent_path();
    struct stat at {}, above {};
    if (::stat(folder.c_str(), &at) != 0 || ::stat((folder / "..").c_str(), &above) != 0) return false;
    return at.st_dev != above.st_dev;
#endif
}

#ifdef _WIN32
DropLock::DropLock(const fs::path& added) {
    // Not shared, so nobody else can open it, and gone when it's closed, however
    // band3 ends
    const HANDLE file = CreateFileW((LongPath(added) / fs::path(kLockName)).c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
                                    OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file != INVALID_HANDLE_VALUE) handle_ = file;
}
DropLock::~DropLock() {
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
}
bool DropLock::held() const { return handle_ != nullptr; }
#else
DropLock::DropLock(const fs::path& added) : path_(added / kLockName) {
    fd_ = ::open(path_.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd_ >= 0 && ::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd_);
        fd_ = -1;
    }
}
DropLock::~DropLock() {
    if (fd_ < 0) return;
    ::unlink(path_.c_str());
    ::close(fd_);  // lets go of the flock
}
bool DropLock::held() const { return fd_ >= 0; }
#endif

}
