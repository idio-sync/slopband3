"""build_patched_sdk: band3's patched ReXGlue SDK module, built from source and put in place.

band3 builds against the ReXGlue SDK release (docs/building.md), with one module
replaced by a patched build of the same release's source until upstream ships the
change (docs/port/rexglue-0.11.md, "After E: the untested items"):

  rexfilesystem  tools/sdk/patches/rexglue-sdk-0.16.1-lazy-stfs.patch
                 an STFS package's block chains are followed when a file is first
                 read, not when the package mounts: mounting a 3-4 GB DLC pack on a
                 network share took ~20 s (every hash table read), now well under 1 s

What it does, each step skipped when already done:
  1. clones rexglue-sdk at the tag, with its submodules, into out/sdk-src-<tag>
  2. applies the patches
  3. configures the SDK with its own preset (clang, Ninja Multi-Config)
  4. builds the patched modules (Release) and, with --test, the SDK's unit
     tests, running the container tests
  5. copies each module over the release's in the SDK folder (.rexglue-sdk by
     default), keeping the release's file once as <name>.<tag>-release; band3's
     next build copies it to its output with the other SDK runtime files

Run it inside the environment band3 builds in (Windows: a Visual Studio x64
developer prompt with LLVM's clang and ninja on PATH), from the repository root:

  python tools/sdk/build_patched_sdk.py [--test] [--sdk .rexglue-sdk] [--ninja C:/ninja.exe]

Needs git, CMake 3.28+, ninja and clang: 22 or newer on Windows, 20 or newer and
lld on Linux, where the C++ library has to be GCC 13's, as the release's is
(g++-13, which it picks over a newer one). CC and CXX name other compilers than
clang and clang++. ARM Linux is cross-compiled from any host against
tools/arm64_sysroot.py's sysroot, into the ARM SDK:

  python tools/sdk/build_patched_sdk.py --platform linux-arm64 --sdk out/arm64/sdk/linux-arm64

.github/workflows/nightly.yml runs it for each platform it builds.
"""

import argparse
import hashlib
import os
import platform
import shutil
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TAG = "v0.16.1"
SDK_URL = "https://github.com/rexglue/rexglue-sdk.git"
PATCHES = ["tools/sdk/patches/rexglue-sdk-0.16.1-lazy-stfs.patch"]
MODULES = ["rexfilesystem"]
WINDOWS = platform.system() == "Windows"
HOST_PLATFORM = "win-amd64" if WINDOWS else "linux-amd64"
# the release's C++ library on Linux; clang otherwise takes the newest installed
GCC_13 = "/usr/lib/gcc/x86_64-linux-gnu/13"
TOOLCHAIN = "cmake/toolchains/aarch64-linux-gnu.cmake"


def run(cmd, cwd=None):
    print("+", " ".join(cmd), flush=True)
    subprocess.run(cmd, cwd=cwd, check=True)


def succeeds(cmd, cwd=None):
    return subprocess.run(cmd, cwd=cwd, capture_output=True).returncode == 0


