#include "version_install.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <span>
#include <system_error>
#include <thread>
#include <utility>

#include <toml++/toml.hpp>

#include "src/Content/archive_parts.h"
#include "src/Content/ark_archive.h"
#include "src/Content/game_source.h"
#include "src/Content/package_files.h"
#include "src/Content/tu5_xex.h"
#include "src/Content/xex_identity.h"

namespace band3::content {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kXex = "default.xex";
constexpr std::string_view kPatch = "gen/patch_xbox.hdr";
constexpr const char* kNote = "version.toml";

// the Deluxe executables band3's code was made from, or tried with
constexpr uint32_t kKnownDeluxe[] = {0x979A8FDF};

// left free on the drive after adding one
constexpr uint64_t kSpareSpace = 64ull << 20;
// a patch header is half a megabyte
constexpr uint64_t kMaxHeader = 64ull << 20;

// an update package: a title update's content type, and the header up to its title
constexpr uint32_t kTitleUpdate = 0x000B0000;
constexpr const char* kUpdateFolder = "000B0000";
constexpr const char* kTitleFolder = "45410914";
constexpr size_t kPackageHeader = 0x364;
// Title Update 5's is 6 MB
constexpr uint64_t kMaxPackage = 64ull << 20;

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string NameOf(const fs::path& path) {
    const fs::path name = path.filename().empty() ? path.parent_path().filename() : path.filename();
    const std::u8string text = name.u8string();
    return std::string(text.begin(), text.end());
}

// a name out of an archive's header, as a file to write: nothing but a name
bool PlainName(std::string_view name) {
    return !name.empty() && name.front() != '.' && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-' || c == '.';
    });
}

// the parts of a zipped version read before it's added
class MemorySource final : public GameSource {
public:
    std::map<std::string, std::vector<uint8_t>> files;

    std::optional<Entry> Stat(std::string_view path) const override {
        const auto it = files.find(Lower(path));
        if (it == files.end()) return std::nullopt;
        return Entry{it->first, false, it->second.size()};
    }
    std::vector<Entry> List(std::string_view) const override { return {}; }
    std::unique_ptr<GameFile> Open(std::string_view path) const override {
        const auto it = files.find(Lower(path));
        if (it == files.end()) return nullptr;
        struct File final : GameFile {
            std::vector<uint8_t> bytes;
            uint64_t Size() const override { return bytes.size(); }
            std::optional<size_t> Read(uint64_t offset, std::span<uint8_t> out) override {
                if (offset >= bytes.size()) return 0;
                const size_t n = std::min<size_t>(out.size(), bytes.size() - size_t(offset));
                std::copy_n(bytes.begin() + ptrdiff_t(offset), n, out.begin());
                return n;
            }
        };
        auto file = std::make_unique<File>();
        file->bytes = it->second;
        return file;
    }
};

// where a version may be: the files there, by name, and enough of them read
struct Place {
    std::shared_ptr<const GameSource> files;  // default.xex's header and the patch's, at least
    // a file's size and where it's read from; nullopt when it isn't there
    std::function<std::optional<VersionCandidate::File>(const std::string& name)> find;
    std::function<std::optional<uint32_t>()> xex_crc;
};

std::optional<uint32_t> FileCrc(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<char> bytes(1 << 20);
    uint32_t crc = 0;
    while (in) {
        in.read(bytes.data(), std::streamsize(bytes.size()));
        crc = zip::Crc32(std::string_view(bytes.data(), size_t(in.gcount())), crc);
    }
    if (in.bad()) return std::nullopt;
    return crc;
}

