#include "shortcuts.h"
#include <algorithm>
#include <charconv>
#include <utility>
#include "src/Net/zip_reader.h"

namespace band3::steam {

namespace {

constexpr char kObject = 0;
constexpr char kText = 1;
constexpr char kNumber = 2;
constexpr char kEnd = 8;
// a game's tags are as deep as Steam goes: the list, the game, its tags
constexpr int kDeepest = 8;

bool SameKey(std::string_view a, std::string_view b) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return lower(x) == lower(y); });
}

// one key and its value
struct Field {
    char type = 0;
    std::string_view key;
    // the value's bytes, text without its NUL; an object's from after its key
    // to its closing byte
    size_t begin = 0, end = 0;
    // where the field after it starts
    size_t next = 0;
};

class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}

    // the field at `at`; nullopt when it isn't whole
    std::optional<Field> Read(size_t at, int depth) const {
        Field f;
        if (at >= bytes_.size()) return std::nullopt;
        f.type = bytes_[at];
        const size_t key_end = bytes_.find('\0', at + 1);
        if (key_end == std::string_view::npos) return std::nullopt;
        f.key = bytes_.substr(at + 1, key_end - at - 1);
        f.begin = key_end + 1;
        switch (f.type) {
        case kText:
            f.end = bytes_.find('\0', f.begin);
            if (f.end == std::string_view::npos) return std::nullopt;
            f.next = f.end + 1;
            return f;
        case kNumber:
            f.end = f.next = f.begin + 4;
            if (f.end > bytes_.size()) return std::nullopt;
            return f;
        case kObject: {
            if (depth >= kDeepest) return std::nullopt;
            const auto end = EndOf(f.begin, depth + 1);
            if (!end) return std::nullopt;
            f.end = *end;
            f.next = f.end + 1;
            return f;
        }
        default: return std::nullopt;
        }
    }

    // where the closing byte is of the object whose fields start at `at`
    std::optional<size_t> EndOf(size_t at, int depth) const {
        while (at < bytes_.size()) {
            if (bytes_[at] == kEnd) return at;
            const auto f = Read(at, depth);
            if (!f) return std::nullopt;
            at = f->next;
        }
        return std::nullopt;
    }

    std::string_view Value(const Field& f) const { return bytes_.substr(f.begin, f.end - f.begin); }

private:
    std::string_view bytes_;
};

// an object's own fields, for bytes ParseShortcuts has been through
std::vector<Field> FieldsOf(const Reader& reader, size_t begin, size_t end) {
    std::vector<Field> out;
    for (size_t at = begin; at < end;) {
        const auto f = reader.Read(at, 0);
        if (!f) break;
        out.push_back(*f);
        at = f->next;
    }
    return out;
}

void PutKey(std::string& out, char type, std::string_view key) {
    out += type;
    out += key;
    out += '\0';
}
void PutText(std::string& out, std::string_view key, std::string_view value) {
    PutKey(out, kText, key);
    // a NUL would end it early
    out += value.substr(0, value.find('\0'));
    out += '\0';
}
void PutNumber(std::string& out, std::string_view key, uint32_t value) {
    PutKey(out, kNumber, key);
    for (int i = 0; i < 4; i++) out += char(value >> (8 * i) & 0xFF);
}

std::string Quoted(std::string_view path) { return '"' + std::string(path) + '"'; }

std::string_view FileName(std::string_view path, bool windows) {
    const size_t slash = path.find_last_of(windows ? "\\/" : "/");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// the list with the game at `index` having these texts, its other bytes as they were
std::string SetTexts(const ShortcutList& list, size_t index,
                     const std::vector<std::pair<std::string_view, std::string>>& set) {
    if (index >= list.shortcuts.size()) return list.bytes;
    const Shortcut& s = list.shortcuts[index];
    const Reader reader(list.bytes);
    const std::vector<Field> fields = FieldsOf(reader, s.begin, s.end);
    std::string inside;
    size_t copied = s.begin;
    std::vector<bool> done(set.size());
    for (const Field& f : fields) {
        if (f.type != kText) continue;
        for (size_t i = 0; i < set.size(); i++) {
            if (!SameKey(f.key, set[i].first)) continue;
            inside.append(list.bytes, copied, f.begin - copied);
            inside += set[i].second;
            copied = f.end;
            done[i] = true;
        }
    }
    inside.append(list.bytes, copied, s.end - copied);
    for (size_t i = 0; i < set.size(); i++) {
        if (!done[i]) PutText(inside, set[i].first, set[i].second);
    }
    return list.bytes.substr(0, s.begin) + inside + list.bytes.substr(s.end);
}

}

