"""publish_nightly: puts package.py's zips on the repository's nightly releases.

  python tools/publish_nightly.py --dispatch <commit>
  python tools/publish_nightly.py --published <commit>
  python tools/publish_nightly.py --release <commit> slopband3-<commit>-*.zip ...
  python tools/publish_nightly.py --notes <commit>

.github/workflows/nightly.yml builds a commit's zip for every platform, then
calls --release, which makes a release of them, tagged nightly-<date>-<commit>
and marked the latest (github.com/<repo>/releases/latest), and deletes all
but the newest KEEP nightly releases and their tags, so a broken build can be
rolled back from. The release is a draft until its zips are up, so it never
shows without them, and its date is the build's. Its notes list the commits
since the previous nightly (--notes prints them, making nothing). The workflow runs every
evening (skipping a commit --published says is out already) and from
--dispatch, which starts it for a pushed commit. A full build there takes
hours; one whose generated code sccache already has, much less.

The token is GITHUB_TOKEN or GH_TOKEN, else git's stored github.com
credential (git credential fill, which never prompts here).

Standard library only.
"""

import argparse
import datetime
import json
import os
import re
import subprocess
import sys
import urllib.error
import urllib.parse
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# nightly-<date>-<commit>; plain "nightly" is the single rolling release this replaced
TAG = "nightly"
KEEP = 10
WORKFLOW = "nightly.yml"
# package.py's build folders, one zip each on the release
BUILDS = ("linux-amd64-release", "win-amd64-release")
# builds a release takes when they built but never waits for, and calls untested
UNTESTED = ("linux-arm64-release", "mac-arm64-release")
# the same, called experimental: Android's app, which plays unlike the rest
EXPERIMENTAL = ("android-arm64-release",)
API = "https://api.github.com"
UPLOADS = "https://uploads.github.com"
ZIP_NAME = re.compile(r"slopband3-([0-9a-f]+)(-dirty)?-(.+)\.zip")
NOTES = ("A nightly build of main, one zip per platform, all from the commit this release's "
         "tag points at (each zip's name has it). Older nightlies are kept below, the last "
         f"{KEEP}. No game files: see README.txt in the zip.")
# commits listed in the notes; past this, "...and N more" and the compare link
CHANGES_MAX = 50


def git(*args, stdin=None):
    env = dict(os.environ, GIT_TERMINAL_PROMPT="0", GCM_INTERACTIVE="never")
    return subprocess.run(["git", *args], cwd=REPO, input=stdin, capture_output=True,
                          text=True, env=env, check=True).stdout


def full_commit(commit):
    return git("rev-parse", "--verify", f"{commit}^{{commit}}").strip()


def slug():
    """owner/name of origin, from its https or ssh address."""
    url = git("remote", "get-url", "origin").strip()
    m = re.match(r"(?:https://github\.com/|git@github\.com:)([^/]+/[^/]+?)(?:\.git)?$", url)
    if not m:
        sys.exit(f"origin isn't a GitHub repository: {url}")
    return m.group(1)


def token():
    for name in ("GITHUB_TOKEN", "GH_TOKEN"):
        if os.environ.get(name):
            return os.environ[name]
    try:
        out = git("credential", "fill", stdin="protocol=https\nhost=github.com\n\n")
    except subprocess.CalledProcessError:
        out = ""
    for line in out.splitlines():
        if line.startswith("password="):
            return line[len("password="):]
    sys.exit("no GitHub token: set GITHUB_TOKEN, or sign git in to github.com")


