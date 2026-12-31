#include "game_writes.h"

#include <system_error>

#include <rex/filesystem/file_system.h>
#include <rex/logging/logger.h>
#include <rex/platform/file.h>
#include <rex/string/text.h>

#include "src/Content/content_import.h"
#include "src/Content/game_version.h"
#include "src/Content/game_overlay_paths.h"
#include "src/config.h"
#include "src/app_folder.h"

namespace band3 {

namespace {

// set once, before the game starts, and read from then on
GameOverlay g_overlay;
bool g_active = false;

// game:\ before the mount: the game data alone, as the SDK mounts it
content::GameLayers DataAlone() {
    return content::GameLayers{{}, {GameDataRoot()}, {}, content::GameDataFiles(GameDataRoot())};
}

bool MountFolder(rex::filesystem::IFileSystem& fs, const std::string& device,
                 const std::filesystem::path& folder, bool writable) {
    rex::filesystem::MountEntry entry;
    entry.path = device;
    entry.type = rex::filesystem::ProviderType::kHostDirectory;
    entry.source = folder;
    if (writable) entry.flags = rex::filesystem::MountFlags::kWritable;
    if (auto mounted = fs.Mount(entry); !mounted) {
        REXLOG_ERROR("game:\\ can't mount {} ({})", rex::string::PathToUTF8(folder),
                     mounted.error().GetDescription());
        return false;
    }
    return true;
}

}  // namespace

std::filesystem::path GameWritesFolder(const std::filesystem::path& user_data_root) {
    return user_data_root / "game";
}

std::filesystem::path GameVersionsFolder(const std::filesystem::path& user_data_root) {
    return user_data_root / "game_versions";
}

std::filesystem::path GameImportsFolder() {
    return band3::AppFolder() / "assets" / "imports";
}

std::vector<std::filesystem::path> GameImportLayers(const std::filesystem::path& user_data_root) {
    std::vector<std::filesystem::path> layers = content_import::ImportedGameLayers(user_data_root);
    std::error_code ec;
    const auto legacy = GameImportsFolder();
    if (!legacy.empty() && std::filesystem::is_directory(legacy, ec)) layers.push_back(legacy);
    return layers;
}

const GameOverlay* ActiveGameOverlay() { return g_active ? &g_overlay : nullptr; }

bool MountGameWrites(rex::filesystem::IFileSystem& fs, const std::filesystem::path& game_data_root,
                     const std::filesystem::path& writes_folder,
                     const std::vector<std::filesystem::path>& import_layers) {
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
    if (!MountFolder(fs, kWritesDevice, writes, true)) {
        REXLOG_ERROR("game:\\ stays read-only");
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
    for (const auto& layer : import_layers) {
        if (layer.empty()) continue;
        const auto folder = std::filesystem::absolute(layer, ec);
        if (!std::filesystem::is_directory(folder, ec)) continue;
        const std::string layer_device =
            kImportDevicePrefix + std::to_string(g_overlay.imports.size());
        if (!MountFolder(fs, layer_device, folder, false)) continue;
        g_overlay.imports.push_back(folder);
        g_overlay.import_devices.push_back(layer_device);
        REXLOG_INFO("game:\\ also reads {}", rex::string::PathToUTF8(folder));
    }
    g_overlay.layers.writes = writes;
    g_overlay.layers.read_only = g_overlay.imports;
    g_overlay.layers.read_only.push_back(data);
    g_overlay.layers.hidden = content::HiddenIn(data, g_overlay.imports);
    g_overlay.layers.data = content::GameDataFiles(data);
    g_active = true;
    REXLOG_INFO("game:\\ ({}) writes go to {}", g_overlay.game_device, rex::string::PathToUTF8(writes));
    return true;
}

bool GameFileExists(std::string_view path) {
    const GameOverlay* overlay = ActiveGameOverlay();
    return content::GameFileExistsIn(overlay ? overlay->layers : DataAlone(), path);
}

std::vector<std::string> GameFolderFiles(std::string_view path) {
    const GameOverlay* overlay = ActiveGameOverlay();
    return content::GameFolderFilesIn(overlay ? overlay->layers : DataAlone(), path);
}

std::vector<std::string> GameFolderDirs(std::string_view path) {
    const GameOverlay* overlay = ActiveGameOverlay();
    return content::GameFolderDirsIn(overlay ? overlay->layers : DataAlone(), path);
}

std::optional<std::vector<uint8_t>> ReadGameFile(std::string_view path) {
    const GameOverlay* overlay = ActiveGameOverlay();
    return content::ReadGameFileIn(overlay ? overlay->layers : DataAlone(), path);
}

}  // namespace band3
