#pragma once
#include <optional>
#include <string_view>
#include "update_release.h"

// Checking for a newer nightly (the update_check setting): the launcher asks
// GitHub for the repository's latest release once as it opens, and when it's
// a nightly with a zip for this build whose commit GitHub says is ahead of
// this build's, the hub offers Update now, which installs it in place
// (update_download.h, update_apply.h), or, when it can't install itself, Get
// update, which opens the release's page. Nothing is downloaded until the
// player picks Update now.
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

// the build name a nightly's zip is matched by (BAND3_UPDATE_BUILD, the
// preset: win-amd64-release); "" for other builds
std::string_view Build();

// whether this build may install a nightly of its build name: MayInstall
// (update_install.h), with whether it was compiled without AVX2 (x86-64-v2)
bool MayInstallHere();

}
