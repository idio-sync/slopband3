#!/usr/bin/env bash
# build_projectm: projectM (libprojectM-4, LGPL 2.1), which plays MilkDrop
# presets for the visualizer's milkdrop style (src/Video/milkdrop.h), into
# deps/projectm-<version>-band3-<platform>.zip with its license
# (cmake/projectm.cmake copies the library beside band3).
#
# A commit of projectM's master, pinned below: it has
# projectm_opengl_render_frame_fbo and projectm_set_frame_time, which 4.1
# hasn't (band3 draws off screen into a framebuffer of its own, and steps the
# presets by the song's clock), and it opens OpenGL itself through the context
# band3 makes, so it links to no OpenGL library. Only its C API is used
# (src/Video/projectm_api.h); its C++ runtime is linked in, so it needs nothing
# beside it.
#
#   bash tools/build_projectm.sh linux <work folder>    on the oldest Linux band3 is built on
#   bash tools/build_projectm.sh windows <work folder>  with MinGW-w64: from Linux
#       (x86_64-w64-mingw32-g++, Debian/Ubuntu's g++-mingw-w64-x86-64-posix), or in
#       MSYS2's MinGW64 shell
# with git, cmake and ninja. The sources are cloned into the work folder.

set -euo pipefail

PROJECTM_COMMIT=9e26f5b5bf89b015f197a16a61bcb21f4946d985
PROJECTM_VERSION=4.2.0-9e26f5b

PLATFORM=${1:?usage: build_projectm.sh linux|windows <work folder>}
REPO=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mkdir -p "${2:?usage: build_projectm.sh linux|windows <work folder>}" && cd "$2" && pwd)

case "$PLATFORM" in
    linux) NAME=projectm-$PROJECTM_VERSION-band3-linux-amd64 ;;
    windows) NAME=projectm-$PROJECTM_VERSION-band3-win64 ;;
    *) echo "linux or windows, not $PLATFORM" >&2; exit 1 ;;
esac

SRC="$WORK/projectm"
if [ ! -d "$SRC/.git" ]; then
    git clone https://github.com/projectM-visualizer/projectm "$SRC"
fi
git -C "$SRC" fetch --depth 1 origin "$PROJECTM_COMMIT"
git -C "$SRC" checkout --force "$PROJECTM_COMMIT"
git -C "$SRC" submodule update --init --depth 1

ARGS=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
      -DENABLE_SYSTEM_PROJECTM_EVAL=OFF -DENABLE_PLAYLIST=OFF -DENABLE_SDL_UI=OFF
      -DBUILD_TESTING=OFF -DBUILD_DOCS=OFF
      "-DCMAKE_SHARED_LINKER_FLAGS=-static-libstdc++ -static-libgcc"
      "-DCMAKE_INSTALL_PREFIX=$WORK/install-$PLATFORM")
if [ "$PLATFORM" = windows ] && command -v x86_64-w64-mingw32-g++ > /dev/null && [ -z "${MSYSTEM:-}" ]; then
    # cross from Linux; MinGW's runtime (winpthread too) linked in, so the DLL stands alone
    ARGS+=(-DCMAKE_SYSTEM_NAME=Windows
           -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++
           -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres
           "-DCMAKE_SHARED_LINKER_FLAGS=-static")
fi
if [ "$PLATFORM" = windows ] && [ -n "${MSYSTEM:-}" ]; then
    ARGS+=("-DCMAKE_SHARED_LINKER_FLAGS=-static")
fi
if [ "$PLATFORM" = linux ]; then
    # beside band3, it finds nothing else of its own
    ARGS+=(-DCMAKE_INSTALL_RPATH='$ORIGIN')
fi
rm -rf "$WORK/build-$PLATFORM" "$WORK/install-$PLATFORM"
cmake -S "$SRC" -B "$WORK/build-$PLATFORM" "${ARGS[@]}"
cmake --build "$WORK/build-$PLATFORM"
cmake --install "$WORK/build-$PLATFORM" --strip

OUT="$WORK/$NAME"
rm -rf "$OUT"
if [ "$PLATFORM" = windows ]; then
    mkdir -p "$OUT/bin"
    cp "$WORK/install-$PLATFORM"/bin/libprojectM-4.dll "$OUT/bin/"
    if x86_64-w64-mingw32-objdump -p "$OUT/bin/libprojectM-4.dll" 2>/dev/null |
            grep -iE "DLL Name: (libstdc|libgcc|libwinpthread)"; then
        echo "libprojectM-4.dll needs MinGW's runtime DLLs: they should be linked in" >&2
        exit 1
    fi
else
    mkdir -p "$OUT/lib"
    # the library by its soname, a file (not a link), as band3 loads it
    cp -L "$WORK/install-$PLATFORM"/lib/libprojectM-4.so.4 "$OUT/lib/"
fi
cp "$SRC/LICENSE.txt" "$OUT/COPYING.LGPLv2.1"
cat > "$OUT/LICENSE.txt" <<EOF
projectM (libprojectM-4), https://github.com/projectM-visualizer/projectm,
commit $PROJECTM_COMMIT, built by band3's tools/build_projectm.sh, unmodified.
It's licensed under the GNU Lesser General Public License, version 2.1
(COPYING.LGPLv2.1); its source is at the link above. band3 loads it at run
time, so another build of it can take its place.
EOF
mkdir -p "$REPO/deps"
rm -f "$REPO/deps/$NAME.zip"
(cd "$WORK" && zip -qr -X "$REPO/deps/$NAME.zip" "$NAME")
echo "deps/$NAME.zip"