def sha256(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def clone(src):
    if os.path.isdir(os.path.join(src, ".git")):
        return
    run(["git", "clone", "--depth", "1", "--branch", TAG, "--recurse-submodules",
         "--shallow-submodules", "-c", "advice.detachedHead=false", SDK_URL, src])


def apply_patches(src):
    for patch in PATCHES:
        path = os.path.join(REPO, patch)
        if succeeds(["git", "apply", "--reverse", "--check", path], cwd=src):
            print(f"already applied: {patch}")
            continue
        run(["git", "apply", path], cwd=src)


def configure(src, build, target, ninja, tests):
    # newer clang (23) warns on code the SDK's CI clang accepts, and the SDK
    # builds with -Werror: that one warning stays a warning
    lenient = "-Wno-error=unused-but-set-global -Wno-unknown-warning-option"
    tests_on = "ON" if tests else "OFF"
    if target == "linux-arm64":
        # what the SDK's linux-arm64 preset sets, which only takes a Linux host
        sysroot = os.path.join(REPO, "out", "arm64", "sysroot").replace("\\", "/")
        cmd = ["cmake", "-S", ".", "-B", build, "-G", "Ninja Multi-Config",
               f"-DCMAKE_TOOLCHAIN_FILE={os.path.join(REPO, TOOLCHAIN)}", f"-DBAND3_SYSROOT={sysroot}",
               "-DCMAKE_CONFIGURATION_TYPES=Release", "-DCMAKE_C_FLAGS=-march=armv8-a",
               f'-DCMAKE_CXX_FLAGS=-march=armv8-a --target=aarch64-linux-gnu "--sysroot={sysroot}" {lenient}']
    else:
        cmd = ["cmake", "--preset", target, f"-DCMAKE_CXX_FLAGS=-march=x86-64-v2 {lenient}"]
        if target == "linux-amd64" and os.path.isdir(GCC_13):
            cmd.append(f"-DREXGLUE_GCC_INSTALL_DIR={GCC_13}")
    cmd.append(f"-DREXGLUE_BUILD_TESTS={tests_on}")
    for name, variable in (("CMAKE_C_COMPILER", "CC"), ("CMAKE_CXX_COMPILER", "CXX")):
        if os.environ.get(variable):
            cmd.append(f"-D{name}={os.environ[variable]}")
    if ninja:
        cmd.append(f"-DCMAKE_MAKE_PROGRAM={ninja}")
    run(cmd, cwd=src)


def module_file(name, target):
    return f"{name}.dll" if target.startswith("win") else f"lib{name}.so"


def built_file(src, name, target):
    return os.path.join(src, "out", target, "Release", module_file(name, target))


def install(src, sdk, target):
    target_dir = os.path.join(sdk, "bin" if target.startswith("win") else "lib")
    for name in MODULES:
        built = built_file(src, name, target)
        release = os.path.join(target_dir, module_file(name, target))
        backup = f"{release}.{TAG}-release"
        if not os.path.isfile(built):
            sys.exit(f"{built} wasn't built")
        if not os.path.isfile(release):
            sys.exit(f"{release} isn't in the SDK folder: is --sdk the ReXGlue SDK?")
        if not os.path.isfile(backup):
            shutil.copy2(release, backup)
            print(f"kept the release's {module_file(name, target)} as {backup}")
        shutil.copy2(built, release)
        print(f"{release}: patched build, sha256 {sha256(release)[:16]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--sdk", default=os.path.join(REPO, ".rexglue-sdk"),
                        help="the ReXGlue SDK folder band3 builds against")
    parser.add_argument("--src", default=os.path.join(REPO, "out", f"sdk-src-{TAG}"),
                        help="where the SDK source goes")
    parser.add_argument("--ninja", default="C:/ninja.exe" if WINDOWS and os.path.isfile("C:/ninja.exe") else "",
                        help="ninja to build with, when it isn't the one on PATH")
    parser.add_argument("--platform", choices=["win-amd64", "linux-amd64", "linux-arm64"], default=HOST_PLATFORM,
                        help="the SDK package to build for; linux-arm64 is cross-compiled")
    parser.add_argument("--test", action="store_true", help="build and run the SDK's container tests too")
    args = parser.parse_args()

    if args.platform != "linux-arm64" and args.platform != HOST_PLATFORM:
        parser.error(f"{args.platform} is built on {args.platform.split('-')[0]}")
    if args.test and args.platform == "linux-arm64":
        parser.error("--test runs the SDK's tests, which a cross-compiled build can't here")
    args.src = os.path.abspath(args.src)
    clone(args.src)
    apply_patches(args.src)
    build = os.path.join(args.src, "out", "build", args.platform)
    configure(args.src, build, args.platform, args.ninja, args.test)
    targets = MODULES + (["unit_tests"] if args.test else [])
    run(["cmake", "--build", build, "--config", "Release", "--target", *targets], cwd=args.src)
    if args.test:
        exe = os.path.join(args.src, "out", args.platform, "Release", "unit_tests" + (".exe" if WINDOWS else ""))
        run([exe, "[container],[filesystem],[content]"], cwd=os.path.join(build, "tests", "unit"))
    install(args.src, args.sdk, args.platform)


if __name__ == "__main__":
    main()
