#include "zip_writer.h"
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include "zip_reader.h"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "src/ThirdParty/stb/stb_image_write.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace band3::zip {

namespace {

constexpr uint16_t kVersion = 20;       // 2.0: deflate
constexpr uint16_t kUtf8Names = 1 << 11;

void Put(std::string& out, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; i++) out += char(value >> (8 * i));
}

// zlib's stream without its 2-byte header and 4-byte checksum is deflate's
std::string Deflate(const std::string& data) {
    int size = 0;
    auto* bytes = reinterpret_cast<unsigned char*>(const_cast<char*>(data.data()));
    unsigned char* packed = stbi_zlib_compress(bytes, int(data.size()), &size, 8);
    std::string out;
    if (packed && size > 6) out.assign(reinterpret_cast<const char*>(packed) + 2, size_t(size) - 6);
    std::free(packed);
    return out;
}

// DOS's date and time, the date in the high half
uint32_t DosTime() {
    const std::time_t now = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    const uint32_t date = uint32_t(t.tm_year - 80) << 9 | uint32_t(t.tm_mon + 1) << 5 | uint32_t(t.tm_mday);
    const uint32_t time = uint32_t(t.tm_hour) << 11 | uint32_t(t.tm_min) << 5 | uint32_t(t.tm_sec / 2);
    return date << 16 | time;
}

}

std::string Write(const std::vector<File>& files) {
    std::string out, directory;
    const uint32_t when = DosTime();
    for (const File& file : files) {
        std::string packed = Deflate(file.data);
        const bool stored = packed.empty() || packed.size() >= file.data.size();
        const std::string& body = stored ? file.data : packed;
        const uint32_t offset = uint32_t(out.size());
        // what the local header and the directory's entry share
        std::string common;
        Put(common, kVersion, 2);
        Put(common, kUtf8Names, 2);
        Put(common, stored ? 0 : 8, 2);
        Put(common, when, 4);
        Put(common, Crc32(file.data), 4);
        Put(common, uint32_t(body.size()), 4);
        Put(common, uint32_t(file.data.size()), 4);
        Put(common, uint32_t(file.name.size()), 2);
        Put(common, 0, 2);  // no extra field
        Put(out, 0x04034B50, 4);
        out += common + file.name + body;
        Put(directory, 0x02014B50, 4);
        Put(directory, kVersion, 2);  // made by
        directory += common;
        Put(directory, 0, 2);  // comment
        Put(directory, 0, 2);  // disk
        Put(directory, 0, 2);  // internal attributes
        Put(directory, 0, 4);  // external attributes
        Put(directory, offset, 4);
        directory += file.name;
    }
    const uint32_t start = uint32_t(out.size());
    out += directory;
    Put(out, 0x06054B50, 4);
    Put(out, 0, 4);  // disks
    Put(out, uint32_t(files.size()), 2);
    Put(out, uint32_t(files.size()), 2);
    Put(out, uint32_t(directory.size()), 4);
    Put(out, start, 4);
    Put(out, 0, 2);  // comment
    return out;
}

}
