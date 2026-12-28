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
  3. configures the SDK with its own preset (clang, Ninja Multi-Config); the
     SDK's configure wants vk_mem_alloc.h, which a Vulkan SDK install may
     lack, so a pinned copy is fetched into out/sdk-deps when it does
  4. builds the patched modules (Release) and, with --test, the SDK's unit
     tests, running the container tests
  5. copies each module over the release's in the SDK folder (.rexglue-sdk by
     default), keeping the release's file once as <name>.<tag>-release; band3's
     next build copies it to its output with the other SDK runtime files

Run it inside the environment band3 builds in (Windows: a Visual Studio x64
developer prompt with LLVM's clang and ninja on PATH), from the repository root:

  python tools/sdk/build_patched_sdk.py [--test] [--sdk .rexglue-sdk] [--ninja C:/ninja.exe]

Needs git, CMake 3.28+, clang, ninja, and a Vulkan SDK (1.4.313+, which the
SDK's configure checks for even though the patched module doesn't use it).
Linux follows the same steps with the linux-amd64 preset and lib/*.so; it hasn't
been run there yet.
"""

import argparse
import hashlib
import os
import platform
import shutil
import subprocess
import sys
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TAG = "v0.16.1"
SDK_URL = "https://github.com/rexglue/rexglue-sdk.git"
PATCHES = ["tools/sdk/patches/rexglue-sdk-0.16.1-lazy-stfs.patch"]
MODULES = ["rexfilesystem"]
VMA_URL = ("https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/"
           "v3.2.1/include/vk_mem_alloc.h")
WINDOWS = platform.system() == "Windows"
PRESET = "win-amd64" if WINDOWS else "linux-amd64"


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


def vma_include():
    """A folder holding vk_mem_alloc.h: the Vulkan SDK's, or a pinned copy."""
    vulkan = os.environ.get("VULKAN_SDK", "")
    for sub in ("Include", "include", os.path.join("Include", "vma"), os.path.join("include", "vma")):
        if vulkan and os.path.isfile(os.path.join(vulkan, sub, "vk_mem_alloc.h")):
            return None  # the SDK's configure finds it on its own
    folder = os.path.join(REPO, "out", "sdk-deps", "vma")
    header = os.path.join(folder, "vk_mem_alloc.h")
    if not os.path.isfile(header):
        os.makedirs(folder, exist_ok=True)
        print(f"fetching {VMA_URL}")
        urllib.request.urlretrieve(VMA_URL, header)
    return folder.replace("\\", "/")


def configure(src, build, ninja):
    if os.path.isfile(os.path.join(build, "CMakeCache.txt")):
        return
    # newer clang (23) warns on code the SDK's CI clang accepts, and the SDK
    # builds with -Werror: that one warning stays a warning
    flags = "-march=x86-64-v2 -Wno-error=unused-but-set-global"
    cmd = ["cmake", "--preset", PRESET, "-DREXGLUE_BUILD_TESTS=ON", f"-DCMAKE_CXX_FLAGS={flags}"]
    if ninja:
        cmd.append(f"-DCMAKE_MAKE_PROGRAM={ninja}")
    vma = vma_include()
    if vma:
        cmd.append(f"-DREXGLUE_VMA_INCLUDE_DIR={vma}")
    run(cmd, cwd=src)


def module_file(name):
    return f"{name}.dll" if WINDOWS else f"lib{name}.so"


def install(src, sdk):
    out = os.path.join(src, "out", PRESET, "Release")
    target_dir = os.path.join(sdk, "bin" if WINDOWS else "lib")
    for name in MODULES:
        built = os.path.join(out, module_file(name))
        target = os.path.join(target_dir, module_file(name))
        backup = f"{target}.{TAG}-release"
        if not os.path.isfile(built):
            sys.exit(f"{built} wasn't built")
        if not os.path.isfile(target):
            sys.exit(f"{target} isn't in the SDK folder: is --sdk the ReXGlue SDK?")
        if not os.path.isfile(backup):
            shutil.copy2(target, backup)
            print(f"kept the release's {module_file(name)} as {backup}")
        shutil.copy2(built, target)
        print(f"{target}: patched build, sha256 {sha256(target)[:16]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--sdk", default=os.path.join(REPO, ".rexglue-sdk"),
                        help="the ReXGlue SDK folder band3 builds against")
    parser.add_argument("--src", default=os.path.join(REPO, "out", f"sdk-src-{TAG}"),
                        help="where the SDK source goes")
    parser.add_argument("--ninja", default="C:/ninja.exe" if WINDOWS and os.path.isfile("C:/ninja.exe") else "",
                        help="ninja to build with, when it isn't the one on PATH")
    parser.add_argument("--test", action="store_true", help="build and run the SDK's container tests too")
    args = parser.parse_args()

    clone(args.src)
    apply_patches(args.src)
    build = os.path.join(args.src, "out", "build", PRESET)
    configure(args.src, build, args.ninja)
    targets = MODULES + (["unit_tests"] if args.test else [])
    run(["cmake", "--build", build, "--config", "Release", "--target", *targets], cwd=args.src)
    if args.test:
        exe = os.path.join(args.src, "out", PRESET, "Release", "unit_tests" + (".exe" if WINDOWS else ""))
        run([exe, "[container],[filesystem],[content]"], cwd=os.path.join(build, "tests", "unit"))
    install(args.src, args.sdk)


if __name__ == "__main__":
    main()
