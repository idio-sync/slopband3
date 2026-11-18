#pragma once
// Building zips in memory for the tests (zip_reader_test.cpp,
// update_apply_test.cpp): every entry stored as it is, made on Unix with a
// mode of its own.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "src/Net/zip_reader.h"

namespace test_zip {

inline void Put16(std::string& out, uint32_t v) {
    out += static_cast<char>(v & 0xff);
    out += static_cast<char>((v >> 8) & 0xff);
}
inline void Put32(std::string& out, uint32_t v) {
    Put16(out, v & 0xffff);
    Put16(out, v >> 16);
}

// an entry of a zip built here, stored as it is
struct File {
    std::string name;
    std::string data;
    uint16_t flags = 0;
    uint16_t method = 0;
    // what the headers say, when not the data's own
    std::optional<uint32_t> crc = std::nullopt;
    std::optional<uint32_t> size = std::nullopt;
    // its st_mode, as zip's external attributes carry it
    uint32_t mode = 0100644u;
};

// a zip of `files`, every one stored, with `comment` after its end record
inline std::string StoredZip(const std::vector<File>& files, std::string_view comment = "") {
    std::string out, central;
    for (const File& f : files) {
        const uint32_t crc = f.crc.value_or(band3::zip::Crc32(f.data));
        const uint32_t size = f.size.value_or(static_cast<uint32_t>(f.data.size()));
        const auto offset = static_cast<uint32_t>(out.size());
        Put32(out, 0x04034b50);
        Put16(out, 20);
        Put16(out, f.flags);
        Put16(out, f.method);
        Put32(out, 0);  // time and date
        Put32(out, crc);
        Put32(out, size);
        Put32(out, size);
        Put16(out, static_cast<uint32_t>(f.name.size()));
        Put16(out, 0);
        out += f.name;
        out += f.data;

        Put32(central, 0x02014b50);
        Put16(central, 3 << 8 | 20);  // made on Unix
        Put16(central, 20);
        Put16(central, f.flags);
        Put16(central, f.method);
        Put32(central, 0);
        Put32(central, crc);
        Put32(central, size);
        Put32(central, size);
        Put16(central, static_cast<uint32_t>(f.name.size()));
        Put16(central, 0);  // extra
        Put16(central, 0);  // comment
        Put16(central, 0);  // disk
        Put16(central, 0);  // internal attributes
        Put32(central, f.mode << 16);
        Put32(central, offset);
        central += f.name;
    }
    const auto central_at = static_cast<uint32_t>(out.size());
    out += central;
    Put32(out, 0x06054b50);
    Put16(out, 0);
    Put16(out, 0);
    Put16(out, static_cast<uint32_t>(files.size()));
    Put16(out, static_cast<uint32_t>(files.size()));
    Put32(out, static_cast<uint32_t>(central.size()));
    Put32(out, central_at);
    Put16(out, static_cast<uint32_t>(comment.size()));
    out += comment;
    return out;
}

}
