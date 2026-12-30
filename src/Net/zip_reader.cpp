#include "zip_reader.h"

#include <array>
#include <algorithm>
#include <climits>
#include <fstream>
#include <string>
#include <system_error>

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
constexpr uint32_t kZip64EndSignature = 0x06064b50;

constexpr size_t kLocalSize = 30;
constexpr size_t kCentralSize = 46;
constexpr size_t kEndSize = 22;
constexpr size_t kZip64LocatorSize = 20;
constexpr size_t kZip64EndSize = 56;
constexpr uint16_t kZip64Extra = 0x0001;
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
uint64_t Read64(std::string_view s, size_t at) {
    return uint64_t{Read32(s, at)} | uint64_t{Read32(s, at + 4)} << 32;
}

// whether `size` bytes from `at` are within `limit` bytes, without overflowing
bool Within(uint64_t at, uint64_t size, uint64_t limit) { return at <= limit && size <= limit - at; }

template <typename T>
std::optional<T> Fail(std::string* error, std::string_view why) {
    if (error) *error = why;
    return std::nullopt;
}

// where a zip's central directory is, from its end record
struct Central {
    uint64_t at = 0;
    uint64_t size = 0;
    uint64_t count = 0;
};

// where the end record is in `tail`, the zip's last bytes: the last 22, or
// before a comment of up to 64 KiB that runs exactly to the end
std::optional<size_t> FindEnd(std::string_view tail) {
    if (tail.size() < kEndSize) return std::nullopt;
    const size_t last = tail.size() - kEndSize;
    for (size_t back = 0; back <= kMaxComment && back <= last; back++) {
        const size_t at = last - back;
        if (Read32(tail, at) == kEndSignature && Read16(tail, at + 20) == back) return at;
    }
    return std::nullopt;
}

// `tail` is the zip's last bytes, from `tail_at` of it: all a comment allows
// before the end record, or the whole zip
std::optional<Central> FindCentral(std::string_view tail, uint64_t tail_at, std::string* error) {
    using Result = Central;
    if (tail.size() < kEndSize) return Fail<Result>(error, "too short to be a zip");
    const std::optional<size_t> end = FindEnd(tail);
    if (!end) return Fail<Result>(error, "no end of central directory record");
    if (*end >= kZip64LocatorSize && Read32(tail, *end - kZip64LocatorSize) == kZip64LocatorSignature) {
        return Fail<Result>(error, "a zip64 zip");
    }
    const uint16_t disk = Read16(tail, *end + 4), central_disk = Read16(tail, *end + 6);
    const uint16_t count_here = Read16(tail, *end + 8), count = Read16(tail, *end + 10);
    const uint32_t central_size = Read32(tail, *end + 12), central_at = Read32(tail, *end + 16);
    if (count == 0xffff || central_size == 0xffffffffu || central_at == 0xffffffffu) {
        return Fail<Result>(error, "a zip64 zip");
    }
    if (disk != 0 || central_disk != 0 || count_here != count) return Fail<Result>(error, "a zip on more than one disk");
    if (!Within(central_at, central_size, tail_at + *end)) {
        return Fail<Result>(error, "the central directory is outside the zip");
    }
    return Central{central_at, central_size, count};
}

// a zip64 entry's sizes and offset, from its extra field `extra`, in place of
// those its header is too small for; false when they aren't there
bool ReadZip64Extra(std::string_view extra, Entry& entry) {
    constexpr uint64_t kTooSmall = 0xffffffffu;
    for (size_t at = 0; Within(at, 4, extra.size());) {
        const uint16_t id = Read16(extra, at), size = Read16(extra, at + 2);
        if (!Within(at + 4, size, extra.size())) return false;
        const std::string_view field = extra.substr(at + 4, size);
        at += size_t{4} + size;
        if (id != kZip64Extra) continue;
        size_t next = 0;
        // each is there only when its header field is full, in this order
        for (uint64_t* value : {&entry.size, &entry.compressed_size, &entry.offset}) {
            if (*value != kTooSmall) continue;
            if (!Within(next, 8, field.size())) return false;
            *value = Read64(field, next);
            next += 8;
        }
        return true;
    }
    return false;
}

