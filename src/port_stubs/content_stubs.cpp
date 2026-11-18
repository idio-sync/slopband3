// rexglue 0.11 port stub, removed by milestone F (content and online on v0.11):
// what the rest of band3 calls in game_writes.cpp and Content/content_hooks.cpp,
// which BAND3_PORT_STUBS leaves out (see README.md).

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "src/Content/content_hooks.h"
#include "src/config.h"
#include "src/game_writes.h"

namespace band3 {

// as game_writes.cpp has it: where the game's writes to game:\ go
std::filesystem::path GameWritesFolder(const std::filesystem::path& user_data_root) {
    return user_data_root / "game";
}

namespace {
// path relative to game:\ with either separator, under the game data
std::filesystem::path InGameData(std::string_view path) {
    std::string relative(path);
    std::replace(relative.begin(), relative.end(), '\\', '/');
    return GameDataRoot() / std::filesystem::path(relative);
}
}  // namespace

// without the overlay, game:\ is the game data alone, as the SDK mounts it
bool GameFileExists(std::string_view path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(InGameData(path), ec);
}

std::vector<std::string> GameFolderFiles(std::string_view path) {
    std::vector<std::string> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(InGameData(path), ec)) {
        if (entry.is_regular_file(ec)) files.push_back(entry.path().filename().string());
    }
    return files;
}

namespace content {

// band3's content hooks are left out, so there are no SDK exports to hand on to
bool ResolveSdkContentExports() {
    return true;
}

}  // namespace content
}  // namespace band3
