#include "song_zip.h"

#include <algorithm>
#include <fstream>
#include <system_error>
#include "package_scan.h"

namespace band3::content::song_zip {

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kTypeMask = 0170000, kLink = 0120000;
constexpr size_t kMaxNameBytes = 150;

// a name Windows takes for a device whatever its extension
bool IsDeviceName(std::string_view name) {
    std::string stem = LowerAscii(name.substr(0, name.find('.')));
    while (stem.ends_with(' ')) stem.pop_back();
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || stem == "conin$" || stem == "conout$") {
        return true;
    }
    return stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '1' &&
           stem[3] <= '9';
}

// a zip path's parts; some Windows programs write backslashes
std::vector<std::string_view> Parts(std::string_view path) {
    std::vector<std::string_view> parts;
    for (size_t start = 0; start <= path.size();) {
        const size_t end = std::min(path.find_first_of("/\\", start), path.size());
        if (end > start) parts.push_back(path.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

// how long the character starting `text` is; 0 when it isn't UTF-8
size_t CharacterSize(std::string_view text) {
    const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned char first = byte(0);
    if (first < 0x80) return 1;
    const size_t size = first >= 0xc2 && first < 0xe0 ? 2 : first >= 0xe0 && first < 0xf0 ? 3
                        : first >= 0xf0 && first < 0xf5 ? 4 : 0;
    if (size == 0 || text.size() < size) return 0;
    for (size_t i = 1; i < size; i++) {
        if ((byte(i) & 0xc0) != 0x80) return 0;
    }
    // longer than it need be, half of a pair, or past the last character
    if ((first == 0xe0 && byte(1) < 0xa0) || (first == 0xed && byte(1) >= 0xa0) ||
        (first == 0xf0 && byte(1) < 0x90) || (first == 0xf4 && byte(1) >= 0x90)) {
        return 0;
    }
    return size;
}

}  // namespace

bool IsUtf8(std::string_view text) {
    while (!text.empty()) {
        const size_t size = CharacterSize(text);
        if (size == 0) return false;
        text.remove_prefix(size);
    }
    return true;
}

std::string LowerAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string Utf8(const fs::path& path) {
    try {
        const auto text = path.u8string();
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    } catch (const std::system_error&) {
        return "_";
    }
}

fs::path FromUtf8(std::string_view text) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

std::string LimitName(std::string_view name, size_t max_bytes) {
    if (name.size() <= max_bytes) return std::string(name);
    std::string_view extension;
    if (const size_t dot = name.rfind('.'); dot != name.npos && dot > 0 && name.size() - dot <= 6) {
        extension = name.substr(dot);
    }
    if (extension.size() >= max_bytes) extension = {};
    std::string_view stem = name.substr(0, max_bytes - extension.size());
    // not in the middle of a character
    size_t end = stem.size();
    while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) end--;
    std::string out(stem.substr(0, end));
    while (extension.empty() && (out.ends_with(' ') || out.ends_with('.'))) out.pop_back();
    return out + std::string(extension);
}

std::string SafeFileName(std::string_view name) {
    std::string out;
    const bool utf8 = IsUtf8(name);
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        const bool bad = u < 0x20 || u == 0x7f || (!utf8 && u >= 0x80) ||
                         std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos;
        out += bad ? '_' : c;
    }
    out = LimitName(out, kMaxNameBytes);
    while (out.starts_with(' ')) out.erase(0, 1);
    // Windows drops these from the end of a name
    while (out.ends_with(' ') || out.ends_with('.')) out.pop_back();
    if (out.empty()) return "song";
    if (IsDeviceName(out)) out.insert(0, "_");
    if (IsSetAside(FromUtf8(LowerAscii(out)))) out += "_";
    return out;
}

std::string WhyRefused(const zip::Entry& entry) {
    const std::string_view name = entry.name;
    if (name.empty()) return "a file without a name";
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f) return "a control character in a name";
        // a drive, or a stream of another file
        if (c == ':') return "a colon in a name";
    }
    if (name.front() == '/' || name.front() == '\\') return "a path from the root of a drive";
    for (const std::string_view part : Parts(name)) {
        // Windows drops trailing dots and spaces, so ".. " is ".." too
        std::string_view trimmed = part;
        while (trimmed.ends_with(' ')) trimmed.remove_suffix(1);
        if (trimmed == "..") return "a path out of the zip";
        if (IsDeviceName(part)) return "a Windows device's name";
    }
    if (entry.unix_mode && (*entry.unix_mode & kTypeMask) == kLink) return "a link";
    return {};
}

std::string WhyNot(const zip::Entry& entry) {
    if (entry.problem.empty()) return {};
    if (entry.problem == "an encrypted entry") return "it's locked with a password";
    return "it's " + entry.problem;
}

std::optional<Listing> List(const fs::path& zip, std::string* error) {
    auto entries = zip::ListAnyFile(zip, kMaxEntries, error);
    if (!entries) return std::nullopt;
    Listing listing;
    for (zip::Entry& entry : *entries) {
        if (std::string why = WhyRefused(entry); !why.empty()) {
            if (listing.refused++ == 0) listing.refused_why = std::move(why);
            continue;
        }
        if (entry.name.ends_with('/') || entry.name.ends_with('\\')) continue;
        const auto parts = Parts(entry.name);
        // what macOS adds beside each file
        if (parts.empty() || parts.front() == "__MACOSX" || parts.back().starts_with("._")) continue;
        File file;
        for (size_t i = 0; i + 1 < parts.size(); i++) {
            if (parts[i] == ".") continue;
            if (!file.folder.empty()) file.folder += '/';
            file.folder += SafeFileName(parts[i]);
        }
        file.name = SafeFileName(parts.back());
        file.entry = std::move(entry);
        listing.files.push_back(std::move(file));
    }
    return listing;
}

std::string Peek(const fs::path& zip, const zip::Entry& entry, size_t count) {
    std::string out;
    if (!entry.problem.empty()) return out;
    zip::ExtractFile(zip, entry, [&](std::span<const uint8_t> bytes) {
        const size_t take = std::min(bytes.size(), count - out.size());
        out.append(reinterpret_cast<const char*>(bytes.data()), take);
        return out.size() < count;
    });
    return out;
}

std::string Extract(const fs::path& zip, const zip::Entry& entry, const fs::path& out, Budget& budget,
                    const std::function<bool()>& stop) {
    if (!entry.problem.empty()) return WhyNot(entry);
    // before anything's written; the bytes are counted below all the same
    if (entry.size > budget.left) return "the zip unpacks to too much";
    std::string problem;
    {
        std::ofstream file(out, std::ios::binary | std::ios::trunc);
        if (!file) return "it can't be written";
        std::string written;
        const std::string error = zip::ExtractFile(zip, entry, [&](std::span<const uint8_t> bytes) {
            if (stop && stop()) {
                written = "stopped";
            } else if (bytes.size() > budget.left) {
                written = "the zip unpacks to too much";
            } else {
                budget.left -= bytes.size();
                file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
                if (!file) written = "it can't be written";
            }
            return written.empty();
        });
        file.close();
        problem = !written.empty() ? written : !error.empty() ? error : !file ? "it can't be written" : "";
    }
    if (!problem.empty()) {
        std::error_code ec;
        fs::remove(out, ec);
    }
    return problem;
}

}
