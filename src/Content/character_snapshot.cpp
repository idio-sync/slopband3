// The characters' snapshot file (character_list.h), apart from the list so the
// tests don't need the user data root.

#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>

#include <filesystem>
#include <fstream>
#include <sstream>

#include "character_list.h"
#include "src/config.h"

namespace band3::content {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kFile = "band3_characters.json";

fs::path FilePath() {
    const fs::path root = UserDataRoot();
    return root.empty() ? fs::path() : root / kFile;
}

}

std::vector<ListedCharacter> LastCharacters() {
    std::ifstream in(FilePath(), std::ios::binary);
    if (!in) return {};
    std::stringstream text;
    text << in.rdbuf();
    return ParseCharacterList(text.str());
}

void KeepCharacters(const std::vector<ListedCharacter>& characters) {
    const fs::path path = FilePath();
    if (path.empty()) return;
    fs::path temp = path;
    temp += ".partial";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << FormatCharacterList(characters);
        if (!out) {
            REXLOG_WARN("Characters: couldn't write {}", rex::string::PathToUTF8(temp));
            return;
        }
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    if (ec) REXLOG_WARN("Characters: couldn't write {}: {}", rex::string::PathToUTF8(path), ec.message());
}

}
