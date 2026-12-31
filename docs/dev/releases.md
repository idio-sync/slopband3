# Releases and the update check

How band3's nightly releases are made, how a build decides there's a newer one, and how it
installs it over itself. Building and packaging a build yourself is in
[Building band3](../building.md).

## Nightly releases

The repository's nightly releases are built on GitHub by `.github/workflows/nightly.yml`,
every evening at 9 pm New York time when main has moved, with Rock Band 3 Deluxe's
published `default.xex`. It builds the Linux and Windows zips of one commit and, if both
build, makes a release of them tagged `nightly-<date>-<commit>` and marked the latest
(`releases/latest` always links the newest). The 10 newest nightlies are kept, so a build
with a breaking bug can be rolled back from; older ones and their tags are deleted. The Last.fm key comes from the repository's
`BAND3_LASTFM_API_KEY` / `BAND3_LASTFM_API_SECRET` Actions secrets, and each run keeps the
builds' `.map` and `.pdb`, and the Android library with its symbols (`.so`), as artifacts for 90 days. `python tools/publish_nightly.py
--dispatch <commit>` (or Actions › Nightly › Run workflow) starts it for a pushed commit
right away.

A few more builds never hold the release back, and each adds its zip to it when it finishes:
64-bit ARM Linux and Windows and, when a run asks for it, macOS, called untested, and the
[Android app](../android.md), called experimental. The first Android or ARM Windows build after
a new SDK version (or NDK, or `rexglue-win-arm64.patch`) takes longer, as it builds rexglue's
SDK from source and caches it. A new run on main cancels one that's still building these.

### The Android app's signing key

Android installs an update only over an app signed with the same key, and uninstalling the app
to get past that deletes the player's save. So every nightly has to be signed with one key, from
the repository's `ANDROID_KEYSTORE` Actions secret. Without it each build makes up its own, and
the run says so in a warning. To make the key, once:

```
keytool -genkeypair -keystore slopband3.keystore -storetype PKCS12 -storepass android \
  -keypass android -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 \
  -dname "CN=slopband3"
