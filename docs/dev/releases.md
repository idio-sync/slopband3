# Releases and the update check

How band3's nightly releases are made and how a build decides there's a newer one. Building
and packaging a build yourself is in [Building band3](../building.md).

## Nightly releases

The repository's nightly releases are built on GitHub by `.github/workflows/nightly.yml`,
every evening at 9 pm New York time when main has moved, with Rock Band 3 Deluxe's
published `default.xex`. It builds the Linux and Windows zips of one commit and, if both
build, makes a release of them tagged `nightly-<date>-<commit>` and marked the latest
(`releases/latest` always links the newest). The 10 newest nightlies are kept, so a build
with a breaking bug can be rolled back from; older ones and their tags are deleted. The Last.fm key comes from the repository's
`BAND3_LASTFM_API_KEY` / `BAND3_LASTFM_API_SECRET` Actions secrets, and each run keeps the
builds' `.map` and `.pdb` as artifacts for 90 days. `python tools/publish_nightly.py
--dispatch <commit>` (or Actions › Nightly › Run workflow) starts it for a pushed commit
right away.

## The update check

The nightlies check for newer ones (the `update_check` setting, which the launcher asks
about once): as the launcher opens, band3 asks GitHub for the repository's latest release,
and when it's a nightly with a zip for this build whose commit is ahead of this build's
(GitHub's comparison of the two; a commit GitHub doesn't have, as a local build's may be,
is never offered one), the hub offers Get update, which opens the release's page. Nothing
is downloaded or installed. Only a build
configured with `-DBAND3_UPDATE_BUILD=<preset>` checks, as the workflow configures the
nightlies; the repository is `GITHUB_REPOSITORY` in Actions, else origin's
(`-DBAND3_UPDATE_REPO=owner/name` sets it). A build whose tag says `-dirty`, or names no
commit, never checks.

## Regenerating the settings reference

`docs/settings-reference.md` is generated: band3 writes it from its settings registry
(`band3 --settings_reference=<file>` quits without starting the game). After changing a
setting (its description in `src/settings.cpp`, or its row in
`src/Launcher/launcher_settings.cpp`), build and run `python tools/settings_reference.py`
to update it, from the Windows build, whose defaults it lists. `--check` only compares,
and `tools/package.py` stops on a Windows build whose reference differs.