Place FolderPlace(const fs::path& folder) {
    Place place;
    place.files = FolderSource(folder);
    place.find = [files = place.files, folder](const std::string& name) -> std::optional<VersionCandidate::File> {
        const auto entry = files->Stat(name);
        if (!entry || entry->directory) return std::nullopt;
        return VersionCandidate::File{name, entry->size, folder, {}};
    };
    place.xex_crc = [files = place.files]() -> std::optional<uint32_t> {
        const auto bytes = files->ReadAll(kXex);
        if (!bytes) return std::nullopt;
        return zip::Crc32(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    };
    return place;
}

// the first `max` bytes of a zip's file, or all of a smaller one
std::vector<uint8_t> ZipBytes(const fs::path& zip, const zip::Entry& entry, size_t max) {
    std::vector<uint8_t> out;
    zip::ExtractFile(zip, entry, [&](std::span<const uint8_t> bytes) {
        out.insert(out.end(), bytes.begin(), bytes.begin() + ptrdiff_t(std::min(bytes.size(), max - out.size())));
        return out.size() < max;
    });
    return out;
}

using ZipEntries = std::map<std::string, zip::Entry>;  // by lowercase name, `/` between folders

Place ZipPlace(const fs::path& zip, std::shared_ptr<const ZipEntries> entries, const std::string& folder) {
    Place place;
    const auto entry = [entries, folder](std::string_view name) -> const zip::Entry* {
        const auto it = entries->find(folder + Lower(name));
        return it == entries->end() ? nullptr : &it->second;
    };
    auto files = std::make_shared<MemorySource>();
    if (const auto* xex = entry(kXex)) files->files[std::string(kXex)] = ZipBytes(zip, *xex, kMaxXexHeader);
    if (const auto* patch = entry(kPatch); patch && patch->size <= kMaxHeader) {
        files->files[std::string(kPatch)] = ZipBytes(zip, *patch, size_t(kMaxHeader));
    }
    place.files = files;
    place.find = [entry](const std::string& name) -> std::optional<VersionCandidate::File> {
        const auto* e = entry(name);
        if (!e) return std::nullopt;
        return VersionCandidate::File{name, e->size, {}, *e};
    };
    place.xex_crc = [entry]() -> std::optional<uint32_t> { return entry(kXex)->crc32; };
    return place;
}

VersionCandidate Refuse(std::string why) {
    VersionCandidate out;
    out.error = std::move(why);
    return out;
}

// the version at a place that has a default.xex
VersionCandidate InspectPlace(const Place& place) {
    const auto identity = ReadXexIdentity(*place.files, kXex);
    if (!identity || !identity->IsRockBand3()) return Refuse("The default.xex in it isn't Rock Band 3's.");
    if (!identity->Runs()) {
        return Refuse("The default.xex in it is the original disc version's, or another one band3 can't run. "
                      "It needs Title Update 5's or Rock Band 3 Deluxe's files.");
    }
    if (!place.find(std::string(kPatch))) {
        return Refuse("It has a default.xex, but not gen/patch_xbox.hdr and gen/patch_xbox_0.ark. A game version "
                      "is all three files.");
    }
    std::string error;
    const auto patch = ArkArchive::Open(place.files, kPatch, error);
    if (!patch) return Refuse("The gen/patch_xbox.hdr in it can't be read: " + error + ".");

    VersionCandidate out;
    const auto version = VersionOf(place.files);
    out.version = version.value_or(GameVersion::kTu5);
    out.files.push_back(*place.find(std::string(kXex)));
    out.files.push_back(*place.find(std::string(kPatch)));
    std::string bad;
    for (const auto& part : patch->Parts()) {
        if (!PlainName(part.name)) return Refuse("The gen/patch_xbox.hdr in it can't be read: it names no real file.");
        auto file = place.find("gen/" + part.name);
        const char* wrong = !file ? " (missing)" : file->size < part.size ? " (cut short)" : nullptr;
        if (wrong) {
            bad += (bad.empty() ? "" : ", ") + part.name + wrong;
            continue;
        }
        out.files.push_back(std::move(*file));
    }
    if (!bad.empty()) return Refuse("Some of its files aren't all there. In gen: " + bad + ".");
    for (const auto& file : out.files) out.size += file.size;
    if (out.version == GameVersion::kDeluxe) {
        const auto crc = place.xex_crc();
        out.known_xex = crc && IsKnownDeluxeXex(*crc);
    }
    return out;
}

bool IsUpdateHeader(std::span<const uint8_t> header) {
    if (header.size() < kPackageHeader) return false;
    const auto word = [&](size_t at) {
        return uint32_t(header[at]) << 24 | uint32_t(header[at + 1]) << 16 | uint32_t(header[at + 2]) << 8 |
               header[at + 3];
    };
    const std::string_view magic(reinterpret_cast<const char*>(header.data()), 4);
    return (magic == "LIVE" || magic == "PIRS" || magic == "CON ") && word(0x344) == kTitleUpdate &&
           word(0x360) == kRockBand3Title;
}

bool IsUpdatePackage(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::vector<uint8_t> header(kPackageHeader);
    return in.read(reinterpret_cast<char*>(header.data()), std::streamsize(header.size())) && IsUpdateHeader(header);
}

// Title Update 5 out of an Xbox 360's package: its archive as it is, and its
// default.xexp put on the default.xex of the player's copy
VersionCandidate InspectPackage(std::shared_ptr<PackageFiles> package, const UpdateBase& base) {
    if (!package) return Refuse("This Xbox 360 update can't be read. It may be damaged, or only part of it.");
    const auto read = [package](const std::string& name) -> std::shared_ptr<const std::vector<uint8_t>> {
        const auto size = package->Size(name);
        if (!size || *size > kMaxPackage) return nullptr;
        auto bytes = std::make_shared<std::vector<uint8_t>>(size_t(*size));
        return package->Read(name, 0, *bytes) ? bytes : nullptr;
    };
    const auto xexp = read("default.xexp");
    const auto patch = xexp ? ReadXexPatch(*xexp) : std::nullopt;
    if (!patch) return Refuse("This Xbox 360 update can't be read. It may be damaged, or only part of it.");
    if (patch->update != 5) {
        return Refuse("This is Title Update " + std::to_string(patch->update) + ". band3 needs Title Update 5.");
    }

    const auto disc = base.copy ? base.copy->ReadAll(kXex, kMaxPackage) : std::nullopt;
    if (!disc || !base.make_xex) {
        return Refuse("This is the update an Xbox 360 downloads, and it needs the default.xex from your copy of the "
                      "game. band3 can't read that one. Download Title Update 5 instead.");
    }
    if (!PatchFits(*patch, *disc)) {
        const auto identity = ReadXexIdentity(*base.copy, kXex);
        return Refuse(std::string("This is the update an Xbox 360 downloads, and it only works with the original "
                                  "disc's default.xex. ") +
                      (identity && identity->Runs() ? "Yours has already been updated." : "Yours is a different one.") +
                      " Download Title Update 5 instead.");
    }
    auto xex = std::make_shared<std::vector<uint8_t>>();
    if (const std::string error = base.make_xex(*disc, *xexp, *xex); !error.empty()) {
        return Refuse("This update can't be put together with your copy's default.xex: " + error + ".");
    }

    Place place;
    auto files = std::make_shared<MemorySource>();
    files->files[std::string(kXex)] = *xex;
    if (const auto header = read(std::string(kPatch))) files->files[std::string(kPatch)] = *header;
    place.files = files;
    place.find = [xex, read](const std::string& name) -> std::optional<VersionCandidate::File> {
        const std::shared_ptr<const std::vector<uint8_t>> bytes = name == kXex ? xex : read(name);
        if (!bytes) return std::nullopt;
        return VersionCandidate::File{name, bytes->size(), {}, {}, bytes};
    };
    place.xex_crc = [xex]() -> std::optional<uint32_t> {
        return zip::Crc32(std::string_view(reinterpret_cast<const char*>(xex->data()), xex->size()));
    };
    return InspectPlace(place);
}

// where a console keeps the title's updates, from `folder`
std::vector<fs::path> UpdateFolders(const fs::path& folder) {
    std::vector<fs::path> out = {folder / kUpdateFolder, folder / kTitleFolder / kUpdateFolder};
    if (Lower(NameOf(folder)) == Lower(kUpdateFolder)) out.push_back(folder);
    return out;
}

// the update in a folder, or where a console keeps it from there: Title Update
// 5 when it's one of several; nullopt when there's none
std::optional<VersionCandidate> InspectUpdatesIn(const fs::path& folder, const UpdateBase& base) {
    std::optional<VersionCandidate> out;
    std::vector<fs::path> folders = UpdateFolders(folder);
    folders.insert(folders.begin(), folder);
    for (const fs::path& in : folders) {
        for (const fs::path& file : TitleUpdatesIn(in)) {
            VersionCandidate found = InspectPackage(PackageFiles::Open(file), base);
            if (found.error.empty()) return found;
            if (!out) out = std::move(found);
        }
    }
    return out;
}

constexpr const char* kNothingInIt =
    "There's no default.xex in it. A game version is three files: default.xex, gen/patch_xbox.hdr and "
    "gen/patch_xbox_0.ark.";

VersionCandidate InspectFolder(const fs::path& folder, const UpdateBase& base) {
    if (FolderSource(folder)->HasFile(kXex)) return InspectPlace(FolderPlace(folder));
    if (auto update = InspectUpdatesIn(folder, base)) return std::move(*update);
    std::vector<fs::path> inside;
    std::error_code ec;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type_ec;
        if (it->is_directory(type_ec)) inside.push_back(it->path());
    }
    std::sort(inside.begin(), inside.end());
    for (const fs::path& sub : inside) {
        if (FolderSource(sub)->HasFile(kXex)) return InspectPlace(FolderPlace(sub));
        if (auto update = InspectUpdatesIn(sub, base)) return std::move(*update);
    }
    return Refuse(kNothingInIt);
}

