#include "version_job.h"

#include <cctype>
#include <system_error>
#include <utility>

namespace band3::launcher {

namespace fs = std::filesystem;

namespace {

// a reason ("the download was cancelled") as a sentence
std::string Sentence(std::string why) {
    if (why.empty()) return why;
    why[0] = char(std::toupper(static_cast<unsigned char>(why[0])));
    if (why.back() != '.') why += '.';
    return why;
}

}  // namespace

void VersionJob::Start(std::function<std::string()> work) {
    thread_ = std::thread([this, work = std::move(work)] {
        error_ = Sentence(work());
        done_ = true;
    });
}

std::string VersionJob::AddFiles(const content::VersionCandidate& candidate) {
    version_ = candidate.version;
    bytes_ = 0;
    total_ = int64_t(candidate.size);
    stage_ = Stage::kAdding;
    return content::InstallVersion(candidate, folder_, date_, [this](uint64_t done, uint64_t total) {
        bytes_ = int64_t(done);
        total_ = int64_t(total);
        return !cancel_;
    });
}

std::unique_ptr<VersionJob> VersionJob::Add(content::VersionCandidate candidate, fs::path versions_folder,
                                            std::string date) {
    std::unique_ptr<VersionJob> job(new VersionJob());
    job->folder_ = std::move(versions_folder);
    job->date_ = std::move(date);
    job->Start([job = job.get(), candidate = std::move(candidate)] {
        return candidate.error.empty() ? job->AddFiles(candidate) : candidate.error;
    });
    return job;
}

std::unique_ptr<VersionJob> VersionJob::DownloadAndAdd(std::vector<Downloader> downloads, fs::path versions_folder,
                                                       std::string date, content::UpdateBase base) {
    std::unique_ptr<VersionJob> job(new VersionJob());
    job->folder_ = std::move(versions_folder);
    job->date_ = std::move(date);
    job->stage_ = Stage::kDownloading;
    job->Start([job = job.get(), downloads = std::move(downloads), base = std::move(base)]() -> std::string {
        std::error_code ec;
        fs::create_directories(job->folder_, ec);
        const fs::path zip = job->folder_ / content::kDownloadedZip;
        std::string error;
        for (const Downloader& download : downloads) {
            if (!error.empty()) job->passed_over_.push_back(Sentence(error));
            job->bytes_ = job->total_ = 0;
            error = download(
                zip,
                [job](int64_t done, int64_t total) {
                    job->bytes_ = done;
                    job->total_ = total;
                    return !job->cancel_;
                },
                &job->cancel_);
            if (error.empty()) {
                const content::VersionCandidate candidate = content::InspectVersion(zip, base);
                error = candidate.error;
                if (error.empty()) {
                    // what stops this one (a full drive) would stop the next
                    error = job->AddFiles(candidate);
                    break;
                }
            }
            if (job->cancel_) break;
        }
        fs::remove(zip, ec);
        return error;
    });
    return job;
}

VersionJob::~VersionJob() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

}