std::optional<ShortcutList> ParseShortcuts(std::string bytes, std::string& why) {
    why.clear();
    ShortcutList list;
    if (bytes.empty()) {
        PutKey(bytes, kObject, "shortcuts");
        bytes += kEnd;
        bytes += kEnd;
    }
    list.bytes = std::move(bytes);
    const Reader reader(list.bytes);
    const auto root = reader.Read(0, 0);
    if (!root) {
        why = "it's damaged";
        return std::nullopt;
    }
    if (root->type != kObject || !SameKey(root->key, "shortcuts")) {
        why = "it isn't a list of games";
        return std::nullopt;
    }
    // the list, then the closing byte of what it's in, and no more
    if (root->next + 1 != list.bytes.size() || list.bytes[root->next] != kEnd) {
        why = "it doesn't end where it should";
        return std::nullopt;
    }
    for (const Field& game : FieldsOf(reader, root->begin, root->end)) {
        if (game.type != kObject) {
            why = "something in it isn't a game";
            return std::nullopt;
        }
        uint32_t index = 0;
        const char* const key_end = game.key.data() + game.key.size();
        const auto number = std::from_chars(game.key.data(), key_end, index);
        if (number.ec != std::errc() || number.ptr != key_end || index == UINT32_MAX) {
            why = "a game in it has no number";
            return std::nullopt;
        }
        list.next_index = std::max(list.next_index, index + 1);
        Shortcut s{.begin = game.begin, .end = game.end};
        for (const Field& f : FieldsOf(reader, game.begin, game.end)) {
            const std::string_view value = reader.Value(f);
            if (f.type == kNumber && SameKey(f.key, "appid")) {
                uint32_t id = 0;
                for (int i = 0; i < 4; i++) id |= uint32_t(static_cast<unsigned char>(value[size_t(i)])) << (8 * i);
                s.appid = id;
            } else if (f.type == kText) {
                if (SameKey(f.key, "appname")) s.name = value;
                if (SameKey(f.key, "exe")) s.exe = value;
                if (SameKey(f.key, "icon")) s.icon = value;
            }
        }
        list.shortcuts.push_back(std::move(s));
    }
    list.insert_at = root->end;
    return list;
}

uint32_t ShortcutAppId(std::string_view exe, std::string_view name) {
    return zip::Crc32(Quoted(exe) + std::string(name)) | 0x80000000u;
}

std::string AddShortcut(const ShortcutList& list, const NewShortcut& game) {
    std::string entry;
    PutKey(entry, kObject, std::to_string(list.next_index));
    // the fields, and the names, Steam itself writes
    PutNumber(entry, "appid", ShortcutAppId(game.exe, game.name));
    PutText(entry, "AppName", game.name);
    PutText(entry, "Exe", Quoted(game.exe));
    PutText(entry, "StartDir", Quoted(game.start_dir));
    PutText(entry, "icon", game.icon);
    PutText(entry, "ShortcutPath", "");
    PutText(entry, "LaunchOptions", "");
    PutNumber(entry, "IsHidden", 0);
    PutNumber(entry, "AllowDesktopConfig", 1);
    PutNumber(entry, "AllowOverlay", 1);
    PutNumber(entry, "OpenVR", 0);
    PutNumber(entry, "Devkit", 0);
    PutText(entry, "DevkitGameID", "");
    PutNumber(entry, "DevkitOverrideAppID", 0);
    PutNumber(entry, "LastPlayTime", 0);
    PutText(entry, "FlatpakAppID", "");
    PutKey(entry, kObject, "tags");
    entry += kEnd;
    entry += kEnd;
    std::string out = list.bytes;
    out.insert(list.insert_at, entry);
    return out;
}

std::string RepointShortcut(const ShortcutList& list, size_t index, const NewShortcut& game) {
    return SetTexts(list, index, {{"Exe", Quoted(game.exe)}, {"StartDir", Quoted(game.start_dir)}, {"icon", game.icon}});
}

std::string SetShortcutIcon(const ShortcutList& list, size_t index, std::string_view icon) {
    return SetTexts(list, index, {{"icon", std::string(icon)}});
}

std::string ShortcutPath(std::string_view exe) {
    if (!exe.starts_with('"')) return std::string(exe);
    exe.remove_prefix(1);
    return std::string(exe.substr(0, exe.find('"')));
}

bool SamePath(std::string_view a, std::string_view b, bool windows) {
    if (!windows) return a == b;
    const auto plain = [](char c) { return c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return plain(x) == plain(y); });
}

std::optional<size_t> FindShortcut(const ShortcutList& list, std::string_view exe, bool windows) {
    for (size_t i = 0; i < list.shortcuts.size(); i++) {
        if (SamePath(ShortcutPath(list.shortcuts[i].exe), exe, windows)) return i;
    }
    return std::nullopt;
}

std::optional<size_t> FindMovedShortcut(const ShortcutList& list, std::string_view file_name, bool windows,
                                        const std::function<bool(const std::string&)>& exists) {
    for (size_t i = 0; i < list.shortcuts.size(); i++) {
        const std::string path = ShortcutPath(list.shortcuts[i].exe);
        if (SamePath(FileName(path, windows), file_name, windows) && !exists(path)) return i;
    }
    return std::nullopt;
}

}
