"""publish_nightly: puts package.py's zips on the repository's rolling nightly release.

  python tools/publish_nightly.py --dispatch <commit>
  python tools/publish_nightly.py --published <commit>
  python tools/publish_nightly.py --release <commit> slopband3-<commit>-*.zip ...

.github/workflows/nightly.yml builds a commit's zip for every platform, then
calls --release, which replaces the nightly release with a new one holding
those zips, its tag moved to the commit. A new release, rather than new zips
on the old one, so the date GitHub shows for it is the build's. The workflow
runs every evening (skipping a commit --published says is out already) and
from --dispatch, which starts it for a pushed commit. A full build there takes
hours; one whose generated code sccache already has, much less.

The token is GITHUB_TOKEN or GH_TOKEN, else git's stored github.com
credential (git credential fill, which never prompts here).

Standard library only.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import urllib.error
import urllib.parse
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TAG = "nightly"
WORKFLOW = "nightly.yml"
# package.py's build folders, one zip each on the release
BUILDS = ("linux-amd64-release", "win-amd64-release")
API = "https://api.github.com"
UPLOADS = "https://uploads.github.com"
ZIP_NAME = re.compile(r"slopband3-([0-9a-f]+)(-dirty)?-(.+)\.zip")
NOTES = ("Rolling builds of main, one zip per platform, all from the commit this release's "
         "tag points at (each zip's name has it). No game files: see README.txt in the zip.")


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

    def assets(self, release):
        return self.api("GET", f"/releases/{release['id']}/assets?per_page=100") or []

    def move_tag(self, full):
        if self.api("GET", f"/git/ref/tags/{TAG}"):
            self.api("PATCH", f"/git/refs/tags/{TAG}", {"sha": full, "force": True})
        else:
            self.api("POST", "/git/refs", {"ref": f"refs/tags/{TAG}", "sha": full})


def published(gh, commit):
    """Whether the nightly release already holds commit's zip for every build."""
    full = full_commit(commit)
    release = gh.api("GET", f"/releases/tags/{TAG}")
    if not release:
        print("no nightly release yet")
        return False
    have = {m.group(3) for a in gh.assets(release)
            if (m := ZIP_NAME.fullmatch(a["name"])) and not m.group(2)
            and full.startswith(m.group(1))}
    missing = [b for b in BUILDS if b not in have]
    if missing:
        print(f"the nightly release has no {', '.join(missing)} zip of {full[:7]}")
        return False
    print(f"the nightly release already has {full[:7]}'s zips")
    return True


def release(gh, commit, zips):
    """Replaces the nightly release with one at commit holding zips."""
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

    old = gh.api("GET", f"/releases/tags/{TAG}")
    # keeps whatever it was set to on GitHub (a prerelease, or the latest release)
    prerelease = old["prerelease"] if old else True
    if old:
        gh.api("DELETE", f"/releases/{old['id']}")
        print(f"removed the release from {old['published_at']}")
    gh.move_tag(full)
    new = gh.api("POST", "/releases", {
        "tag_name": TAG, "name": f"Nightly {full[:7]}",
        "body": f"{NOTES}\n\nBuilt from {full}.", "prerelease": prerelease,
        **({} if prerelease else {"make_latest": "true"})})
    for path in zips:
        with open(path, "rb") as f:
            data = f.read()
        url = (f"{UPLOADS}/repos/{gh.repo}/releases/{new['id']}/assets?"
               + urllib.parse.urlencode({"name": os.path.basename(path)}))
        print(gh.call("POST", url, data, "application/zip")["browser_download_url"])
    print(new["html_url"])


def dispatch(gh, commit):
    full = full_commit(commit)
    gh.api("POST", f"/actions/workflows/{WORKFLOW}/dispatches",
           {"ref": "main", "inputs": {"commit": full}})
    print(f"started {WORKFLOW} for {full[:7]}: https://github.com/{gh.repo}/actions/workflows/{WORKFLOW}")


def main(argv):
    p = argparse.ArgumentParser(description="Put package.py's zips on the nightly release.")
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--dispatch", metavar="COMMIT",
                      help="start the nightly workflow on GitHub for COMMIT (pushed already)")
    mode.add_argument("--published", metavar="COMMIT",
                      help="exit 0 if the nightly release has COMMIT's zips, else 1")
    mode.add_argument("--release", metavar="COMMIT",
                      help="replace the nightly release with one at COMMIT holding the zips")
    p.add_argument("zips", nargs="*", help="--release: a zip from tools/package.py per build")
    args = p.parse_args(argv)
    if bool(args.zips) != bool(args.release):
        p.error("zips go with --release, and only with it")
    gh = GitHub()
    if args.dispatch:
        dispatch(gh, args.dispatch)
    elif args.published:
        return 0 if published(gh, args.published) else 1
    else:
        release(gh, args.release, args.zips)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
