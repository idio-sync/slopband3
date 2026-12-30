#include "save_import_flow.h"
#include <cstdio>
#include <memory>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>

namespace band3::launcher::ui {

namespace si = band3::save_import;

namespace {

std::string Megabytes(uint64_t bytes) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f MB", double(bytes) / (1024.0 * 1024.0));
    return buf;
}

}  // namespace

void SaveImportFlow::Refresh() {
    const std::filesystem::path folder = host_.user_data_root ? host_.user_data_root() : std::filesystem::path();
    if (loaded_ && folder == folder_) return;
    folder_ = folder;
    Reload();
}

void SaveImportFlow::Reload() {
    loaded_ = true;
    pending_ = folder_.empty() ? std::nullopt : si::FindPending(folder_);
    problem_ = folder_.empty() ? std::string() : si::LastProblem(folder_);
    backups_ = folder_.empty() ? std::vector<si::Backup>() : si::Backups(folder_);
}

std::string SaveImportFlow::ImportValue() const {
    if (pending_ && !problem_.empty()) return "Didn't apply";
    if (pending_) return "At the next start";
    return "Pick a file";
}

std::string SaveImportFlow::RestoreValue() const {
    return backups_.size() == 1 ? "1 backup" : std::to_string(backups_.size()) + " backups";
}

std::vector<profiles::Profile> SaveImportFlow::Profiles() const {
    std::vector<profiles::Profile> out = host_.profiles ? host_.profiles().profiles : std::vector<profiles::Profile>();
    if (out.empty()) out.push_back(profiles::Profile{profiles::kSdkXuid, "your profile"});
    return out;
}

std::string SaveImportFlow::ProfileName(const si::Backup& backup) const {
    if (!backup.xuid) return "";
    const profiles::Store store = host_.profiles ? host_.profiles() : profiles::Store();
    const profiles::Profile* p = profiles::Find(store, backup.xuid);
    if (!p) return store.profiles.empty() ? "" : "a deleted profile";
    return store.profiles.size() > 1 ? p->name : "";
}

void SaveImportFlow::AddProfileOptions(Box& box, const std::string& verb, uint64_t selected) const {
    const std::vector<profiles::Profile> list = Profiles();
    if (list.size() == 1) {
        box.options = {verb, "Cancel"};
    } else {
        box.lines.push_back("Which profile's save does it replace?");
        for (size_t i = 0; i < list.size(); i++) {
            box.options.push_back("Into " + list[i].name);
            if (list[i].xuid == selected) box.selected = int(i);
        }
        box.options.push_back("Cancel");
    }
    box.cancel = int(box.options.size()) - 1;
}

std::string SaveImportFlow::ImportAbout() const {
    std::string about =
        "Imports your Xbox 360 Rock Band 3 save. Copy it to USB on the 360, extract it with "
        "Horizon, Velocity, or FATXplorer, then pick the band3 package or save.dat. Replaces your "
        "save on next start (current save is backed up first).";
    if (pending_) {
        about += "\n\nPending: " + pending_->source;
        if (pending_->xuid && host_.profiles) {
            const profiles::Store store = host_.profiles();
            if (const profiles::Profile* p = profiles::Find(store, pending_->xuid)) about += " (for " + p->name + ")";
        }
        about += ".";
    }
    if (pending_ && !problem_.empty()) about += " Last start couldn't apply it: " + problem_;
    return about;
}

std::string SaveImportFlow::RestoreAbout() const {
    return "Your saves are backed up each time the game starts, the last " +
           std::to_string(si::kAutomaticKept) + " of each profile kept, and before an import, in " +
           rex::string::PathToUTF8(folder_ / "save_backups") +
           ". Pick one to restore on next start; your current save is backed up first.";
}

