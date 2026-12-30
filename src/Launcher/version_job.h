#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "src/Content/version_install.h"

// Adding a game version while the launcher goes on drawing: the download, when
// there is one, then the files checked and put in place, on a thread of its own.

namespace band3::launcher {

class VersionJob {
public:
    enum class Stage { kDownloading, kAdding };
    // gets a zip to `zip`: "" or why not (update::DownloadTu5)
    using Downloader = std::function<std::string(const std::filesystem::path& zip,
                                                 const std::function<bool(int64_t done, int64_t total)>& progress,
                                                 const std::atomic<bool>* cancel)>;

    // adds what was found in files the player has
    static std::unique_ptr<VersionJob> Add(content::VersionCandidate candidate, std::filesystem::path versions_folder,
                                           std::string date);
    // downloads a zip and adds what's in it: the first of `downloads` that can
    // be had and used
    static std::unique_ptr<VersionJob> DownloadAndAdd(std::vector<Downloader> downloads,
                                                      std::filesystem::path versions_folder, std::string date,
                                                      content::UpdateBase base = {});
    // stops it, and waits for it to have cleared up
    ~VersionJob();

    void Cancel() { cancel_ = true; }
    bool Cancelled() const { return cancel_; }
    bool Done() const { return done_; }
    // once it's done: "" when the version is added; otherwise why not, a sentence
    const std::string& Error() const { return error_; }
    // once it's done: why each download before the last one tried wasn't used
    const std::vector<std::string>& PassedOver() const { return passed_over_; }
    // once it's done: which version it was
    content::GameVersion Version() const { return version_; }

    Stage At() const { return stage_; }
    // bytes, of the stage it's at; a total of 0 until it's known
    int64_t Bytes() const { return bytes_; }
    int64_t Total() const { return total_; }

private:
    VersionJob() = default;
    void Start(std::function<std::string()> work);
    std::string AddFiles(const content::VersionCandidate& candidate);

    std::filesystem::path folder_;
    std::string date_;
    std::atomic<bool> cancel_{false}, done_{false};
    std::atomic<Stage> stage_{Stage::kAdding};
    std::atomic<int64_t> bytes_{0}, total_{0};
    content::GameVersion version_ = content::GameVersion::kTu5;
    std::string error_;
    std::vector<std::string> passed_over_;
    std::thread thread_;
};

}
