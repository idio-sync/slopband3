#include "update_release.h"
#include <algorithm>
#include "json.h"

namespace band3::update {

namespace {

constexpr std::string_view kPrefix = "nightly-";

bool IsHex(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

bool IsDigits(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
}

// a nightly's tag, split: its date as yyyymmdd and its commit
struct NightlyTag {
    std::string_view date;
    std::string_view commit;
};
std::optional<NightlyTag> SplitNightly(std::string_view tag) {
    if (!tag.starts_with(kPrefix)) return std::nullopt;
    tag.remove_prefix(kPrefix.size());
    const size_t dash = tag.find('-');
    if (dash == std::string_view::npos) return std::nullopt;
    const std::string_view date = tag.substr(0, dash), commit = tag.substr(dash + 1);
    if (date.size() != 8 || !IsDigits(date) || commit.size() < 7 || !IsHex(commit)) return std::nullopt;
    return NightlyTag{date, commit};
}

}

std::optional<std::string> CommitOfBuildTag(std::string_view tag) {
    if (tag.ends_with("-dirty")) return std::nullopt;
    // <tag>-<n>-g<hash>: commits past a tag
    const size_t g = tag.rfind("-g");
    if (g != std::string_view::npos) {
        const std::string_view hash = tag.substr(g + 2), before = tag.substr(0, g);
        const size_t dash = before.rfind('-');
        if (hash.size() >= 7 && IsHex(hash) && dash != std::string_view::npos &&
            IsDigits(before.substr(dash + 1))) {
            return std::string(hash);
        }
    }
    if (const auto nightly = SplitNightly(tag)) return std::string(nightly->commit);
    if (tag.size() >= 7 && IsHex(tag)) return std::string(tag);
    return std::nullopt;
}

std::string ShownVersion(std::string_view tag) {
    constexpr std::string_view kDirty = "-dirty";
    const bool dirty = tag.ends_with(kDirty);
    const auto commit = CommitOfBuildTag(dirty ? tag.substr(0, tag.size() - kDirty.size()) : tag);
    if (!commit) return std::string(tag);
    return commit->substr(0, 7) + (dirty ? std::string(kDirty) : "");
}

std::optional<std::string> ZipName(std::string_view tag, std::string_view build) {
    const auto nightly = SplitNightly(tag);
    if (!nightly) return std::nullopt;
    return "slopband3-" + std::string(nightly->commit) + "-" + std::string(build) + ".zip";
}

std::optional<Release> ParseLatest(std::string_view json, std::string_view build) {
    const auto reply = json::Parse(json);
    if (!reply || !reply->IsObject() || (*reply)["draft"].Bool()) return std::nullopt;
    const std::string tag = (*reply)["tag_name"].Text();
    const auto nightly = SplitNightly(tag);
    if (!nightly) return std::nullopt;
    const std::string zip = *ZipName(tag, build);
    const auto& assets = (*reply)["assets"].Items();
    if (std::ranges::none_of(assets, [&](const json::Value& a) { return a["name"].Text() == zip; })) {
        return std::nullopt;
    }
    // opened in the browser as it is, so only ever a page of GitHub's
    const std::string page = (*reply)["html_url"].Text();
    if (!page.starts_with("https://github.com/")) return std::nullopt;
    const std::string_view d = nightly->date;
    return Release{
        .tag = tag,
        .date = std::string(d.substr(0, 4)) + "-" + std::string(d.substr(4, 2)) + "-" + std::string(d.substr(6, 2)),
        .commit = std::string(nightly->commit),
        .page = page,
        .asset = PickAsset(json, build),
    };
}

std::string ComparePath(std::string_view own, std::string_view release) {
    return "/compare/" + std::string(own) + "..." + std::string(release) + "?page=2&per_page=1";
}

Order ParseCompare(int status, std::string_view json) {
    // a commit GitHub doesn't have: this build's, built from one never pushed
    if (status == 404) return Order::kNotNewer;
    if (status != 200) return Order::kUnknown;
    const auto reply = json::Parse(json);
    if (!reply) return Order::kUnknown;
    // base...head is this build...the release: ahead is the release past it
    const std::string order = (*reply)["status"].Text();
    if (order == "ahead") return Order::kNewer;
    if (order == "behind" || order == "identical" || order == "diverged") return Order::kNotNewer;
    return Order::kUnknown;
}

bool IsOther(std::string_view own, std::string_view release) {
    const size_t n = std::min(own.size(), release.size());
    return n == 0 || own.substr(0, n) != release.substr(0, n);
}

}
