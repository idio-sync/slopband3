#pragma once
#include <optional>
#include <string_view>
#include "update_release.h"

// Checking for a newer nightly (the update_check setting): the launcher asks
// GitHub for the repository's latest release once as it opens, and when it's
// a nightly with a zip for this build whose commit GitHub says is ahead of
// this build's, the hub offers Get update, which opens the release's page.
// Nothing is downloaded or installed.
//
// Only a nightly checks: a build configured with BAND3_UPDATE_BUILD (the
// nightly workflow passes its preset) and BAND3_UPDATE_REPO, whose build tag
// names a commit and isn't -dirty. Anything else, built locally or by Nix,
// never asks.

namespace band3::update {

// whether this build checks at all
bool Checks();

// asks GitHub on a thread of its own, once; again does nothing
void Start();

// the newer nightly, once the check has found one; nullopt before, and after
// a check that found none or failed (the log says which). One GitHub couldn't
// compare with this build is offered too, not `confirmed`
std::optional<Release> Newer();

// opens the newer nightly's page in the browser
void OpenPage();

// the repository ("owner/name") a nightly comes from; "" for other builds
std::string_view Repo();

}