base64 -w0 slopband3.keystore
```

The password and alias have to be those, as rexglue signs with them; what's secret is the file.
Save what the last command prints as `ANDROID_KEYSTORE` in Settings › Secrets and variables ›
Actions, and keep the file somewhere safe: a lost key can't be made again.

## The update check

The nightlies check for newer ones (the `update_check` setting, which the launcher asks
about once): as the launcher opens, band3 asks GitHub for the repository's latest release,
and when it's a nightly with a zip for this build whose commit is ahead of this build's
(GitHub's comparison of the two; a commit GitHub doesn't have, as a local build's may be,
is never offered one), the hub offers it. Nothing is downloaded until the player asks. Only
a build configured with `-DBAND3_UPDATE_BUILD=<preset>` checks, as the workflow configures
the nightlies; the repository is `GITHUB_REPOSITORY` in Actions, else origin's
(`-DBAND3_UPDATE_REPO=owner/name` sets it). A build whose tag says `-dirty`, or names no
commit, never checks.

### Rock Band 3 Deluxe's

With the same setting on, any build also says when the player's Deluxe is out of date
(`src/Net/deluxe_check.h`): on the hub's card, in a color from 30 days behind, and on the
Game version screen. Deluxe's version file has the commit it was built from
(`r1799+228fb43`), and the last successful run of its `build.yml` on `develop` has the commit
of the zips on its rolling release, whose tag never moves. GitHub's comparison of the two
gives their dates and the number of changes; Deluxe's r-number is the days from its first
commit to the build's. A Deluxe whose commit isn't in its repository, or isn't an ancestor of
the latest, is left alone. band3 never downloads Deluxe.

### Installing it in place

The hub offers **Update now**, with **Open release page** under it, when all of these hold:
GitHub confirmed the release is ahead of this build, its zip has a SHA-256 digest in the
release's reply, this build may install it (a build compiled without AVX2 never installs the
regular, AVX2 one), the running executable has its own name (`band3.exe`, or `band3` on
Linux), no other band3 is running from the same folder, and band3 can write to its own
folder. Otherwise it offers **Get update**, which opens the release's page, with a line under
the menu saying which of those failed.

- **A renamed executable** (`band3-old.exe`) isn't in either build's list of files, so a swap
  would leave it in place and put `band3.exe` beside it. It never updates itself or goes back.
- **Another band3 from the same folder:** Windows lets a running executable and its libraries
  be renamed, so a swap would go through under it. Every nightly holds a shared lock on
  `update/instance.lock` from its start until it exits; before offering Update now, after the
  download, and before going back, band3 tries for that lock alone, and refuses while another
  band3 holds it. The lock goes with the process, however it ends.

Update now saves the launcher's unsaved settings, then:

1. Downloads the zip to `update/download.zip.part` beside the executable, on a thread of its
   own, with its progress (MB of total) and Cancel on the hub. The size and the SHA-256 are
   checked against what GitHub lists before it's renamed to `update/download.zip`; a
   mismatch deletes it.
2. Unpacks it into `update/new/`, refusing the whole zip for any entry outside `band3/` or
   with an unsafe path, and checks that its `README.txt` names the release's commit.
3. Swaps the builds: every file of the installed build (its `files.txt`, which
   `tools/package.py` writes into each zip; for a build from before that, the files its zip
   had) and every file the new one would replace goes to `update/previous/`, then the new
   build's files move into place. Each is a rename, retried for up to 2 s (antivirus can hold
   a fresh executable), so a running executable or loaded library can move on Windows. The
   executable's own two moves come last, back to back. If a move fails, the moves made so far
   are undone and the hub says why, with the release's page offered instead. A failed or
   canceled update deletes its download straight away.
4. Writes `update/state.toml` (the previous and current commits, the date) and restarts band3
   with `--launcher=true`, so the new build opens on the hub, which says "Updated to
   `<commit>`" once.

**Going back:** while `update/previous/` holds a whole build, Settings > Game (in the
launcher, never in game) has **Go back to `<commit>`**. After a confirmation it swaps the two
builds the same way, keeping the one it replaces in `update/previous/`, so the player can
switch forward again; the restarted build says "Back on `<commit>`". Only one step is kept:
the next update replaces `update/previous/`.

**Cut off partway:** before a swap moves anything it writes every move to `update/swap.toml`.
At every start, right after waiting for a previous run to exit and before anything opens
band3's files, a `swap.toml` means a swap was cut off (a power cut, a kill): the moves the
file system shows made are undone, newest first, so a half-done swap is never finished. If
that moved the running executable out of place, band3 starts the one now there (the build
from before the update) and exits. The hub then says "The last update didn't finish; band3
is back on `<commit>`". With nothing to undo, the start deletes what the last update left
(`update/new/`, the download) and keeps `update/previous/`.

If undoing fails too, `swap.toml` stays and every start tries again. Until one manages, the
launcher opens on every start (a relaunch's too, but not under the test harness), says what to
do, and refuses Play and updating: the log lists every file of the swap and where it is. By
hand:

- If `band3.exe` (`band3`) is missing, the executable is in `update/previous/` (or, if the
  new one was moved in, the old one is there and the new one in `update/new/`): move
  `update/previous/band3.exe` back beside the folder's other files.
- Or unpack a nightly's zip over band3's folder. Either way, then delete `update/swap.toml`
  (and `update/swap.done`), or the next start undoes the moves it lists over the files just
  put back.

`update/` holds:

| | |
|---|---|
| `new/` | the downloaded build, unpacked |
| `previous/` | the build before the last update (or before going back) |
| `download.zip`, `download.zip.part` | the download |
| `state.toml` | the commits the last update or going back swapped, and when |
| `swap.toml`, `swap.done` | a swap under way, so one cut off can be undone |
| `notice.txt` | the one line the hub shows at the next start, then deletes |
| `instance.lock` | locked by every band3 running from this folder (a nightly), so an update can tell |

Nix and local builds have no `BAND3_UPDATE_BUILD`, so they never check or update. Deleting
`update/` while band3 isn't running only loses the way back, unless it holds a `swap.toml`:
that's the record a start needs to undo a swap that was cut off.

## Regenerating the settings reference

`docs/settings-reference.md` is generated: band3 writes it from its settings registry
(`band3 --settings_reference=<file>` quits without starting the game). After changing a
setting (its description in `src/settings.cpp`, or its row in
`src/Launcher/launcher_settings.cpp`), build and run `python tools/settings_reference.py`
to update it, from the Windows build, whose defaults it lists. `--check` only compares,
and `tools/package.py` stops on a Windows build whose reference differs.
