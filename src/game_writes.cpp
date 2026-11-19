#include "game_writes.h"

#include <system_error>

#include <rex/filesystem/file_system.h>
#include <rex/logging/logger.h>
#include <rex/string/text.h>

#include "src/Content/game_overlay_paths.h"
#include "src/config.h"

namespace band3 {

namespace {

// set once, before the game starts, and read from then on
GameOverlay g_overlay;
bool g_active = false;

}  // namespace

std::filesystem::path GameWritesFolder(const std::filesystem::path& user_data_root) {
    return user_data_root / "game";
}

const GameOverlay* ActiveGameOverlay() { return g_active ? &g_overlay : nullptr; }

bool MountGameWrites(rex::filesystem::IFileSystem& fs, const std::filesystem::path& game_data_root,
                     const std::filesystem::path& writes_folder) {
    std::error_code ec;
    const auto data = std::filesystem::absolute(game_data_root, ec);
    const auto writes = std::filesystem::absolute(writes_folder, ec);
    std::filesystem::create_directories(writes, ec);
    if (!std::filesystem::is_directory(writes, ec)) {
        REXLOG_ERROR("game:\\ stays read-only: can't create {}", rex::string::PathToUTF8(writes));
        return false;
    }
    const auto device = fs.FindLink("game:");
    if (!device || device->empty()) {
        REXLOG_ERROR("game:\\ stays read-only: the SDK has no game: link");
        return false;
    }
    rex::filesystem::MountEntry entry;
    entry.path = kWritesDevice;
    entry.type = rex::filesystem::ProviderType::kHostDirectory;
    entry.source = writes;
    entry.flags = rex::filesystem::MountFlags::kWritable;
    if (auto mounted = fs.Mount(entry); !mounted) {
        REXLOG_ERROR("game:\\ stays read-only: can't mount {} ({})", rex::string::PathToUTF8(writes),
                     mounted.error().GetDescription());
        return false;
    }
    g_overlay.fs = &fs;
    g_overlay.game_device = *device;
    // game: may link to a path inside the device; the game data is what it names
    while (!g_overlay.game_device.empty() &&
           (g_overlay.game_device.back() == '\\' || g_overlay.game_device.back() == '/')) {
        g_overlay.game_device.pop_back();
    }
    g_overlay.data = data;
    g_overlay.writes = writes;
    g_active = true;
    REXLOG_INFO("game:\\ ({}) writes go to {}", g_overlay.game_device, rex::string::PathToUTF8(writes));
    return true;
}

bool GameFileExists(std::string_view path) {
    if (const GameOverlay* overlay = ActiveGameOverlay()) {
        return content::GameFileExistsIn(overlay->writes, overlay->data, path);
    }
    return content::GameFileExistsIn({}, GameDataRoot(), path);
}

std::vector<std::string> GameFolderFiles(std::string_view path) {
    if (const GameOverlay* overlay = ActiveGameOverlay()) {
        return content::GameFolderFilesIn(overlay->writes, overlay->data, path);
    }
    return content::GameFolderFilesIn({}, GameDataRoot(), path);
}

std::vector<std::string> GameFolderDirs(std::string_view path) {
    if (const GameOverlay* overlay = ActiveGameOverlay()) {
        return content::GameFolderDirsIn(overlay->writes, overlay->data, path);
    }
    return content::GameFolderDirsIn({}, GameDataRoot(), path);
}

std::optional<std::vector<uint8_t>> ReadGameFile(std::string_view path) {
    if (const GameOverlay* overlay = ActiveGameOverlay()) {
        return content::ReadGameFileIn(overlay->writes, overlay->data, path);
    }
    return content::ReadGameFileIn({}, GameDataRoot(), path);
}

}  // namespace band3
