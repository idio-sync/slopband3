#!/usr/bin/env python3
"""Build an Ubuntu 24.04 (noble) arm64 sysroot on any host, without dpkg, WSL or Docker.

Resolves the packages band3's Linux build needs (the same list CI installs) from
ports.ubuntu.com, downloads the .debs and unpacks their data into a sysroot that
clang --target=aarch64-linux-gnu --sysroot=<dir> can compile and link against.

Windows notes: symlinks in the packages are replaced by copies of their targets
(creating symlinks needs a privilege), and /lib, /bin and /sbin are junctions to
their /usr counterparts, as on a usrmerged system. Remove the junctions with
`cmd /c rmdir` before deleting the sysroot.

Needs the zstandard module (Ubuntu's .debs are zstd-compressed):
    python -m pip install zstandard
Usage:
    python tools/arm64_sysroot.py out/arm64/sysroot [--cache out/arm64/dl] [--dry-run]
"""
import argparse
import io
import lzma
import os
import posixpath
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request

MIRROR = "http://ports.ubuntu.com/ubuntu-ports"
SUITES = ["noble", "noble-security", "noble-updates"]  # later ones win
COMPONENTS = ["main", "universe"]

# What ci.yml installs for the Linux build, plus the toolchain's C/C++ runtime.
ROOTS = [
    "libc6-dev", "libgcc-13-dev", "libstdc++-13-dev", "linux-libc-dev",
    "libxcb1-dev", "libx11-dev", "libwayland-dev", "libasound2-dev",
    "libcurl4-openssl-dev", "libavformat-dev", "libavcodec-dev", "libavutil-dev",
    "libswscale-dev", "libpipewire-0.3-dev", "libvulkan-dev",
    # and what building the SDK itself takes (SDL3 and its file dialogs), for a
    # patched SDK module; band3's own build hasn't been tried without them
    "libgtk-3-dev", "libx11-xcb-dev", "libxss-dev", "wayland-protocols",
    "libxkbcommon-dev", "libdecor-0-dev", "libpulse-dev",
    # egl.pc, without which SDL leaves out its Wayland driver
    "libegl-dev",
]

# Runtime-only or tooling packages a link never needs.
SKIP = re.compile(
    r"^(perl.*|python3.*|debconf.*|dpkg.*|coreutils|bash|dash|init-system-helpers|adduser|"
    r"passwd|systemd.*|sensible-utils|tzdata|base-files|base-passwd|libpam.*|login|"
    r"mount|util-linux|ucf|gcc-1[34]-base|install-info|readline-common|lsb-base|"
    r"libc-dev-bin|rpcsvc-proto|binutils.*|cpp.*|gcc(-1[34])?|g\+\+.*|pkgconf.*|pkg-config|"
    r"libpipewire-0\.3-modules|pipewire.*|wireplumber.*|alsa-ucm-conf|alsa-topology-conf|"
    r"libgl1-mesa-dri|mesa-.*|ocl-icd.*|fontconfig-config|fonts-.*|libdrm-common|"
    r"libwayland-bin|xkb-data|x11-common|xorg-sgml-doctools|"
    r"libx11-data|libldap-common|libsasl2-modules-db|libsasl2-modules|publicsuffix|ca-certificates|"
    r"libgdk-pixbuf2\.0-common|shared-mime-info|libglib2\.0-data|hicolor-icon-theme|"
    r"gpgv|libsystemd-shared|krb5-locales|libsemanage.*|libudev1)$"
)


def fetch(url):
    # a name of its own: the mirror has refused urllib's default (403)
    request = urllib.request.Request(url, headers={"User-Agent": "band3-arm64-sysroot"})
    with urllib.request.urlopen(request, timeout=120) as r:
        return r.read()


def parse_packages(text, into):
    for para in text.split("\n\n"):
        fields = {}
        key = None
        for line in para.splitlines():
            if line[:1] in (" ", "\t") and key:
                fields[key] += "\n" + line
            elif ":" in line:
                key, _, val = line.partition(":")
                fields[key] = val.strip()
        if "Package" in fields:
            into[fields["Package"]] = fields


def load_index(cache):
    pkgs = {}
    for suite in SUITES:
        for comp in COMPONENTS:
            name = f"Packages-{suite}-{comp}.xz"
            path = os.path.join(cache, name)
            if not os.path.exists(path):
                url = f"{MIRROR}/dists/{suite}/{comp}/binary-arm64/Packages.xz"
                print("index", url, flush=True)
                data = fetch(url)
                with open(path, "wb") as f:
                    f.write(data)
            with open(path, "rb") as f:
                parse_packages(lzma.decompress(f.read()).decode("utf-8", "replace"), pkgs)
    provides = {}
    for name, fields in pkgs.items():
        for p in fields.get("Provides", "").split(","):
            p = p.strip().split(" ")[0]
            if p:
                provides.setdefault(p, name)
    return pkgs, provides


def dep_names(field):
    """Depends: a, b | c (>= 1) -> [[a], [b, c]] with arch qualifiers dropped."""
    out = []
    for clause in field.split(","):
        alts = []
        for alt in clause.split("|"):
            alt = alt.strip().split(" ")[0].split(":")[0]
            if alt:
                alts.append(alt)
        if alts:
            out.append(alts)
    return out


def resolve(pkgs, provides):
    chosen = {}
    todo = list(ROOTS)
    while todo:
        name = todo.pop()
        if name in chosen or SKIP.match(name):
            continue
        real = name if name in pkgs else provides.get(name)
        if real is None:
            print("  missing:", name)
            continue
        if real in chosen or SKIP.match(real):
            continue
        fields = pkgs[real]
        if fields.get("Architecture") not in ("arm64", "all"):
            continue
        chosen[real] = fields
        for key in ("Pre-Depends", "Depends"):
            for alts in dep_names(fields.get(key, "")):
                pick = next((a for a in alts if a in pkgs or a in provides), alts[0])
                todo.append(pick)
    return chosen


