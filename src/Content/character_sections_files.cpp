// The character sections' files (character_sections.h), apart from the rest
// so the tests don't need the user data root.

#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>

#include <filesystem>
#include <fstream>
#include <sstream>

#include "character_sections.h"
#include "src/config.h"

namespace band3::content {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kRulesFile = "band3_character_sections.json";
constexpr std::string_view kRecentFile = "band3_recent_characters.json";

fs::path FilePath(std::string_view name) {
    const fs::path root = UserDataRoot();
    return root.empty() ? fs::path() : root / name;
}

std::optional<std::string> ReadFile(const fs::path& path) {
    if (path.empty()) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace

SectionRules LoadSectionRules() {
    const fs::path path = FilePath(kRulesFile);
    const std::optional<std::string> text = ReadFile(path);
    if (!text) return DefaultSectionRules();
    if (std::optional<SectionRules> rules = ParseSectionRules(*text)) return std::move(*rules);
    REXLOG_WARN("Character sections: {} can't be read (it needs \"version\": 1), so the default sections show",
                rex::string::PathToUTF8(path));
    return DefaultSectionRules();
}

RecentCharacters LoadRecentCharacters() {
    const std::optional<std::string> text = ReadFile(FilePath(kRecentFile));
    return text ? ParseRecentCharacters(*text) : RecentCharacters{};
}

void KeepRecentCharacters(const RecentCharacters& recent) {
    const fs::path path = FilePath(kRecentFile);
    if (path.empty()) return;
    fs::path temp = path;
    temp += ".partial";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << FormatRecentCharacters(recent);
        if (!out) {
            REXLOG_WARN("Character sections: couldn't write {}", rex::string::PathToUTF8(temp));
            return;
        }
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    if (ec) REXLOG_WARN("Character sections: couldn't write {}: {}", rex::string::PathToUTF8(path), ec.message());
}

}
