#include "deluxe_news.h"
#include <algorithm>
#include <chrono>
#include "json.h"

namespace band3::update {

namespace {

// gen_version.py's epoch: Deluxe's first commit, 2022-01-09
constexpr int64_t kFirstCommit = 1641743933;

}

std::optional<int64_t> SecondsOf(std::string_view t) {
    constexpr std::string_view kShape = "dddd-dd-ddTdd:dd:ddZ";
    if (t.size() != kShape.size()) return std::nullopt;
    for (size_t i = 0; i < t.size(); i++) {
        const bool digit = t[i] >= '0' && t[i] <= '9';
        if (kShape[i] == 'd' ? !digit : t[i] != kShape[i]) return std::nullopt;
    }
    const auto number = [&](size_t at, size_t digits) {
        int n = 0;
        for (size_t i = at; i < at + digits; i++) n = n * 10 + (t[i] - '0');
        return n;
    };
    const std::chrono::year_month_day day{std::chrono::year(number(0, 4)), std::chrono::month(unsigned(number(5, 2))),
                                          std::chrono::day(unsigned(number(8, 2)))};
    const int hour = number(11, 2), minute = number(14, 2), second = number(17, 2);
    if (!day.ok() || hour > 23 || minute > 59 || second > 60) return std::nullopt;
    return int64_t(std::chrono::sys_days(day).time_since_epoch().count()) * 86400 + hour * 3600 + minute * 60 + second;
}

int DeluxeRevision(int64_t seconds) { return int((seconds - kFirstCommit) / 86400); }

std::string LatestDeluxePath() {
    return "/actions/workflows/build.yml/runs?branch=develop&event=push&status=success&per_page=1";
}

std::optional<std::string> ParseLatestDeluxe(std::string_view json) {
    const auto reply = json::Parse(json);
    if (!reply) return std::nullopt;
    const auto& runs = (*reply)["workflow_runs"].Items();
    if (runs.empty()) return std::nullopt;
    // it goes into the next address
    std::string commit = runs.front()["head_sha"].Text();
    const bool hex = std::ranges::all_of(commit, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    if (commit.size() != 40 || !hex) return std::nullopt;
    return commit;
}

std::string CompareDeluxePath(std::string_view own, std::string_view latest) {
    return "/compare/" + std::string(latest) + "..." + std::string(own) + "?page=2&per_page=1";
}

DeluxeAnswer ParseDeluxeCompare(int status, std::string_view json) {
    // a commit the repository doesn't have
    if (status == 404) return {.known = true};
    if (status != 200) return {};
    const auto reply = json::Parse(json);
    if (!reply) return {};
    // latest...own: behind is own before the latest
    const std::string order = (*reply)["status"].Text();
    if (order == "ahead" || order == "identical" || order == "diverged") return {.known = true};
    if (order != "behind") return {};
    // behind it, own is where the two last met. The author's date, as gen_version.py has it
    const std::string own = (*reply)["merge_base_commit"]["commit"]["author"]["date"].Text();
    const std::string latest = (*reply)["base_commit"]["commit"]["author"]["date"].Text();
    const auto own_at = SecondsOf(own), latest_at = SecondsOf(latest);
    if (!own_at || !latest_at) return {};
    return {.known = true,
            .news = DeluxeNews{.own_revision = DeluxeRevision(*own_at),
                               .own_date = own.substr(0, 10),
                               .revision = DeluxeRevision(*latest_at),
                               .date = latest.substr(0, 10),
                               .changes = int((*reply)["behind_by"].Number())}};
}

}