// an Xbox 360's update package anywhere in a zip; nullopt when there's none
std::optional<VersionCandidate> InspectZippedUpdate(const fs::path& zip, const ZipEntries& entries,
                                                    const UpdateBase& base) {
    std::optional<VersionCandidate> out;
    for (const auto& [name, entry] : entries) {
        // a package's name has no extension
        if (name.find('.', name.rfind('/') + 1) != std::string::npos || entry.size > kMaxPackage) continue;
        if (!IsUpdateHeader(ZipBytes(zip, entry, kPackageHeader))) continue;
        std::vector<uint8_t> bytes = ZipBytes(zip, entry, size_t(entry.size));
        VersionCandidate found = InspectPackage(PackageFiles::Open(std::move(bytes)), base);
        if (found.error.empty()) return found;
        if (!out) out = std::move(found);
    }
    return out;
}

VersionCandidate InspectZip(const fs::path& zip, const UpdateBase& base) {
    std::string error;
    const auto listed = zip::ListFile(zip, &error);
    if (!listed) return Refuse("This .zip can't be opened: " + error + ".");
    auto entries = std::make_shared<ZipEntries>();
    for (const zip::Entry& entry : *listed) {
        std::string name = Lower(entry.name);
        std::replace(name.begin(), name.end(), '\\', '/');
        if (!name.empty() && name.back() != '/') entries->emplace(std::move(name), entry);
    }
    // the one nearest the top, no deeper than one folder
    std::optional<std::string> folder;
    for (const auto& [name, entry] : *entries) {
        const size_t cut = name.rfind('/');
        if (name.substr(cut == std::string::npos ? 0 : cut + 1) != kXex) continue;
        const std::string in = cut == std::string::npos ? "" : name.substr(0, cut + 1);
        if (std::count(in.begin(), in.end(), '/') > 1) continue;
        if (!folder || in.empty()) folder = in;
    }
    if (!folder) return InspectZippedUpdate(zip, *entries, base).value_or(Refuse(kNothingInIt));
    VersionCandidate out = InspectPlace(ZipPlace(zip, entries, *folder));
    out.zip = zip;
    return out;
}

