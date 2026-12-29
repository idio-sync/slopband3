#include "disc_image.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <format>
#include <fstream>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "src/text_encoding.h"

// The places of a Games on Demand copy's blocks follow the ReXGlue SDK's
// filesystem/svod.cpp (BSD 3-Clause, Copyright (c) 2026 Tom Clay), which
// derives from Xenia's stfs_container_device.cc (Ben Vanik, 2020).

namespace band3::content {

namespace fs = std::filesystem;

namespace {

constexpr uint64_t kSector = 0x800;
// the volume's header: its magic, then the root folder's sector and size
constexpr uint64_t kVolumeSector = 32;
constexpr std::string_view kMagic = "MICROSOFT*XBOX*MEDIA";
// where an .iso's game partition starts: the image itself, a disc's own by its kind
constexpr std::array<uint64_t, 5> kPartitions = {0x00000000, 0x0000FB20, 0x00020600, 0x02080000, 0x0FD90000};

// a folder's table: far more than any game's, to stop at in a damaged image
constexpr uint32_t kMaxTable = 4u << 20;
constexpr size_t kMaxEntries = 100000;
constexpr uint8_t kDirectory = 0x10;
constexpr size_t kRecordHeader = 14;

// a package's header, and the fields read from it
constexpr size_t kPackageHeader = 0x3AD;
constexpr uint32_t kGamesOnDemand = 0x7000;
constexpr uint32_t kSvodVolume = 1;
constexpr uint8_t kEnhancedLayout = 0x40;

// a Games on Demand data file: a block of hashes, then a table of them before
// each run of data
constexpr uint64_t kHashBlock = 0x1000;
constexpr uint64_t kSectorsPerTable = 0x198;
constexpr uint64_t kSectorsPerFile = 0x14388;

uint32_t Le32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
uint32_t Be32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]);
}

bool ReadAt(std::ifstream& in, uint64_t offset, std::span<uint8_t> out) {
    in.clear();
    return in.seekg(std::streamoff(offset)) &&
           in.read(reinterpret_cast<char*>(out.data()), std::streamsize(out.size()));
}

bool MagicAt(std::ifstream& in, uint64_t offset) {
    std::array<uint8_t, kMagic.size()> bytes;
    return ReadAt(in, offset, bytes) && std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) == 0;
}

struct Place {
    uint32_t file = 0;
    uint64_t offset = 0;
};

// where an image's sectors are in its data files
struct Layout {
    std::vector<fs::path> files;
    bool god = false;
    uint64_t base = 0;         // of sector 0, or added after a Games on Demand copy's tables
    uint64_t header = 0;       // of the volume's header, in the first data file
    uint64_t first_sector = 0; // Games on Demand: the first one kept
    uint64_t skipped = 0;      // Games on Demand: sectors before it in the first data file

    std::optional<Place> Find(uint64_t sector) const {
        if (!god) return Place{0, base + sector * kSector};
        if (sector < first_sector) return std::nullopt;
        const uint64_t at = sector - first_sector + skipped;
        const uint64_t file = at / kSectorsPerFile, in_file = at % kSectorsPerFile;
        if (file >= files.size()) return std::nullopt;
        const uint64_t tables = in_file / kSectorsPerTable + 2;
        return Place{uint32_t(file), base + tables * kHashBlock + in_file * kSector};
    }

    // `size` bytes from `sector` on, as few runs as they make; nullopt when
    // some are in none of the data files
    std::optional<std::vector<Extent>> Runs(uint64_t sector, uint64_t size) const {
        std::vector<Extent> runs;
        if (!god) {
            if (size) runs.push_back({0, base + sector * kSector, size});
            return runs;
        }
        for (uint64_t done = 0; done < size; done += kSector, sector++) {
            const auto place = Find(sector);
            if (!place) return std::nullopt;
            const uint64_t length = std::min(kSector, size - done);
            if (!runs.empty() && runs.back().file == place->file &&
                runs.back().offset + runs.back().length == place->offset) {
                runs.back().length += length;
            } else {
                runs.push_back({place->file, place->offset, length});
            }
        }
        return runs;
    }
};

