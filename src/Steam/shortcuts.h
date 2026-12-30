#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Steam's list of the games a player added that aren't Steam's,
// userdata/<account>/config/shortcuts.vdf, in Valve's binary key-values: a
// byte for the type (0 an object, 1 text ended by a NUL, 2 a 32-bit number, 8
// the object's end), the key ended by a NUL, then the value. The list is an
// object "shortcuts" of objects "0", "1", ...
//
// The other games in it are never rewritten: a change is spliced into the
// file's own bytes, and a file with anything unexpected in it isn't changed at
// all. Pure.

namespace band3::steam {

// a game in the list
struct Shortcut {
    std::optional<uint32_t> appid{};
    std::string name{};
    std::string exe{};  // as stored: in quotes, usually
    std::string icon{};
    // the entry's fields, from after its key to its closing byte
    size_t begin = 0, end = 0;
};

struct ShortcutList {
    std::string bytes;
    std::vector<Shortcut> shortcuts;
    // where another entry goes, and its number
    size_t insert_at = 0;
    uint32_t next_index = 0;
};

// The file's bytes read (nothing in it, or no file, is an empty list); nullopt
// when any of it isn't as Steam writes it, with `why`.
std::optional<ShortcutList> ParseShortcuts(std::string bytes, std::string& why);

struct NewShortcut {
    std::string name{};
    std::string exe{};        // the path, without quotes
    std::string start_dir{};  // the same
    std::string icon{};
};

// The id Steam gives a game added in its own window, which its artwork's file
// names start with: from the quoted executable and the name.
uint32_t ShortcutAppId(std::string_view exe, std::string_view name);

// the file with a game more
std::string AddShortcut(const ShortcutList& list, const NewShortcut& game);
// the file with the game at `index` started from elsewhere: its executable, the
// folder it starts in and its icon change, nothing else
std::string RepointShortcut(const ShortcutList& list, size_t index, const NewShortcut& game);
// the file with that game's icon changed, nothing else
std::string SetShortcutIcon(const ShortcutList& list, size_t index, std::string_view icon);

// the executable of a stored `exe`: without its quotes, and what follows them
std::string ShortcutPath(std::string_view exe);
// whether two paths name the same file, by their text: on Windows in any case,
// with either slash
bool SamePath(std::string_view a, std::string_view b, bool windows);

// The game in the list that starts `exe`. By its executable alone: a player may
// have another "Rock Band 3", an emulator's.
std::optional<size_t> FindShortcut(const ShortcutList& list, std::string_view exe, bool windows);
// the one that starts a file named `file_name` ("band3.exe") which is gone:
// band3's, from before its folder moved
std::optional<size_t> FindMovedShortcut(const ShortcutList& list, std::string_view file_name, bool windows,
                                        const std::function<bool(const std::string&)>& exists);

}
