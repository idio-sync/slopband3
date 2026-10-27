#pragma once
#include <optional>
#include <string>
#include <string_view>

// Reading GitHub's latest release of band3's nightlies (update_check.h), apart
// from asking for it. Pure.
//
// tools/publish_nightly.py tags each nightly nightly-<yyyymmdd>-<commit>, its
// first 7 hex digits, and names its zips slopband3-<commit>-<build>.zip, the
// build being the CMake preset (win-amd64-release).

namespace band3::update {

struct Release {
    std::string tag;     // nightly-20261025-abc1234
    std::string date;    // 2026-10-25
    std::string commit;  // abc1234
    std::string page;    // the release's page on GitHub, html_url
};

// the commit a build tag (build_tag.h, git describe) says it was built from:
// the hash after -g (nightly-20261025-abc1234-3-gdef567890), the nightly's own
// commit when it's exactly that tag, or a bare hash (describe --always
// without tags). nullopt for a -dirty build or a tag that says none.
std::optional<std::string> CommitOfBuildTag(std::string_view tag);

// the build as the launcher's card shows it: its commit's first 7 hex digits,
// as the nightlies' zips and tags name it, with -dirty for uncommitted
// changes; the tag as it is when it names no commit ("unknown")
std::string ShownVersion(std::string_view tag);

// the release in GitHub's reply for releases/latest, when it's a nightly with
// a zip for `build` and a page on github.com; nullopt for anything else (a
// draft, another tag, no zip)
std::optional<Release> ParseLatest(std::string_view json, std::string_view build);

// whether a release of `release` is another build than one of `own`: they
// differ in as many hex digits as both have
bool IsOther(std::string_view own, std::string_view release);

}