// a rename, tried again for a moment: antivirus can hold a fresh executable
std::error_code Rename(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    for (int tries = 0; tries < 20; tries++) {
        fs::rename(from, to, ec);
        if (!ec) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return ec;
}

// renames that are all made, or none: each undone when a later one fails
class Moves {
public:
    // whether it was made; a `from` that isn't there is nothing to do
    bool Make(const fs::path& from, const fs::path& to) {
        std::error_code ec;
        if (failed_ || !fs::exists(from, ec)) return !failed_;
        if (const std::error_code why = Rename(from, to)) {
            failed_ = true;
            error_ = why.message();
            for (auto it = made_.rbegin(); it != made_.rend(); ++it) Rename(it->second, it->first);
            return false;
        }
        made_.emplace_back(from, to);
        return true;
    }
    const std::string& error() const { return error_; }

private:
    std::vector<std::pair<fs::path, fs::path>> made_;
    bool failed_ = false;
    std::string error_;
};

struct Folders {
    fs::path adding, current, previous, swap, older;
    Folders(const fs::path& root, GameVersion version)
        : adding(root / "adding.tmp"), current(root / VersionKey(version)), previous(Beside(".previous")),
          swap(Beside(".swap")), older(Beside(".older")) {}

private:
    fs::path Beside(const char* suffix) const {
        fs::path path = current;
        path += suffix;
        return path;
    }
};

void Remove(const fs::path& folder) {
    std::error_code ec;
    fs::remove_all(folder, ec);
}

bool SameFile(const fs::path& a, const fs::path& b) {
    std::error_code ec, ec2;
    if (fs::file_size(a, ec) != fs::file_size(b, ec2) || ec || ec2) return false;
    const auto crc = FileCrc(a);
    return crc && crc == FileCrc(b);
}

bool SameBuild(const fs::path& a, const fs::path& b) {
    return ReadVersionNote(a).build == ReadVersionNote(b).build && SameFile(a / kXex, b / kXex) &&
           SameFile(a / kPatch, b / kPatch);
}

// a file of the candidate's to `to`: "" or why not
std::string WriteOut(const VersionCandidate& candidate, const VersionCandidate::File& file, const fs::path& to,
                     const std::function<bool(size_t)>& wrote) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    std::ofstream out(to, std::ios::binary);
    if (!out) return "band3 can't write to " + NameOf(to) + " in its folder for game versions.";
    bool cancelled = false;
    const auto write = [&](std::span<const uint8_t> bytes) {
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        if (!out) return false;
        cancelled = !wrote(bytes.size());
        return !cancelled;
    };
    std::string error;
    if (file.bytes) {
        const std::span<const uint8_t> all(*file.bytes);
        for (size_t at = 0; at < all.size() && error.empty();) {
            const auto piece = all.subspan(at, std::min(all.size() - at, size_t{1} << 20));
            if (!write(piece)) error = "stopped";
            at += piece.size();
        }
    } else if (!candidate.zip.empty()) {
        error = zip::ExtractFile(candidate.zip, file.entry, write);
        if (!error.empty()) error = "The .zip's " + file.name + " can't be unpacked: " + error + ".";
    } else if (const auto from = FolderSource(file.path)->Open(file.name)) {
        std::vector<uint8_t> bytes(size_t{1} << 20);
        for (uint64_t at = 0; at < file.size && error.empty();) {
            const auto read = from->Read(at, bytes);
            if (!read || *read == 0) {
                error = file.name + " can't be read.";
            } else if (!write(std::span(bytes).first(*read))) {
                error = "stopped";
            } else {
                at += *read;
            }
        }
    } else {
        error = file.name + " can't be read.";
    }
    out.close();
    if (cancelled) return "Adding it was cancelled.";
    if (!out) return "Writing " + file.name + " failed. The drive may be full.";
    return error;
}