void SaveImportFlow::Import() {
    Refresh();
    if (!pending_) {
        if (host_.pick_file) host_.pick_file();
        return;
    }
    Box box;
    if (problem_.empty()) {
        box.title = "An import is waiting";
        box.lines = {pending_->source + " replaces your save at the next start."};
    } else {
        box.title = "The import didn't apply";
        box.lines = {problem_, "It's still waiting: band3 tries again at the next start."};
    }
    box.options = {"Pick another file", "Cancel the import", "Back"};
    box.cancel = 2;
    box.chosen = [this](int choice) {
        if (choice == 0 && host_.pick_file) host_.pick_file();
        if (choice == 1) {
            si::CancelPending(folder_);
            REXLOG_INFO("Save import: cancelled");
            Reload();
            if (host_.note) host_.note("Import cancelled: your save stays as it is", true);
        }
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void SaveImportFlow::Picked(const std::filesystem::path& file) {
    Refresh();
    const si::Inspection inspection = si::Inspect(file);
    if (!inspection.ok) {
        REXLOG_INFO("Save import: {} can't be imported: {}", rex::string::PathToUTF8(file), inspection.problem);
        if (host_.show_box) {
            host_.show_box(Box{.title = "Can't import this",
                               .lines = {inspection.problem},
                               .options = {"OK"},
                               .cancel = 0});
        }
        return;
    }
    Confirm(inspection, file);
}

void SaveImportFlow::Confirm(const si::Inspection& inspection, const std::filesystem::path& file) {
    const std::string name = rex::string::PathToUTF8(file.filename());
    const std::string what = inspection.package
                                 ? "A Rock Band 3 save from the package " + name + ", " +
                                       Megabytes(inspection.save.size()) + "."
                                 : "A Rock Band 3 save.dat, " + Megabytes(inspection.save.size()) + ".";
    const std::string source = inspection.package ? name + " (360 package)" : name;
    // the box's choice runs later, and a std::function copies what it holds
    auto save = std::make_shared<std::vector<uint8_t>>(inspection.save);
    Box box{.title = "Import Xbox 360 save",
            .lines = {what, "It replaces a save the next time the game starts. The save it replaces "
                            "is backed up first."}};
    if (pending_) box.lines.push_back("It takes the place of the import already waiting.");
    AddProfileOptions(box, "Import", profiles::kSdkXuid);
    const std::vector<profiles::Profile> list = Profiles();
    box.chosen = [this, save, source, list](int choice) {
        if (choice < 0 || size_t(choice) >= list.size()) return;
        StageAndTell(si::Stage(folder_, *save, source, list[size_t(choice)].xuid),
                     source + " for " + list[size_t(choice)].name);
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void SaveImportFlow::Restore() {
    Refresh();
    if (backups_.empty()) return;
    Box box{.title = "Restore a backup"};
    for (const si::Backup& b : backups_) {
        si::BackupText text = si::Describe(b, ProfileName(b));
        box.options.push_back(std::move(text.label));
        box.details.push_back(text.detail + ", " + Megabytes(b.size));
    }
    box.options.push_back("Back");
    box.details.push_back("");
    box.cancel = int(box.options.size()) - 1;
    box.chosen = [this](int choice) {
        if (choice < 0 || size_t(choice) >= backups_.size()) return;
        ConfirmRestore(backups_[size_t(choice)]);
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void SaveImportFlow::ConfirmRestore(const si::Backup& backup) {
    const si::BackupText text = si::Describe(backup, ProfileName(backup));
    Box box{.title = "Restore this save?",
            .lines = {text.label + ". " + text.detail + ".",
                      "It replaces a save the next time the game starts. The save it replaces is "
                      "backed up first."}};
    if (pending_) box.lines.push_back("It takes the place of the import waiting.");
    AddProfileOptions(box, "Restore", backup.xuid ? backup.xuid : profiles::kSdkXuid);
    const std::vector<profiles::Profile> list = Profiles();
    box.chosen = [this, backup, list](int choice) {
        if (choice < 0 || size_t(choice) >= list.size()) return;
        StageAndTell(si::StageRestore(folder_, backup, list[size_t(choice)].xuid),
                     "the backup from " + backup.stamp + " for " + list[size_t(choice)].name);
    };
    if (host_.show_box) host_.show_box(std::move(box));
}

void SaveImportFlow::StageAndTell(std::string error, const std::string& what) {
    Reload();
    if (!error.empty()) {
        REXLOG_WARN("Save import: couldn't stage {}: {}", what, error);
        if (host_.show_box) {
            host_.show_box(Box{.title = "Couldn't import it", .lines = {error}, .options = {"OK"}, .cancel = 0});
        }
        return;
    }
    REXLOG_INFO("Save import: staged {} for the next start", what);
    if (!host_.show_box) return;
    if (!host_.restart) {
        host_.show_box(Box{.title = "Ready",
                           .lines = {"It's put in place of your save when you press Play."},
                           .options = {"OK"},
                           .cancel = 0});
        return;
    }
    host_.show_box(Box{.title = "Restart to load it",
                       .lines = {"Rock Band 3 has your current save loaded, so this applies when band3 "
                                 "starts again."},
                       .options = {"Restart band3 now", "Later, at the next start"},
                       .cancel = 1,
                       .chosen =
                           [this](int choice) {
                               if (choice == 0 && host_.restart) host_.restart();
                           }});
}

}
