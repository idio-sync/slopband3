# Cross-compiles band3 for 64-bit ARM Linux with clang and lld, from any host.
#
# The sysroot is an Ubuntu 24.04 arm64 one, from tools/arm64_sysroot.py; the
# SDK is rexglue's linux-arm64 release zip. Both default to out/arm64/ and can
# be given as -DBAND3_SYSROOT=... and -DCMAKE_PREFIX_PATH=...
#
#   cmake -G Ninja -S . -B out/arm64/build \
#       -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake \
#       -DCMAKE_BUILD_TYPE=Release

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(_band3_root "${CMAKE_CURRENT_LIST_DIR}/../..")
cmake_path(NORMAL_PATH _band3_root)

if(NOT BAND3_SYSROOT)
    if(DEFINED ENV{BAND3_SYSROOT})
        set(BAND3_SYSROOT "$ENV{BAND3_SYSROOT}")
    else()
        set(BAND3_SYSROOT "${_band3_root}out/arm64/sysroot")
    endif()
endif()
set(BAND3_SYSROOT "${BAND3_SYSROOT}" CACHE PATH "arm64 Linux sysroot (tools/arm64_sysroot.py)")
# try_compile projects see only what's listed here
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES BAND3_SYSROOT)

set(CMAKE_SYSROOT "${BAND3_SYSROOT}")
# clang unless one's given (-DCMAKE_C_COMPILER=clang-20 ...)
if(NOT CMAKE_C_COMPILER)
    set(CMAKE_C_COMPILER clang)
endif()
if(NOT CMAKE_CXX_COMPILER)
    set(CMAKE_CXX_COMPILER clang++)
endif()
set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_ASM_COMPILER_TARGET aarch64-linux-gnu)
# also in the flags: the SDK (rexglue_stdlib.cmake) runs the compiler with
# CMAKE_CXX_FLAGS alone to see which C++ library it uses, and refuses to
# configure on any but the one its package was built with (GCC 13's)
set(CMAKE_CXX_FLAGS_INIT "--target=aarch64-linux-gnu \"--sysroot=${BAND3_SYSROOT}\"")
set(CMAKE_LINKER_TYPE LLD)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "-fuse-ld=lld")

if(NOT CMAKE_PREFIX_PATH AND EXISTS "${_band3_root}out/arm64/sdk/linux-arm64")
    set(CMAKE_PREFIX_PATH "${_band3_root}out/arm64/sdk/linux-arm64")
endif()

# Libraries and headers from the sysroot (or the SDK, which sits outside it);
# programs from the host.
set(CMAKE_FIND_ROOT_PATH "${BAND3_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

# pkg-config answers for the sysroot's .pc files, with its paths
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${BAND3_SYSROOT}")
if(CMAKE_HOST_WIN32)
    set(_band3_pc_sep ";")
else()
    set(_band3_pc_sep ":")
endif()
set(ENV{PKG_CONFIG_LIBDIR}
    "${BAND3_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig${_band3_pc_sep}${BAND3_SYSROOT}/usr/share/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")
# pkgconf on Windows otherwise works out each package's prefix from where its
# .pc file is, which for the multiarch pkgconfig dir lands on usr/lib, not usr
set(PKG_CONFIG_ARGN --dont-define-prefix)