def ar_members(blob):
    assert blob[:8] == b"!<arch>\n", "not an ar archive"
    pos = 8
    while pos + 60 <= len(blob):
        hdr = blob[pos:pos + 60]
        name = hdr[:16].decode().strip().rstrip("/")
        size = int(hdr[48:58].decode().strip())
        pos += 60
        yield name, blob[pos:pos + size]
        pos += size + (size & 1)


def open_data_tar(deb):
    for name, data in ar_members(deb):
        if not name.startswith("data.tar"):
            continue
        if name.endswith(".zst"):
            import zstandard
            raw = zstandard.ZstdDecompressor().stream_reader(io.BytesIO(data)).read()
            return tarfile.open(fileobj=io.BytesIO(raw), mode="r:")
        return tarfile.open(fileobj=io.BytesIO(data), mode="r:*")
    raise RuntimeError("no data.tar in package")


def junction(link, target):
    if os.path.lexists(link):
        return
    os.makedirs(target, exist_ok=True)
    if os.name == "nt":
        subprocess.run(["cmd", "/c", "mklink", "/J", link, target], check=True,
                       stdout=subprocess.DEVNULL)
    else:
        os.symlink(os.path.relpath(target, os.path.dirname(link)), link)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sysroot")
    ap.add_argument("--cache", default=None)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    root = os.path.abspath(args.sysroot)
    cache = os.path.abspath(args.cache or os.path.join(root, "..", "dl"))
    os.makedirs(cache, exist_ok=True)

    pkgs, provides = load_index(cache)
    chosen = resolve(pkgs, provides)
    total = sum(int(f.get("Size", 0)) for f in chosen.values())
    print(f"{len(chosen)} packages, {total / 1e6:.1f} MB")
    if args.dry_run:
        for n in sorted(chosen):
            print(" ", n, chosen[n]["Version"])
        return

    os.makedirs(root, exist_ok=True)
    for d in ("bin", "sbin"):
        junction(os.path.join(root, d), os.path.join(root, "usr", d))
    # /lib itself stays a real directory: clang finds its GCC install through
    # /lib/gcc when /lib leads there, and Windows resolves the include paths it
    # builds from it (lib/gcc/../../../../include) by text, not through the link.
    os.makedirs(os.path.join(root, "lib"), exist_ok=True)
    junction(os.path.join(root, "lib", "aarch64-linux-gnu"),
             os.path.join(root, "usr", "lib", "aarch64-linux-gnu"))

    links = []
    for name in sorted(chosen):
        fields = chosen[name]
        deb_path = os.path.join(cache, posixpath.basename(fields["Filename"]))
        if not os.path.exists(deb_path):
            data = fetch(f"{MIRROR}/{fields['Filename']}")
            with open(deb_path, "wb") as f:
                f.write(data)
        with open(deb_path, "rb") as f:
            deb = f.read()
        with open_data_tar(deb) as tar:
            for m in tar.getmembers():
                rel = posixpath.normpath(m.name.lstrip("./")) if m.name not in (".", "./") else ""
                if not rel or rel.startswith(("usr/share/doc", "usr/share/man", "usr/share/locale",
                                              "usr/share/lintian", "usr/share/info",
                                              "usr/share/icons", "usr/share/themes",
                                              "usr/share/help", "usr/share/gtk-doc",
                                              "usr/share/zoneinfo", "usr/share/X11/locale")):
                    continue
                dest = os.path.join(root, *rel.split("/"))
                if m.isdir():
                    os.makedirs(dest, exist_ok=True)
                elif m.issym() or m.islnk():
                    links.append((rel, m.linkname, m.islnk()))
                elif m.isfile():
                    os.makedirs(os.path.dirname(dest), exist_ok=True)
                    if os.path.isdir(dest):
                        continue
                    with tar.extractfile(m) as src, open(dest, "wb") as out:
                        shutil.copyfileobj(src, out)
        print("  unpacked", name, flush=True)

    # Replace symlinks with copies of what they point at; chains settle over passes.
    pending = links
    for _ in range(8):
        left = []
        for rel, target, hard in pending:
            dest = os.path.join(root, *rel.split("/"))
            if hard or target.startswith("/"):
                tgt_rel = target.lstrip("/") if not hard else target.lstrip("./")
            else:
                tgt_rel = posixpath.normpath(posixpath.join(posixpath.dirname(rel), target))
            src = os.path.join(root, *tgt_rel.split("/"))
            if os.path.isfile(src):
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                if not os.path.exists(dest):
                    shutil.copyfile(src, dest)
            elif os.path.isdir(src):
                if not os.path.exists(dest):
                    shutil.copytree(src, dest)
            else:
                left.append((rel, target, hard))
        if len(left) == len(pending):
            break
        pending = left
    for rel, target, _ in pending:
        print("  dangling link:", rel, "->", target)
    # the loader, which libc.so's linker script names as /lib/ld-linux-aarch64.so.1
    for name in os.listdir(os.path.join(root, "usr", "lib")):
        src = os.path.join(root, "usr", "lib", name)
        dest = os.path.join(root, "lib", name)
        if name.startswith("ld-linux") and os.path.isfile(src) and not os.path.exists(dest):
            shutil.copyfile(src, dest)
    print("sysroot ready:", root)


if __name__ == "__main__":
    sys.exit(main())