std::string Fill(const VersionCandidate& candidate, const fs::path& folder, std::string_view date,
                 const InstallProgress& progress) {
    uint64_t done = 0;
    const auto wrote = [&](size_t bytes) {
        done += bytes;
        return !progress || progress(std::min(done, candidate.size), candidate.size);
    };
    for (const auto& file : candidate.files) {
        if (std::string error = WriteOut(candidate, file, folder / file.name, wrote); !error.empty()) return error;
    }
    const auto files = FolderSource(folder);
    if (VersionOf(files) != candidate.version || !BadArchiveParts(files, kPatch, folder / kPatch).empty()) {
        return "Its files changed while they were being added. Try again.";
    }
    toml::table note;
    note.insert("version", VersionKey(candidate.version));
    if (candidate.version == GameVersion::kDeluxe) note.insert("build", DeluxeVersionIn(files).value_or(""));
    note.insert("from", candidate.from);
    note.insert("added", std::string(date));
    std::ofstream out(folder / kNote, std::ios::binary);
    out << note << "\n";
    out.close();
    return out ? "" : "Writing version.toml failed. The drive may be full.";
}

// what adding or going back left partway, put back, and the leftovers cleared
void PutBack(const fs::path& versions_folder) {
    const auto there = [](const fs::path& folder) {
        std::error_code ignored;
        return fs::is_directory(folder, ignored);
    };
    for (const GameVersion version : {GameVersion::kTu5, GameVersion::kDeluxe}) {
        const Folders folders(versions_folder, version);
        if (there(folders.adding)) Remove(folders.adding);
        if (!there(folders.current)) {
            if (there(folders.swap)) {
                Rename(folders.swap, folders.current);
            } else if (there(folders.previous)) {
                Rename(folders.previous, folders.current);
            }
        }
        for (const fs::path& left : {folders.swap, folders.older}) {
            if (!there(left)) continue;
            if (version == GameVersion::kDeluxe && !there(folders.previous)) {
                Rename(left, folders.previous);
            } else {
                Remove(left);
            }
        }
    }
}

}  // namespace