class TableReader {
public:
    explicit TableReader(const Layout& layout) : layout_(layout) {}

    // every file and folder under the root; false when the table's damaged
    bool Read(std::vector<ImageEntry>& out) {
        std::ifstream first(layout_.files.front(), std::ios::binary);
        std::array<uint8_t, 8> root;
        if (!ReadAt(first, layout_.header + kMagic.size(), root)) return false;
        struct Folder {
            std::string path;
            uint32_t sector, size;
        };
        std::deque<Folder> folders{{"", Le32(root.data()), Le32(root.data() + 4)}};
        std::set<uint32_t> seen;
        while (!folders.empty()) {
            const Folder folder = std::move(folders.front());
            folders.pop_front();
            if (folder.size == 0) continue;
            // a folder inside itself
            if (!seen.insert(folder.sector).second) return false;
            std::vector<uint8_t> table;
            if (!Table(folder.sector, folder.size, table)) return false;
            std::set<uint32_t> records;
            std::vector<uint32_t> next{0};
            while (!next.empty()) {
                const uint32_t record = next.back();
                next.pop_back();
                if (!records.insert(record).second) return false;
                const size_t at = size_t(record) * 4;
                if (at + kRecordHeader > table.size()) return false;
                const uint8_t* p = table.data() + at;
                const uint32_t left = uint32_t(p[0]) | uint32_t(p[1]) << 8;
                const uint32_t right = uint32_t(p[2]) | uint32_t(p[3]) << 8;
                const uint32_t sector = Le32(p + 4), size = Le32(p + 8);
                const size_t name_length = p[13];
                if (name_length == 0 || at + kRecordHeader + name_length > table.size()) return false;
                if (left) next.push_back(left);
                if (right) next.push_back(right);
                ImageEntry entry;
                entry.path = folder.path + text::AsUtf8(std::string_view(
                                               reinterpret_cast<const char*>(p + kRecordHeader), name_length));
                entry.directory = (p[12] & kDirectory) != 0;
                if (entry.directory) {
                    folders.push_back({entry.path + "\\", sector, size});
                } else {
                    entry.size = size;
                    auto runs = layout_.Runs(sector, size);
                    // left without them, the file is there and not whole
                    if (runs) entry.extents = std::move(*runs);
                }
                out.push_back(std::move(entry));
                if (out.size() > kMaxEntries) return false;
            }
        }
        return true;
    }

private:
    bool Table(uint32_t sector, uint32_t size, std::vector<uint8_t>& out) const {
        if (size > kMaxTable) return false;
        const auto runs = layout_.Runs(sector, size);
        if (!runs) return false;
        out.resize(size);
        size_t done = 0;
        for (const Extent& run : *runs) {
            std::ifstream in(layout_.files[run.file], std::ios::binary);
            if (!ReadAt(in, run.offset, std::span(out).subspan(done, size_t(run.length)))) return false;
            done += size_t(run.length);
        }
        return true;
    }

    const Layout& layout_;
};

