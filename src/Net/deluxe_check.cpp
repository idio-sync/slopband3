#include "deluxe_check.h"

#include <rex/logging/logger.h>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include "web_client.h"

namespace band3::update {

namespace {

constexpr std::string_view kApi = "https://api.github.com/repos/hmxmilohax/rock-band-3-deluxe";
// both replies are some 10 to 20 KiB
constexpr size_t kMaxReply = 1024 * 1024;

// the threads are detached, so this is never destroyed (they may outlive main)
struct Shared {
    std::mutex mutex;
    // by commit: those asked about, and what came of it
    std::map<std::string, std::optional<DeluxeNews>, std::less<>> asked;
};

Shared& Get() {
    static Shared* shared = new Shared;
    return *shared;
}

std::string Why(const web::Reply& reply) {
    return reply.status == 0 ? reply.error : "HTTP " + std::to_string(reply.status);
}

void Check(std::string own) {
    const web::Reply runs = web::Get(std::string(kApi) + LatestDeluxePath(), kMaxReply);
    const auto latest = runs.status == 200 && !runs.cut ? ParseLatestDeluxe(runs.body) : std::nullopt;
    if (!latest) {
        REXLOG_WARN("Deluxe check: GitHub didn't say what the latest Deluxe is ({})", Why(runs));
        return;
    }
    const web::Reply compare = web::Get(std::string(kApi) + CompareDeluxePath(own, *latest), kMaxReply);
    const DeluxeAnswer answer = compare.cut ? DeluxeAnswer{} : ParseDeluxeCompare(compare.status, compare.body);
    if (!answer.known) {
        REXLOG_WARN("Deluxe check: GitHub didn't say how {} compares with the latest Deluxe ({})", own, Why(compare));
        return;
    }
    if (!answer.news) {
        REXLOG_INFO("Deluxe check: no newer Deluxe than {}{}", own,
                    compare.status == 404 ? ", which isn't one of its repository's" : "");
        return;
    }
    REXLOG_INFO("Deluxe check: r{} ({}) is out, {} changes after r{} ({})", answer.news->revision, answer.news->date,
                answer.news->changes, answer.news->own_revision, answer.news->own_date);
    std::lock_guard lock(Get().mutex);
    Get().asked[own] = answer.news;
}

}

std::optional<DeluxeNews> NewerDeluxe(std::string_view commit) {
    if (commit.empty()) return std::nullopt;
    {
        std::lock_guard lock(Get().mutex);
        const auto it = Get().asked.find(commit);
        if (it != Get().asked.end()) return it->second;
        Get().asked.emplace(commit, std::nullopt);
    }
    std::thread(Check, std::string(commit)).detach();
    return std::nullopt;
}

}
