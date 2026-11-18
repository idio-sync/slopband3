#include "zip_reader.h"

#include <array>
#include <climits>
#include <string>

// clang targeting MSVC defines _MSC_VER too, but takes GCC's pragmas
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
// this file's own, static, for its raw inflate only (as milo.cpp's)
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#include "src/ThirdParty/stb/stb_image.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace band3::zip {

namespace {

constexpr uint32_t kLocalSignature = 0x04034b50;
constexpr uint32_t kCentralSignature = 0x02014b50;
constexpr uint32_t kEndSignature = 0x06054b50;
constexpr uint32_t kZip64LocatorSignature = 0x07064b50;

constexpr size_t kLocalSize = 30;
constexpr size_t kCentralSize = 46;
constexpr size_t kEndSize = 22;
constexpr size_t kZip64LocatorSize = 20;
constexpr size_t kMaxComment = 0xffff;

// general purpose flags: encrypted, strongly encrypted, central directory encrypted
constexpr uint16_t kEncryptedFlags = 1 << 0 | 1 << 6 | 1 << 13;
constexpr uint16_t kStored = 0;
constexpr uint16_t kDeflated = 8;
// the "made by" system of an entry zipped on Unix, whose external attributes'
// upper half is its st_mode
constexpr uint8_t kMadeOnUnix = 3;
// deflate expands at most about 1032 times; a size claiming more is a lie, and
// isn't allocated
constexpr uint64_t kMaxInflateRatio = 1100;

constexpr std::array<uint32_t, 256> MakeCrcTable() {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int bit = 0; bit < 8; bit++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        table[i] = c;
    }
    return table;
}
constexpr std::array<uint32_t, 256> kCrcTable = MakeCrcTable();

// little-endian at `at`, which the caller has checked is within `s`
uint16_t Read16(std::string_view s, size_t at) {
    return static_cast<uint16_t>(static_cast<uint8_t>(s[at]) | static_cast<uint8_t>(s[at + 1]) << 8);
}
uint32_t Read32(std::string_view s, size_t at) {
    return uint32_t{Read16(s, at)} | uint32_t{Read16(s, at + 2)} << 16;
}

// whether `size` bytes from `at` are within `limit` bytes, without overflowing
bool Within(uint64_t at, uint64_t size, uint64_t limit) { return at <= limit && size <= limit - at; }

template <typename T>
std::optional<T> Fail(std::string* error, std::string_view why) {
    if (error) *error = why;
    return std::nullopt;
}

}  // namespace

uint32_t Crc32(std::string_view data, uint32_t crc) {
    crc = ~crc;
    for (const char ch : data) crc = kCrcTable[(crc ^ static_cast<uint8_t>(ch)) & 0xff] ^ (crc >> 8);
    return ~crc;
}

