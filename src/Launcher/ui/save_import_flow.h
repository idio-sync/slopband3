#pragma once
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "box.h"
#include "src/Content/profiles.h"
#include "src/Content/save_import.h"

// The settings' Import Xbox 360 save and Restore a backup rows
// (src/Content/save_import.h): what they show, and the boxes A opens on them.
// An import or restore is staged, and applies at the next start; in game the
// last box offers to restart band3 for it.

namespace band3::launcher::ui {

struct SaveImportHost {
    // the user data folder the game would start with now (runs with, in game)
    std::function<std::filesystem::path()> user_data_root;
    std::function<void(Box)> show_box;
    // a line on the screen's strip; good or bad
    std::function<void(std::string, bool good)> note;
    // opens the system's file dialog; its answer comes back through Picked
    std::function<void()> pick_file;
    // in game: restarts band3 now (none in the launcher, where Play applies it)
    std::function<void()> restart;
    // the profiles an import or restore can go to (src/Content/profiles.h)
    std::function<profiles::Store()> profiles;
};

class SaveImportFlow {
public:
    explicit SaveImportFlow(SaveImportHost host) : host_(std::move(host)) {}

    // reads the folder's state again when the folder changed (each frame)
    void Refresh();
    bool HasBackups() const { return !backups_.empty(); }

    std::string ImportValue() const;
    std::string RestoreValue() const;
    std::string ImportAbout() const;
    std::string RestoreAbout() const;

    // A on each row
    void Import();
    void Restore();
    // the file dialog's answer
    void Picked(const std::filesystem::path& file);

private:
    void Reload();
    void Confirm(const save_import::Inspection& inspection, const std::filesystem::path& file);
    void ConfirmRestore(const save_import::Backup& backup);
    // stages save, then says when it applies
    void StageAndTell(std::string error, const std::string& what);
    // the profiles to choose from; one (the SDK's) when there's no list
    std::vector<profiles::Profile> Profiles() const;
    // whose save a backup is, for the list; "" when there's one profile, or
    // the backup doesn't say
    std::string ProfileName(const save_import::Backup& backup) const;
    // "Import" (one profile) or "Into <name>" for each, then Cancel, the
    // profile `selected` picked first
    void AddProfileOptions(Box& box, const std::string& verb, uint64_t selected) const;

    SaveImportHost host_;
    std::filesystem::path folder_;
    bool loaded_ = false;
    std::optional<save_import::Pending> pending_;
    std::string problem_;
    std::vector<save_import::Backup> backups_;
};

}