class GitHub:
    def __init__(self):
        self.repo = slug()
        self.token = token()

    def call(self, method, url, body=None, content_type="application/json"):
        if isinstance(body, dict):
            body = json.dumps(body).encode()
        req = urllib.request.Request(url, data=body, method=method, headers={
            "Authorization": f"Bearer {self.token}",
            "Accept": "application/vnd.github+json",
            "X-GitHub-Api-Version": "2022-11-28",
            **({"Content-Type": content_type} if body is not None else {}),
        })
        try:
            with urllib.request.urlopen(req) as r:
                data = r.read()
        except urllib.error.HTTPError as e:
            if e.code == 404 and method == "GET":
                return None
            sys.exit(f"{method} {url}: {e.code} {e.read().decode(errors='replace')}")
        return json.loads(data) if data else {}

    def api(self, method, path, body=None):
        return self.call(method, f"{API}/repos/{self.repo}{path}", body)

    def nightlies(self):
        """The nightly releases, newest first."""
        releases = self.api("GET", "/releases?per_page=100") or []
        found = [r for r in releases
                 if r["tag_name"] == TAG or r["tag_name"].startswith(TAG + "-")]
        return sorted(found, key=lambda r: r["published_at"] or r["created_at"], reverse=True)

    def delete(self, release):
        """A release and its tag."""
        self.api("DELETE", f"/releases/{release['id']}")
        if not release["draft"] and self.api("GET", f"/git/ref/tags/{release['tag_name']}"):
            self.api("DELETE", f"/git/refs/tags/{release['tag_name']}")


def published(gh, commit):
    """Whether a nightly release already holds commit's zip for every build."""
    full = full_commit(commit)
    for release in gh.nightlies():
        if release["draft"]:
            continue
        have = {m.group(3) for a in release["assets"]
                if (m := ZIP_NAME.fullmatch(a["name"])) and not m.group(2)
                and full.startswith(m.group(1))}
        if all(b in have for b in BUILDS):
            print(f"{release['tag_name']} already has {full[:7]}'s zips")
            return True
    print(f"no nightly release has {full[:7]}'s zips")
    return False


def today():
    """The date the nightly ran (9 pm New York time is the next day in UTC)."""
    try:
        from zoneinfo import ZoneInfo
        return datetime.datetime.now(ZoneInfo("America/New_York")).date()
    except Exception:
        return datetime.datetime.now(datetime.timezone.utc).date()


def tag_commit(gh, tag):
    """The commit a tag on GitHub points at, or None."""
    ref = gh.api("GET", f"/git/ref/tags/{urllib.parse.quote(tag)}")
    obj = ref and ref.get("object")
    if obj and obj["type"] == "tag":  # annotated
        obj = (gh.api("GET", f"/git/tags/{obj['sha']}") or {}).get("object")
    return obj["sha"] if obj and obj["type"] == "commit" else None


def changes(gh, full, tag):
    """The release notes' commits since the newest other published nightly, or ""."""
    prev = next((r for r in gh.nightlies()
                 if not r["draft"] and r["tag_name"] != tag), None)
    if not prev:
        return ""
    since = prev["tag_name"]
    head = f"### Changes since {since}\n\n"
    link = (f"[All changes: {since}...{full[:7]}]"
            f"(https://github.com/{gh.repo}/compare/{since}...{full})\n\n")
    old = tag_commit(gh, since)
    # needs the history between them (fetch-depth: 0 on Actions)
    try:
        if not old:
            raise subprocess.CalledProcessError(1, "tag")
        git("merge-base", "--is-ancestor", old, full)
    except subprocess.CalledProcessError:
        return f"{head}This commit doesn't follow {since}, so there's no list.\n\n{link}"
    lines = git("log", "--no-merges", "--format=- %s (%h)", f"{old}..{full}").splitlines()
    if not lines:
        return f"{head}No commits since {since}.\n\n"
    if len(lines) > CHANGES_MAX:
        lines = lines[:CHANGES_MAX] + [f"- ...and {len(lines) - CHANGES_MAX} more"]
    return head + "\n".join(lines) + "\n\n" + link


def untested_note(builds):
    """The notes' warning for the untested builds among builds, or ""."""
    names = [b for b in UNTESTED if b in builds]
    if not names:
        return ""
    zips = " and ".join(f"`{b}`" for b in names)
    several = len(names) > 1
    return (f"**Untested:** the {zips} zip{'s' if several else ''} compiled, but nobody has "
            f"run {'them' if several else 'it'} yet; expect problems.\n\n")