// the entries of a central directory; with `any`, those that can't be
// extracted are there too, saying why, and zip64's are read
std::optional<std::vector<Entry>> ParseCentral(std::string_view central, uint64_t count, bool any,
                                               std::string* error) {
    using Result = std::vector<Entry>;
    Result entries;
    // no more than the directory has room for, whatever the zip claims
    entries.reserve(size_t(std::min<uint64_t>(count, central.size() / kCentralSize)));
    size_t at = 0;
    for (uint64_t i = 0; i < count; i++) {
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

        const bool zip64 = compressed_size == 0xffffffffu || size == 0xffffffffu || offset == 0xffffffffu ||
                           start_disk == 0xffff;
        Entry entry{
            .name = std::string(central.substr(at + kCentralSize, name_size)),
            .method = method,
            .crc32 = crc,
            .compressed_size = compressed_size,
            .size = size,
            .offset = offset,
            .unix_mode = (made_by >> 8) == kMadeOnUnix ? std::optional<uint32_t>(external >> 16) : std::nullopt,
        };
        if (zip64 && !(any && start_disk != 0xffff &&
                       ReadZip64Extra(central.substr(at + kCentralSize + name_size, extra_size), entry))) {
            entry.problem = "a zip64 entry";
        } else if (flags & kEncryptedFlags) {
            entry.problem = "an encrypted entry";
        } else if (method != kStored && method != kDeflated) {
            entry.problem = "an entry compressed with method " + std::to_string(method) + ", not stored or deflated";
        } else if (start_disk != 0) {
            entry.problem = "a zip on more than one disk";
        }
        if (!any && !entry.problem.empty()) return Fail<Result>(error, entry.problem);
        entries.push_back(std::move(entry));
        at += entry_size;
    }
    return entries;
}

}  // namespace

uint32_t Crc32(std::string_view data, uint32_t crc) {
    crc = ~crc;
    for (const char ch : data) crc = kCrcTable[(crc ^ static_cast<uint8_t>(ch)) & 0xff] ^ (crc >> 8);
    return ~crc;
}