// a Games on Demand package's data files, in order
std::vector<fs::path> DataFiles(const fs::path& package) {
    std::vector<fs::path> files;
    fs::path folder = package;
    folder += ".data";
    std::error_code ec;
    fs::directory_iterator it(folder, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code entry_ec;
        const std::string name = it->path().filename().string();
        if (it->is_regular_file(entry_ec) && name.size() > 4 && (name[0] == 'D' || name[0] == 'd') &&
            std::all_of(name.begin() + 4, name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end(),
              [](const fs::path& a, const fs::path& b) { return a.filename() < b.filename(); });
    return files;
}

bool FindGodLayout(const fs::path& package, const GodHeader& header, Layout& layout, std::string& error) {
    layout.god = true;
    layout.files = DataFiles(package);
    if (header.data_files <= 1 && layout.files.empty()) layout.files = {package};
    if (layout.files.size() < header.data_files) {
        error = std::format("is a Games on Demand copy that should have {} data files and has {}",
                            header.data_files, layout.files.size());
        return false;
    }
    layout.first_sector = uint64_t(header.start_block) * 2;
    std::ifstream in(layout.files.front(), std::ios::binary);
    if (header.enhanced_layout && MagicAt(in, 0x2000)) {
        // the volume's header is kept apart, in the two sectors before the first
        layout.header = 0x2000;
        layout.skipped = 2;
        return true;
    }
    if (MagicAt(in, 0x12000)) {
        layout.header = 0x12000;
        return true;
    }
    if (MagicAt(in, 0xD000)) {
        // header and data in one file
        layout.header = 0xD000;
        layout.base = 0xB000;
        return true;
    }
    error = "is a Games on Demand copy whose data is damaged";
    return false;
}

bool FindIsoLayout(const fs::path& iso, Layout& layout) {
    std::ifstream in(iso, std::ios::binary);
    if (!in) return false;
    for (const uint64_t partition : kPartitions) {
        if (!MagicAt(in, partition + kVolumeSector * kSector)) continue;
        layout.files = {iso};
        layout.base = partition;
        layout.header = partition + kVolumeSector * kSector;
        return true;
    }
    return false;
}

}  // namespace

std::optional<GodHeader> ReadGodHeader(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::array<uint8_t, kPackageHeader> h;
    if (!in || !ReadAt(in, 0, h)) return std::nullopt;
    const std::string_view magic(reinterpret_cast<const char*>(h.data()), 4);
    if (magic != "LIVE" && magic != "PIRS" && magic != "CON ") return std::nullopt;
    if (Be32(&h[0x344]) != kGamesOnDemand || Be32(&h[0x3A9]) != kSvodVolume) return std::nullopt;
    GodHeader header;
    header.title_id = Be32(&h[0x360]);
    header.data_files = Be32(&h[0x39D]);
    header.enhanced_layout = (h[0x391] & kEnhancedLayout) != 0;
    header.start_block = uint32_t(h[0x395]) | uint32_t(h[0x396]) << 8 | uint32_t(h[0x397]) << 16;
    return header;
}

fs::path FindGodPackage(const fs::path& folder, uint32_t title_id) {
    // the package is in 00007000, in the title's folder, in the profile's, in Content
    constexpr int kDepth = 3;
    std::deque<std::pair<fs::path, int>> folders{{folder, 0}};
    while (!folders.empty()) {
        const auto [at, depth] = std::move(folders.front());
        folders.pop_front();
        std::vector<fs::path> files, inside;
        std::error_code ec;
        fs::directory_iterator it(at, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
            std::error_code entry_ec;
            if (it->is_directory(entry_ec)) {
                // a package's data files, not a folder of packages
                if (it->path().extension() != ".data") inside.push_back(it->path());
            } else if (it->is_regular_file(entry_ec)) {
                files.push_back(it->path());
            }
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& file : files) {
            const auto header = ReadGodHeader(file);
            if (header && header->title_id == title_id) return file;
        }
        if (depth == kDepth) continue;
        std::sort(inside.begin(), inside.end());
        for (fs::path& next : inside) folders.emplace_back(std::move(next), depth + 1);
    }
    return {};
}

std::shared_ptr<const GameSource> OpenDiscImage(const fs::path& path, std::string* error) {
    const auto fail = [&](std::string why) {
        if (error) *error = std::move(why);
        return nullptr;
    };
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return fail("isn't there");
    Layout layout;
    if (const auto header = ReadGodHeader(path)) {
        std::string why;
        if (!FindGodLayout(path, *header, layout, why)) return fail(std::move(why));
    } else if (!FindIsoLayout(path, layout)) {
        return fail("isn't an Xbox 360 disc image");
    }
    std::vector<ImageEntry> entries;
    if (!TableReader(layout).Read(entries)) return fail("is a disc image whose list of files is damaged");
    return ExtentSource(std::move(layout.files), std::move(entries));
}

}  // namespace band3::content