std::optional<std::vector<Entry>> List(std::string_view zip, std::string* error) {
    using Result = std::vector<Entry>;
    if (zip.size() < kEndSize) return Fail<Result>(error, "too short to be a zip");

    // the end record: the last 22 bytes, or before a comment of up to 64 KiB
    // that runs exactly to the end
    std::optional<size_t> end;
    const size_t last = zip.size() - kEndSize;
    for (size_t back = 0; back <= kMaxComment && back <= last; back++) {
        const size_t at = last - back;
        if (Read32(zip, at) == kEndSignature && Read16(zip, at + 20) == back) {
            end = at;
            break;
        }
    }
    if (!end) return Fail<Result>(error, "no end of central directory record");
    if (*end >= kZip64LocatorSize && Read32(zip, *end - kZip64LocatorSize) == kZip64LocatorSignature) {
        return Fail<Result>(error, "a zip64 zip");
    }
    const uint16_t disk = Read16(zip, *end + 4), central_disk = Read16(zip, *end + 6);
    const uint16_t count_here = Read16(zip, *end + 8), count = Read16(zip, *end + 10);
    const uint32_t central_size = Read32(zip, *end + 12), central_at = Read32(zip, *end + 16);
    if (count == 0xffff || central_size == 0xffffffffu || central_at == 0xffffffffu) {
        return Fail<Result>(error, "a zip64 zip");
    }
    if (disk != 0 || central_disk != 0 || count_here != count) return Fail<Result>(error, "a zip on more than one disk");
    if (!Within(central_at, central_size, *end)) return Fail<Result>(error, "the central directory is outside the zip");

    const std::string_view central = zip.substr(central_at, central_size);
    Result entries;
    entries.reserve(count);
    size_t at = 0;
    for (uint16_t i = 0; i < count; i++) {
        if (!Within(at, kCentralSize, central.size()) || Read32(central, at) != kCentralSignature) {
            return Fail<Result>(error, "a central directory entry is broken");
        }
        const uint16_t made_by = Read16(central, at + 4);
        const uint16_t flags = Read16(central, at + 8);
        const uint16_t method = Read16(central, at + 10);
        const uint32_t crc = Read32(central, at + 16);
        const uint32_t compressed_size = Read32(central, at + 20);
        const uint32_t size = Read32(central, at + 24);
        const uint16_t name_size = Read16(central, at + 28);
        const uint16_t extra_size = Read16(central, at + 30);
        const uint16_t comment_size = Read16(central, at + 32);
        const uint16_t start_disk = Read16(central, at + 34);
        const uint32_t external = Read32(central, at + 38);
        const uint32_t offset = Read32(central, at + 42);
        const size_t entry_size = kCentralSize + name_size + extra_size + comment_size;
        if (!Within(at, entry_size, central.size())) return Fail<Result>(error, "a central directory entry is cut short");

        if (compressed_size == 0xffffffffu || size == 0xffffffffu || offset == 0xffffffffu || start_disk == 0xffff) {
            return Fail<Result>(error, "a zip64 entry");
        }
        if (flags & kEncryptedFlags) return Fail<Result>(error, "an encrypted entry");
        if (method != kStored && method != kDeflated) {
            return Fail<Result>(error, "an entry compressed with method " + std::to_string(method) +
                                           ", not stored or deflated");
        }
        if (start_disk != 0) return Fail<Result>(error, "a zip on more than one disk");

        entries.push_back(Entry{
            .name = std::string(central.substr(at + kCentralSize, name_size)),
            .method = method,
            .crc32 = crc,
            .compressed_size = compressed_size,
            .size = size,
            .offset = offset,
            .unix_mode = (made_by >> 8) == kMadeOnUnix ? std::optional<uint32_t>(external >> 16) : std::nullopt,
        });
        at += entry_size;
    }
    return entries;
}

std::optional<std::string> Extract(std::string_view zip, const Entry& entry, std::string* error) {
    using Result = std::string;
    if (entry.method != kStored && entry.method != kDeflated) return Fail<Result>(error, "not stored or deflated");
    if (!Within(entry.offset, kLocalSize, zip.size()) || Read32(zip, entry.offset) != kLocalSignature) {
        return Fail<Result>(error, "its local header isn't within the zip");
    }
    // the local header's own name and extra field, which may differ from the
    // central directory's
    const uint64_t data_at = entry.offset + kLocalSize + Read16(zip, entry.offset + 26) + Read16(zip, entry.offset + 28);
    if (!Within(data_at, entry.compressed_size, zip.size())) return Fail<Result>(error, "its data isn't within the zip");
    const std::string_view data = zip.substr(data_at, entry.compressed_size);

    std::string out;
    if (entry.method == kStored) {
        if (entry.size != entry.compressed_size) return Fail<Result>(error, "stored, but its sizes differ");
        out = data;
    } else {
        if (entry.size > INT_MAX || data.size() > INT_MAX ||
            entry.size > entry.compressed_size * kMaxInflateRatio + 1024) {
            return Fail<Result>(error, "too large to inflate");
        }
        out.resize(entry.size);
        const int inflated = stbi_zlib_decode_noheader_buffer(out.data(), static_cast<int>(out.size()), data.data(),
                                                              static_cast<int>(data.size()));
        if (inflated < 0) return Fail<Result>(error, "its data doesn't inflate to its size");
        if (static_cast<uint64_t>(inflated) != entry.size) return Fail<Result>(error, "it inflates short of its size");
    }
    if (Crc32(out) != entry.crc32) return Fail<Result>(error, "its CRC-32 doesn't match");
    return out;
}

}
