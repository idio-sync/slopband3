#include "header_cache.h"
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace band3::content {

namespace {

namespace fs = std::filesystem;

// The file: kMagic, the entries' count, the entries, then a hash of all that.
// Numbers are little-endian; strings are a length and UTF-8 (a display name
// UTF-16). A change to it changes the magic's digit.
constexpr std::string_view kMagic = "B3HDRS1\n";

uint64_t Hash(std::string_view bytes) {  // FNV-1a
    uint64_t hash = 0xCBF29CE484222325;
    for (const char c : bytes) hash = (hash ^ uint8_t(c)) * 0x100000001B3;
    return hash;
}

template <typename T>
void Put(std::string& out, T value) {
    for (size_t i = 0; i < sizeof(T); i++) out += char(uint64_t(value) >> (i * 8) & 0xFF);
}

void PutText(std::string& out, std::string_view text) {
    Put(out, uint32_t(text.size()));
    out += text;
}

// reads what Put and PutText wrote; past the end, ok is false and all is zero
struct Reader {
    std::string_view rest;
    bool ok = true;

    std::string_view Take(size_t size) {
        if (!ok || size > rest.size()) {
            ok = false;
            return {};
        }
        const std::string_view taken = rest.substr(0, size);
        rest.remove_prefix(size);
        return taken;
    }
    template <typename T>
    T Get() {
        uint64_t value = 0;
        const std::string_view bytes = Take(sizeof(T));
        for (size_t i = 0; i < bytes.size(); i++) value |= uint64_t(uint8_t(bytes[i])) << (i * 8);
        return T(value);
    }
    std::string_view Text() { return Take(Get<uint32_t>()); }
};

std::string Utf8(const fs::path& path) {
    const auto s = path.u8string();
    return std::string(s.begin(), s.end());
}

}

std::optional<HeaderCache::Entry> HeaderCache::Find(const fs::path& path, const Stamp& stamp) {
    std::lock_guard lock(mutex_);
    const auto known = known_.find(path);
    if (known == known_.end() || known->second.entry.stamp != stamp) return std::nullopt;
    known->second.seen = true;
    return known->second.entry;
}

void HeaderCache::Add(const fs::path& path, const Stamp& stamp, std::optional<PackageHeader> header) {
    std::lock_guard lock(mutex_);
    known_.insert_or_assign(path, Known{{stamp, std::move(header)}, true});
    added_++;
    changed_ = true;
}

void HeaderCache::Forget(const fs::path& path) {
    std::lock_guard lock(mutex_);
    if (known_.erase(path)) changed_ = true;
}

size_t HeaderCache::added() const {
    std::lock_guard lock(mutex_);
    return added_;
}

bool HeaderCache::Load(const fs::path& file) {
    std::lock_guard lock(mutex_);
    known_.clear();
    added_ = 0;
    changed_ = false;
    std::ifstream in(file, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    if (bytes.size() < kMagic.size() + sizeof(uint64_t) || !bytes.starts_with(kMagic)) return false;
    const std::string_view hashed = std::string_view(bytes).substr(0, bytes.size() - sizeof(uint64_t));
    if (Reader{std::string_view(bytes).substr(hashed.size())}.Get<uint64_t>() != Hash(hashed)) return false;
    Reader reader{hashed.substr(kMagic.size())};
    const auto count = reader.Get<uint32_t>();
    for (uint32_t i = 0; i < count && reader.ok; i++) {
        const std::string_view path = reader.Text();
        Entry entry;
        entry.stamp.size = reader.Get<uint64_t>();
        entry.stamp.modified = reader.Get<int64_t>();
        if (reader.Get<uint8_t>()) {
            PackageHeader& header = entry.header.emplace();
            header.magic = reader.Get<uint32_t>();
            header.content_type = reader.Get<uint32_t>();
            header.title_id = reader.Get<uint32_t>();
            header.license_mask = reader.Get<uint32_t>();
            header.content_id = reader.Text();
            const std::string_view name = reader.Text();
            for (size_t c = 0; c + 1 < name.size(); c += 2) {
                header.display_name += char16_t(uint8_t(name[c]) | uint8_t(name[c + 1]) << 8);
            }
        }
        if (reader.ok) known_.emplace(fs::path(std::u8string(path.begin(), path.end())), Known{std::move(entry)});
    }
    if (reader.ok && reader.rest.empty()) return true;
    known_.clear();
    return false;
}

std::string HeaderCache::Save(const fs::path& file, bool keep_unseen) {
    std::lock_guard lock(mutex_);
    if (!keep_unseen && std::erase_if(known_, [](const auto& known) { return !known.second.seen; })) changed_ = true;
    if (!changed_) return {};
    std::string bytes(kMagic);
    Put(bytes, uint32_t(known_.size()));
    for (const auto& [path, known] : known_) {
        PutText(bytes, Utf8(path));
        Put(bytes, known.entry.stamp.size);
        Put(bytes, known.entry.stamp.modified);
        Put(bytes, uint8_t(known.entry.header.has_value()));
        if (!known.entry.header) continue;
        const PackageHeader& header = *known.entry.header;
        Put(bytes, header.magic);
        Put(bytes, header.content_type);
        Put(bytes, header.title_id);
        Put(bytes, header.license_mask);
        PutText(bytes, header.content_id);
        Put(bytes, uint32_t(header.display_name.size() * 2));
        for (const char16_t c : header.display_name) Put(bytes, uint16_t(c));
    }
    Put(bytes, Hash(bytes));
    // whole or not at all: beside it, then in its place
    fs::path temp = file;
    temp += ".tmp";
    std::error_code ec;
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.close();
        if (!out) {
            fs::remove(temp, ec);
            return "couldn't write " + Utf8(temp);
        }
    }
    fs::rename(temp, file, ec);
    if (ec) {
        std::error_code gone;
        fs::remove(temp, gone);
        return "couldn't replace " + Utf8(file) + ": " + ec.message();
    }
    changed_ = false;
    return {};
}

}