bool IsKnownDeluxeXex(uint32_t crc32) {
    return std::find(std::begin(kKnownDeluxe), std::end(kKnownDeluxe), crc32) != std::end(kKnownDeluxe);
}

std::vector<fs::path> TitleUpdatesIn(const fs::path& folder) {
    std::vector<fs::path> out;
    std::error_code ec;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type_ec;
        // the name first: a folder of songs has thousands of packages to open
        if (!Lower(NameOf(it->path())).starts_with("tu") || !it->is_regular_file(type_ec)) continue;
        if (IsUpdatePackage(it->path())) out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool HoldsTitleUpdate(const fs::path& folder) {
    const std::vector<fs::path> folders = UpdateFolders(folder);
    return std::any_of(folders.begin(), folders.end(), [](const fs::path& in) { return !TitleUpdatesIn(in).empty(); });
}

VersionCandidate InspectVersion(const fs::path& picked, const UpdateBase& base) {
    std::error_code ec;
    const fs::file_status status = fs::status(picked, ec);
    fs::path named = picked;
    VersionCandidate out;
    if (picked.empty() || (!fs::is_directory(status) && !fs::is_regular_file(status))) {
        return Refuse("There's nothing there.");
    }
    if (fs::is_directory(status)) {
        out = InspectFolder(picked, base);
    } else if (IsUpdatePackage(picked)) {
        out = InspectPackage(PackageFiles::Open(picked), base);
    } else if (const std::string ext = Lower(NameOf(picked.extension())); ext == ".zip") {
        out = InspectZip(picked, base);
    } else if (ext == ".xex") {
        named = picked.parent_path();
        out = Lower(NameOf(picked)) == kXex ? InspectPlace(FolderPlace(named))
                                            : Refuse("Choose the default.xex, with the gen folder beside it.");
    } else {
        out = Refuse("band3 can add a game version from a .zip or a folder. Unpack a .7z or .rar first, then "
                     "choose the folder.");
    }
    out.from = NameOf(named);
    return out;
}

std::string InstallVersion(const VersionCandidate& candidate, const fs::path& versions_folder, std::string_view date,
                           const InstallProgress& progress) {
    if (!candidate.error.empty() || candidate.files.empty()) return "There's no game version to add.";
    const Folders folders(versions_folder, candidate.version);
    PutBack(versions_folder);
    std::error_code ec;
    fs::create_directories(folders.adding, ec);
    if (ec) return "band3 can't make its folder for game versions: " + ec.message();
    const fs::space_info space = fs::space(folders.adding, ec);
    std::string error;
    if (!ec && (candidate.size > space.available || space.available - candidate.size < kSpareSpace)) {
        error = "There isn't enough free space on the drive band3 keeps its data on: this needs " +
                std::to_string((candidate.size + kSpareSpace) / 1000000 + 1) + " MB.";
    }
    if (error.empty()) error = Fill(candidate, folders.adding, date, progress);
    if (!error.empty()) {
        Remove(folders.adding);
        return error;
    }

    // the one there out of the way: a Deluxe of another build becomes the
    // previous one, whose place is only cleared once the new one is in
    Moves moves;
    if (candidate.version == GameVersion::kDeluxe && !SameBuild(folders.current, folders.adding)) {
        moves.Make(folders.previous, folders.older);
        moves.Make(folders.current, folders.previous);
    } else {
        moves.Make(folders.current, folders.swap);
    }
    if (!moves.Make(folders.adding, folders.current)) {
        Remove(folders.adding);
        return "band3 can't put it in place: " + moves.error();
    }
    // a first Deluxe has nothing to be previous to it: the older one stays
    if (!fs::exists(folders.previous, ec) && fs::exists(folders.older, ec)) Rename(folders.older, folders.previous);
    Remove(folders.older);
    Remove(folders.swap);
    NoteVersionsChanged();
    return "";
}

VersionNote ReadVersionNote(const fs::path& folder) {
    std::ifstream in(folder / kNote, std::ios::binary);
    if (!in) return {};
    try {
        const toml::table note = toml::parse(in);
        const auto text = [&](const char* key) { return note[key].value_or(std::string()); };
        return {text("build"), text("from"), text("added")};
    } catch (const toml::parse_error&) {
        return {};
    }
}

std::optional<AddedVersion> PreviousDeluxe(const fs::path& versions_folder) {
    const Folders folders(versions_folder, GameVersion::kDeluxe);
    std::error_code ec;
    if (versions_folder.empty() || !fs::is_directory(folders.previous, ec)) return std::nullopt;
    if (VersionOf(FolderSource(folders.previous)) != GameVersion::kDeluxe) return std::nullopt;
    return AddedVersion{GameVersion::kDeluxe, folders.previous, {}};
}

std::string GoBackToPreviousDeluxe(const fs::path& versions_folder) {
    if (!PreviousDeluxe(versions_folder)) return "There's no earlier Rock Band 3 Deluxe to go back to.";
    const Folders folders(versions_folder, GameVersion::kDeluxe);
    Moves moves;
    moves.Make(folders.current, folders.swap);
    moves.Make(folders.previous, folders.current);
    if (!moves.Make(folders.swap, folders.previous)) return "band3 can't put it in place: " + moves.error();
    NoteVersionsChanged();
    return "";
}

void RecoverVersions(const fs::path& versions_folder) {
    std::error_code ec;
    if (versions_folder.empty() || !fs::is_directory(versions_folder, ec)) return;
    fs::remove(versions_folder / kDownloadedZip, ec);
    fs::remove(versions_folder / (std::string(kDownloadedZip) + ".part"), ec);
    PutBack(versions_folder);
}

}  // namespace band3::content
