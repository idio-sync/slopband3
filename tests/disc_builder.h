#pragma once
// Makes small Xbox 360 disc images for the tests: an XDVDFS volume, as an .iso
// holds it, and the same volume cut into a Games on Demand copy's data files.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace disc_test {

inline constexpr size_t kSector = 0x800;
inline constexpr std::string_view kMagic = "MICROSOFT*XBOX*MEDIA";

// files by path, `/` between folders
using Files = std::map<std::string, std::string>;

inline void PutLe32(std::string& out, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) out[at + i] = char(v >> (8 * i));
}
inline void PutBe32(std::string& out, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) out[at + i] = char(v >> (24 - 8 * i));
}

class Volume {
public:
    // sectors 32 and 33 are the volume's header; what's before them is empty
    explicit Volume(const Files& files) : out_(34 * kSector, '\0') {
        const auto [sector, size] = Folder(files);
        std::memcpy(out_.data() + 32 * kSector, kMagic.data(), kMagic.size());
        PutLe32(out_, 32 * kSector + 20, sector);
        PutLe32(out_, 32 * kSector + 24, size);
    }
    const std::string& bytes() const { return out_; }

private:
    struct Record {
        std::string name;
        uint32_t sector, size;
        uint8_t attributes;
    };

    std::pair<uint32_t, uint32_t> Store(const std::string& data) {
        if (data.empty()) return {0, 0};
        const uint32_t sector = uint32_t(out_.size() / kSector);
        out_ += data;
        out_.resize((out_.size() + kSector - 1) / kSector * kSector, '\0');
        return {sector, uint32_t(data.size())};
    }

    std::pair<uint32_t, uint32_t> Folder(const Files& files) {
        std::map<std::string, Files> folders;
        std::vector<Record> records;
        for (const auto& [path, data] : files) {
            const size_t slash = path.find('/');
            if (slash != std::string::npos) {
                folders[path.substr(0, slash)][path.substr(slash + 1)] = data;
                continue;
            }
            const auto [sector, size] = Store(data);
            records.push_back({path, sector, size, 0x80});
        }
        for (const auto& [name, inside] : folders) {
            const auto [sector, size] = Folder(inside);
            records.push_back({name, sector, size, 0x10});
        }
        // a tree: the middle record first, the ones before it on its left
        std::sort(records.begin(), records.end(), [](const Record& a, const Record& b) { return a.name < b.name; });
        std::string table;
        if (!records.empty()) Node(records, 0, records.size(), table);
        return Store(table);
    }

    // records [from, to) as a tree in `table`; its root's place, in 4-byte steps
    uint16_t Node(const std::vector<Record>& records, size_t from, size_t to, std::string& table) {
        const size_t middle = (from + to) / 2;
        const Record& r = records[middle];
        const size_t at = table.size();
        table.resize(at + (14 + r.name.size() + 3) / 4 * 4, '\xFF');
        PutLe32(table, at + 4, r.sector);
        PutLe32(table, at + 8, r.size);
        table[at + 12] = char(r.attributes);
        table[at + 13] = char(r.name.size());
        std::memcpy(table.data() + at + 14, r.name.data(), r.name.size());
        const uint16_t left = from < middle ? Node(records, from, middle, table) : 0;
        const uint16_t right = middle + 1 < to ? Node(records, middle + 1, to, table) : 0;
        table[at] = char(left & 0xFF);
        table[at + 1] = char(left >> 8);
        table[at + 2] = char(right & 0xFF);
        table[at + 3] = char(right >> 8);
        return uint16_t(at / 4);
    }

    std::string out_;
};

inline void WriteFile(const std::filesystem::path& path, const std::string& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
}

// a package header: LIVE, its content type and title
inline std::string PackageHeader(uint32_t content_type, uint32_t title_id, uint32_t data_files = 0,
                                 uint32_t volume_type = 0) {
    std::string h(0x971A, '\0');
    std::memcpy(h.data(), "LIVE", 4);
    PutBe32(h, 0x344, content_type);
    PutBe32(h, 0x348, 2);
    PutBe32(h, 0x360, title_id);
    h[0x379] = 0x24;  // the volume descriptor's size
    PutBe32(h, 0x39D, data_files);
    PutBe32(h, 0x3A9, volume_type);
    return h;
}

// A Games on Demand copy of the volume: the package at `package`, and
// `package`.data/Data0000... Each data file starts with a block of hashes of
// the tables after it, then a table before every 0xCC blocks of data.
// `enhanced` is the console's own layout, which leaves out the volume's first
// 32 sectors; without it, all of them are kept, as iso2god writes them.
inline void WriteGod(const std::filesystem::path& package, uint32_t title_id, const std::string& volume,
                     bool enhanced = true) {
    constexpr size_t kBlock = 0x1000, kBlocksPerTable = 0xCC, kBlocksPerFile = 0xA1C4;
    std::vector<std::string> files;
    size_t block = 0;
    for (size_t at = enhanced ? 32 * kSector : 0; at < volume.size(); at += kBlock, block++) {
        const size_t in_file = block % kBlocksPerFile;
        if (in_file == 0) files.emplace_back(kBlock, '\0');
        if (in_file % kBlocksPerTable == 0) files.back().append(kBlock, '\0');
        std::string piece = volume.substr(at, kBlock);
        piece.resize(kBlock, '\0');
        files.back() += piece;
    }
    std::string header = PackageHeader(0x7000, title_id, uint32_t(files.size()), 1);
    if (enhanced) {
        header[0x391] = 0x40;
        header[0x395] = 0x11;  // the first block after the volume's header, in 0x1000s
    }
    WriteFile(package, header);
    for (size_t i = 0; i < files.size(); i++) {
        char name[16];
        std::snprintf(name, sizeof(name), "Data%04u", unsigned(i));
        std::filesystem::path folder = package;
        folder += ".data";
        WriteFile(folder / name, files[i]);
    }
}

}  // namespace disc_test