def experimental_note(gh, full, builds):
    """The notes' word on the Android app, when it's among builds, or ""."""
    if not any(b in builds for b in EXPERIMENTAL):
        return ""
    return (f"**Experimental:** the `{EXPERIMENTAL[0]}` zip holds an Android app, played by "
            "tapping the notes. Nobody has reported playing it on a phone yet; expect problems. It needs "
            "Android 14 on a 64-bit ARM phone or tablet: "
            f"[how to install it](https://github.com/{gh.repo}/blob/{full}/docs/android.md).\n\n")


def notes(gh, full, tag, builds=()):
    return f"{NOTES}\n\n{untested_note(builds)}{experimental_note(gh, full, builds)}{changes(gh, full, tag)}Built from {full}."


def release(gh, commit, zips):
    """A new nightly release at commit holding zips, then the oldest pruned."""
    full = full_commit(commit)
    builds = []
    for path in zips:
        m = ZIP_NAME.fullmatch(os.path.basename(path))
        if not m:
            sys.exit(f"{path} isn't one of package.py's zips (slopband3-<commit>-<build folder>.zip)")
        if m.group(2) or not full.startswith(m.group(1)):
            sys.exit(f"{path} isn't a clean build of {full[:7]}")
        builds.append(m.group(3))
    missing = [b for b in BUILDS if b not in builds]
    if missing:
        sys.exit(f"no {', '.join(missing)} zip: the release has one for every build")

    day = today()
    tag = f"{TAG}-{day:%Y%m%d}-{full[:7]}"
    # before the delete below, which would otherwise be the one it lists since
    body = notes(gh, full, tag, builds)
    # the same commit rebuilt the same day, or a draft a failed upload left
    for r in gh.nightlies():
        if r["tag_name"] == tag:
            gh.delete(r)
            print(f"removed the earlier {tag}")
    new = gh.api("POST", "/releases", {
        "tag_name": tag, "target_commitish": full, "name": f"Nightly {day} · {full[:7]}",
        "body": body, "draft": True, "prerelease": False})
    for path in zips:
        with open(path, "rb") as f:
            data = f.read()
        url = (f"{UPLOADS}/repos/{gh.repo}/releases/{new['id']}/assets?"
               + urllib.parse.urlencode({"name": os.path.basename(path)}))
        print(gh.call("POST", url, data, "application/zip")["browser_download_url"])
    new = gh.api("PATCH", f"/releases/{new['id']}", {"draft": False, "make_latest": "true"})
    print(new["html_url"])

    for r in gh.nightlies()[KEEP:]:
        gh.delete(r)
        print(f"removed {r['tag_name']}")


def dispatch(gh, commit, ref):
    full = full_commit(commit)
    gh.api("POST", f"/actions/workflows/{WORKFLOW}/dispatches",
           {"ref": ref, "inputs": {"commit": full}})
    print(f"started {WORKFLOW} for {full[:7]}: https://github.com/{gh.repo}/actions/workflows/{WORKFLOW}")


def main(argv):
    p = argparse.ArgumentParser(description="Put package.py's zips on a nightly release.")
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--dispatch", metavar="COMMIT",
                      help="start the nightly workflow on GitHub for COMMIT (pushed already)")
    mode.add_argument("--published", metavar="COMMIT",
                      help="exit 0 if a nightly release has COMMIT's zips, else 1")
    mode.add_argument("--release", metavar="COMMIT",
                      help="make a nightly release at COMMIT of the zips, pruning old ones")
    mode.add_argument("--notes", metavar="COMMIT",
                      help="print the notes a release at COMMIT would have, making nothing")
    p.add_argument("--ref", default="main",
                   help="--dispatch: the branch whose workflow runs; only main's publishes")
    p.add_argument("zips", nargs="*", help="--release: a zip from tools/package.py per build")
    args = p.parse_args(argv)
    if bool(args.zips) != bool(args.release):
        p.error("zips go with --release, and only with it")
    gh = GitHub()
    if args.dispatch:
        dispatch(gh, args.dispatch, args.ref)
    elif args.published:
        return 0 if published(gh, args.published) else 1
    elif args.notes:
        full = full_commit(args.notes)
        print(notes(gh, full, f"{TAG}-{today():%Y%m%d}-{full[:7]}"))
    else:
        release(gh, args.release, args.zips)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
