#include "update_check.h"

#include <SDL3/SDL_misc.h>
#include <rex/logging/logger.h>
#include <mutex>
#include <string>
#include <thread>
#include "src/build_tag.h"
#include "web_client.h"

// CMakeLists.txt sets both for a nightly's build, and neither otherwise
#ifndef BAND3_UPDATE_BUILD
#define BAND3_UPDATE_BUILD ""
#endif
#ifndef BAND3_UPDATE_REPO
#define BAND3_UPDATE_REPO ""
#endif

namespace band3::update {

namespace {

constexpr std::string_view kBuild = BAND3_UPDATE_BUILD;
constexpr std::string_view kRepo = BAND3_UPDATE_REPO;
// GitHub's reply for a release, its assets listed, is a few KiB
constexpr size_t kMaxReply = 1024 * 1024;

// the thread is detached, so this is never destroyed (it may outlive main)
struct Shared {
    std::mutex mutex;
    bool started = false;
    std::optional<Release> newer;
};

Shared& Get() {
    static Shared* shared = new Shared;
    return *shared;
}

void Check(std::string own) {
    const std::string api = "https://api.github.com/repos/" + std::string(kRepo);
    const web::Reply reply = web::Get(api + "/releases/latest", kMaxReply);
    if (reply.status != 200 || reply.cut) {
        REXLOG_WARN("Update check: GitHub didn't say what the latest nightly is ({})",
                    reply.status == 0 ? reply.error : "HTTP " + std::to_string(reply.status));
        return;
    }
    auto release = ParseLatest(reply.body, kBuild);
    if (!release) {
        REXLOG_INFO("Update check: the latest release isn't a nightly with a {} zip", kBuild);
        return;
    }
    if (!IsOther(own, release->commit)) {
        REXLOG_INFO("Update check: this is the latest nightly ({})", release->tag);
        return;
    }
    // another commit isn't a newer one: this build may be past it, or not on GitHub
    const web::Reply compare = web::Get(api + ComparePath(own, release->commit), kMaxReply);
    switch (compare.cut ? Order::kUnknown : ParseCompare(compare.status, compare.body)) {
    case Order::kNewer: release->confirmed = true; break;
    case Order::kNotNewer:
        REXLOG_INFO("Update check: the latest nightly, {}, isn't newer than this build", release->tag);
        return;
    case Order::kUnknown:
        // the notice is still worth it: only opening the page goes by it
        REXLOG_WARN("Update check: GitHub didn't say whether {} is newer than this build ({}); "
                    "offering it anyway",
                    release->tag, compare.status == 0 ? compare.error : "HTTP " + std::to_string(compare.status));
        break;
    }
    REXLOG_INFO("Update check: a newer nightly is out, {} ({})", release->tag, release->page);
    std::lock_guard lock(Get().mutex);
    Get().newer = *release;
}

}

bool Checks() { return !kBuild.empty() && !kRepo.empty() && CommitOfBuildTag(BuildTag()); }

void Start() {
    if (!Checks()) return;
    {
        std::lock_guard lock(Get().mutex);
        if (Get().started) return;
        Get().started = true;
    }
    std::thread(Check, *CommitOfBuildTag(BuildTag())).detach();
}

std::optional<Release> Newer() {
    std::lock_guard lock(Get().mutex);
    return Get().newer;
}

void OpenPage() {
    const auto release = Newer();
    if (!release || release->page.empty()) return;
    REXLOG_INFO("Update check: opening {}", release->page);
    SDL_OpenURL(release->page.c_str());
}

std::string_view Repo() { return kRepo; }

std::string_view Build() { return kBuild; }

bool MayInstallHere() {
#ifdef __AVX2__
    constexpr bool kForX86_64V2 = false;
#else
    // the presets build for x86-64-v3; a build without AVX2 is the older
    // processors' (docs/building.md)
    constexpr bool kForX86_64V2 = true;
#endif
    return MayInstall(kBuild, kForX86_64V2);
}

}