std::optional<std::vector<Entry>> List(std::string_view zip, std::string* error) {
    const auto central = FindCentral(zip, 0, error);
    if (!central) return std::nullopt;
    return ParseCentral(zip.substr(central->at, central->size), central->count, false, error);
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

namespace {

// `size` bytes at `at` of an open file; false when they aren't all there
bool ReadAt(std::ifstream& file, uint64_t at, std::string& into, size_t size) {
    into.resize(size);
    file.clear();
    file.seekg(static_cast<std::streamoff>(at));
    file.read(into.data(), static_cast<std::streamsize>(size));
    return static_cast<size_t>(file.gcount()) == size;
}

}  // namespace

std::optional<std::vector<Entry>> ListFile(const std::filesystem::path& zip, std::string* error) {
    using Result = std::vector<Entry>;
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(zip, ec);
    std::ifstream file(zip, std::ios::binary);
    if (ec || !file) return Fail<Result>(error, "it can't be opened");
    const uint64_t tail_size = std::min<uint64_t>(size, kZip64LocatorSize + kEndSize + kMaxComment);
    std::string bytes;
    if (!ReadAt(file, size - tail_size, bytes, tail_size)) return Fail<Result>(error, "it can't be read");
    const auto central = FindCentral(bytes, size - tail_size, error);
    if (!central) return std::nullopt;
    if (!ReadAt(file, central->at, bytes, central->size)) return Fail<Result>(error, "it can't be read");
    return ParseCentral(bytes, central->count, false, error);
}

std::optional<std::vector<Entry>> ListAnyFile(const std::filesystem::path& zip, size_t max_entries,
                                              std::string* error) {
    using Result = std::vector<Entry>;
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(zip, ec);
    std::ifstream file(zip, std::ios::binary);
    if (ec || !file) return Fail<Result>(error, "it can't be opened");
    const uint64_t tail_size = std::min<uint64_t>(size, kZip64LocatorSize + kEndSize + kMaxComment);
    const uint64_t tail_at = size - tail_size;
    std::string bytes;
    if (!ReadAt(file, tail_at, bytes, size_t(tail_size))) return Fail<Result>(error, "it can't be read");
    const auto end = FindEnd(bytes);
    std::optional<Central> central;
    if (end && *end >= kZip64LocatorSize &&
        Read32(bytes, *end - kZip64LocatorSize) == kZip64LocatorSignature) {
        const uint64_t zip64_at = Read64(bytes, *end - kZip64LocatorSize + 8);
        if (!Within(zip64_at, kZip64EndSize, tail_at + *end)) {
            return Fail<Result>(error, "its zip64 record is outside the zip");
        }
        std::string record;
        if (!ReadAt(file, zip64_at, record, kZip64EndSize)) return Fail<Result>(error, "it can't be read");
        if (Read32(record, 0) != kZip64EndSignature) return Fail<Result>(error, "its zip64 record is broken");
        if (Read32(record, 16) != 0 || Read32(record, 20) != 0) {
            return Fail<Result>(error, "a zip on more than one disk");
        }
        central = Central{Read64(record, 48), Read64(record, 40), Read64(record, 32)};
        if (!Within(central->at, central->size, zip64_at)) {
            return Fail<Result>(error, "the central directory is outside the zip");
        }
    } else {
        central = FindCentral(bytes, tail_at, error);
        if (!central) return std::nullopt;
    }
    // the most an entry takes up: three 64 KiB texts after its header
    constexpr uint64_t kMaxEntry = kCentralSize + 3 * uint64_t{0xffff};
    // far over what any real list of max_entries takes, and what's read into memory
    constexpr uint64_t kMaxCentral = uint64_t{64} << 20;
    if (central->count > max_entries) return Fail<Result>(error, "it has too many files in it");
    if (central->size > std::min(kMaxCentral, central->count * kMaxEntry)) {
        return Fail<Result>(error, "its list of files is too big");
    }
    if (!ReadAt(file, central->at, bytes, size_t(central->size))) return Fail<Result>(error, "it can't be read");
    return ParseCentral(bytes, central->count, true, error);
}

std::string ExtractFile(const std::filesystem::path& zip, const Entry& entry, const ByteWriter& write) {
    if (entry.method != kStored && entry.method != kDeflated) return "not stored or deflated";
    if (entry.method == kStored && entry.size != entry.compressed_size) return "stored, but its sizes differ";
    std::error_code ec;
    const uintmax_t zip_size = std::filesystem::file_size(zip, ec);
    std::ifstream file(zip, std::ios::binary);
    if (ec || !file) return "it can't be opened";
    std::string header;
    if (!Within(entry.offset, kLocalSize, zip_size) || !ReadAt(file, entry.offset, header, kLocalSize) ||
        Read32(header, 0) != kLocalSignature) {
        return "its local header isn't within the zip";
    }
    const uint64_t data_at = entry.offset + kLocalSize + Read16(header, 26) + Read16(header, 28);
    if (!Within(data_at, entry.compressed_size, zip_size)) return "its data isn't within the zip";
    file.seekg(static_cast<std::streamoff>(data_at));

    uint64_t left = entry.compressed_size, written = 0;
    uint32_t crc = 0;
    bool read_failed = false, too_long = false;
    const ByteReader read = [&](std::span<uint8_t> into) -> size_t {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(left, into.size()));
        if (want == 0) return 0;
        file.read(reinterpret_cast<char*>(into.data()), static_cast<std::streamsize>(want));
        const size_t got = static_cast<size_t>(file.gcount());
        read_failed = got < want;
        left -= got;
        return got;
    };
    const ByteWriter checked = [&](std::span<const uint8_t> bytes) {
        if (bytes.size() > entry.size - written) {
            too_long = true;
            return false;
        }
        written += bytes.size();
        crc = Crc32(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), crc);
        return write(bytes);
    };

    InflateResult result = InflateResult::kDone;
    if (entry.method == kDeflated) {
        result = Inflate(read, checked);
    } else {
        std::vector<uint8_t> bytes(size_t{1} << 18);
        while (result == InflateResult::kDone) {
            const size_t got = read(bytes);
            if (got == 0) break;
            if (!checked(std::span(bytes).first(got))) result = InflateResult::kStopped;
        }
    }
    if (read_failed) return "it can't be read";
    if (too_long) return "it's more than its size";
    if (result == InflateResult::kStopped) return "it was stopped";
    if (result == InflateResult::kBroken) return "its data doesn't inflate";
    if (written != entry.size) return "it's short of its size";
    if (crc != entry.crc32) return "its CRC-32 doesn't match";
    return "";
}

}
