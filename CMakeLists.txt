# band3 - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(band3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(rexglue 0.16.1 REQUIRED CONFIG)

# Cross-compiling (cmake/toolchains/), the target SDK's rexglue can't run here:
# codegen runs the host's, whose C++ output is the same for every target.
# BAND3_HOST_REXGLUE names it; by default it's the host SDK in .rexglue-sdk.
# Before rexglue_project, which sets up codegen with it. rexglue's Android
# package brings the build machine's own (host/bin), so it needs none of this.
if(CMAKE_CROSSCOMPILING AND NOT ANDROID AND TARGET rex::rexglue)
    if(NOT BAND3_HOST_REXGLUE)
        find_program(BAND3_HOST_REXGLUE rexglue
            PATHS "${CMAKE_CURRENT_SOURCE_DIR}/.rexglue-sdk/bin" NO_DEFAULT_PATH)
    endif()
    if(NOT BAND3_HOST_REXGLUE)
        message(FATAL_ERROR "Cross-compiling needs the host's rexglue for codegen: set "
                            "BAND3_HOST_REXGLUE, or put the host SDK in .rexglue-sdk")
    endif()
    message(STATUS "band3: codegen with the host's ${BAND3_HOST_REXGLUE}")
    foreach(config "" _RELEASE _DEBUG _RELWITHDEBINFO _MINSIZEREL)
        set_target_properties(rex::rexglue PROPERTIES
            IMPORTED_LOCATION${config} "${BAND3_HOST_REXGLUE}")
    endforeach()
endif()

# Profile-guided optimization with profiles/band3.proftext, a recording of what
# runs as band3 is played (docs/building.md, "The profile")
include(cmake/profile.cmake)

rexglue_project(band3)

# The SDK compiles the generated code with asynchronous EH for guest SEH
# scopes, which band3's codegen doesn't emit (generateExceptionHandlers is off:
# no SEH_TRY in generated/); guest faults resume through the SDK's exception
# handler, not by unwinding. Asynchronous EH makes every memory access a
# possible throw, which keeps clang from reordering or keeping values in
# registers across them, so it goes.
list(REMOVE_ITEM REXGLUE_RECOMP_OPTIONS -fasync-exceptions /EHa)
if(REXGLUE_ENTRYPOINT_GENERATED_SOURCES)
    set_source_files_properties(${REXGLUE_ENTRYPOINT_GENERATED_SOURCES}
        PROPERTIES COMPILE_OPTIONS "${REXGLUE_RECOMP_OPTIONS}")
endif()

# Sources
file(GLOB_RECURSE BAND3_SOURCES src/*.cpp src/*.c)
# Dear ImGui's DX12 backend, for band3's graphics driver's present (Windows only)
if(NOT WIN32)
    list(FILTER BAND3_SOURCES EXCLUDE REGEX "/src/ThirdParty/imgui_backends/imgui_impl_dx12")
endif()

# The rexglue 0.11 port: what its later milestones rebuild on v0.11 (the native
# GPU, band3's input system, the game:\ overlay and live content's XAM side)
# stays out, with stand-ins in src/port_stubs (README.md there says what's off)
option(BAND3_PORT_STUBS "Leave out what the rexglue 0.11 port hasn't rebuilt yet" ON)
if(BAND3_PORT_STUBS)
    list(FILTER BAND3_SOURCES EXCLUDE REGEX
        "/src/(Hooks/ring_buffer\\.cpp$|Input/input_system\\.cpp$)")
else()
    list(FILTER BAND3_SOURCES EXCLUDE REGEX "/src/port_stubs/")
endif()

if(WIN32)
    add_executable(band3 WIN32 ${BAND3_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/band3.rc)
elseif(ANDROID)
    # an Android app loads its program as a library (docs/android.md)
    add_library(band3 SHARED ${BAND3_SOURCES})
else()
    add_executable(band3 ${BAND3_SOURCES})
endif()

rexglue_setup_target(band3)
# band3_register.cpp is one function of a call per recompiled function, 69,000
# lines, run once at startup. LLVM's ARM code generator takes minutes over it at
# any -O (instruction selection, or at -O0 GlobalISel's localizer); -O0 with the
# older selector takes seconds. Other options than the precompiled header's, so
# without it. After rexglue_setup_target, which clears these files' options.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/generated/band3_register.cpp
        PROPERTIES COMPILE_OPTIONS "-O0;-fno-global-isel"
        SKIP_PRECOMPILE_HEADERS ON)
endif()

# the CPU check (src/cpu_check.h) runs on processors without the presets'
# x86-64-v3, so it's compiled for plain x86-64: the last -march wins, and
# -mno-sse3 takes back the SSE4.1 the SDK adds (and what builds on it)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set_source_files_properties(src/cpu_check.cpp src/cpu_check_startup.cpp
        PROPERTIES COMPILE_OPTIONS "-march=x86-64;-mno-sse3;-mno-popcnt")
endif()

# The SDK compiles Linux x86-64 targets with -mcmodel=large, for executables
# past 2 GB; band3's code and data are about 75 MB. The large model calls
# every function through a 64-bit absolute address in a register and reaches
# every global the same way, which the recompiled game code, a call every few
# instructions, pays for throughout; the small model calls directly.
if(UNIX AND NOT APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    target_compile_options(band3 PRIVATE -mcmodel=small)
    if(TARGET band3_recompiled)
        target_compile_options(band3_recompiled PRIVATE -mcmodel=small)
    endif()
endif()

# The game's functions call each other directly where no hook can replace them,
# and the linker optimizes across files (docs/building.md, "Direct calls"). Not
# in a build that records a profile, which is of each file on its own.
include(cmake/direct_calls.cmake)
if(BAND3_DIRECT_CALLS AND TARGET band3_recompiled AND NOT BAND3_PROFILE STREQUAL "record")
    band3_direct_calls(band3 band3_recompiled ${CMAKE_CURRENT_SOURCE_DIR}/generated)
    # code for plain x86-64 (above), which the linker would otherwise inline
    # into code for the processors being checked for
    set_property(SOURCE src/cpu_check.cpp src/cpu_check_startup.cpp
        APPEND PROPERTY COMPILE_OPTIONS -fno-lto)
endif()

target_link_libraries(band3 PRIVATE ${CMAKE_DL_LIBS})

# SDL3, which the SDK ships as a shared library and no longer links through its
# own targets (band3 uses it for audio capture, the native renderer and input)
find_package(SDL3 CONFIG REQUIRED)
target_link_libraries(band3 PRIVATE SDL3::SDL3-shared)

# band3's Last.fm API account (last.fm/api/account/create), for scrobbling
# (src/Net/scrobble.cpp); kept out of the repository and given at configure
# time, as -D or as environment variables of the same names (the nightly's come
# from the repository's Actions secrets). Left empty, Last.fm scrobbling says it
# isn't configured.
set(BAND3_LASTFM_API_KEY "" CACHE STRING "band3's Last.fm API key")
set(BAND3_LASTFM_API_SECRET "" CACHE STRING "band3's Last.fm API shared secret")
set(band3_lastfm_key "${BAND3_LASTFM_API_KEY}")
set(band3_lastfm_secret "${BAND3_LASTFM_API_SECRET}")
if(band3_lastfm_key STREQUAL "" AND DEFINED ENV{BAND3_LASTFM_API_KEY})
    set(band3_lastfm_key "$ENV{BAND3_LASTFM_API_KEY}")
endif()
if(band3_lastfm_secret STREQUAL "" AND DEFINED ENV{BAND3_LASTFM_API_SECRET})
    set(band3_lastfm_secret "$ENV{BAND3_LASTFM_API_SECRET}")
endif()
if(band3_lastfm_key STREQUAL "" OR band3_lastfm_secret STREQUAL "")
    message(STATUS "band3: no Last.fm API key, so this build can't scrobble to Last.fm")
endif()
set_source_files_properties(src/Net/scrobble.cpp PROPERTIES COMPILE_DEFINITIONS
    "BAND3_LASTFM_API_KEY=\"${band3_lastfm_key}\";BAND3_LASTFM_API_SECRET=\"${band3_lastfm_secret}\"")

# the update check (src/Net/update_check.h): a nightly's build is named by its
# preset, which the nightly workflow passes, and checks the repository it's
# released from: GITHUB_REPOSITORY in Actions, else origin's owner/name. A
# build without BAND3_UPDATE_BUILD never checks.
set(BAND3_UPDATE_BUILD "" CACHE STRING
    "the nightly's build name (its preset), for the update check; empty for none")
set(BAND3_UPDATE_REPO "" CACHE STRING
    "owner/name of the repository whose nightlies the update check looks for")
set(band3_update_repo "${BAND3_UPDATE_REPO}")
if(NOT BAND3_UPDATE_BUILD STREQUAL "" AND band3_update_repo STREQUAL "")
    if(DEFINED ENV{GITHUB_REPOSITORY})
        set(band3_update_repo "$ENV{GITHUB_REPOSITORY}")
    else()
        find_package(Git QUIET)
        if(GIT_EXECUTABLE)
            execute_process(COMMAND "${GIT_EXECUTABLE}" remote get-url origin
                            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                            OUTPUT_VARIABLE origin OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
            # https://github.com/owner/name(.git) or git@github.com:owner/name(.git)
            if(origin MATCHES "github\\.com[:/]([^/]+/[^/]+)$")
                string(REGEX REPLACE "\\.git$" "" band3_update_repo "${CMAKE_MATCH_1}")
            endif()
        endif()
    endif()
    if(band3_update_repo STREQUAL "")
        message(WARNING "band3: BAND3_UPDATE_BUILD is set but no repository was found, so "
                        "this build won't check for updates (set BAND3_UPDATE_REPO)")
    endif()
endif()
if(NOT BAND3_UPDATE_BUILD STREQUAL "" AND NOT band3_update_repo STREQUAL "")
    message(STATUS "band3: checks ${band3_update_repo}'s nightlies for ${BAND3_UPDATE_BUILD} updates")
    set_source_files_properties(src/Net/update_check.cpp PROPERTIES COMPILE_DEFINITIONS
        "BAND3_UPDATE_BUILD=\"${BAND3_UPDATE_BUILD}\";BAND3_UPDATE_REPO=\"${band3_update_repo}\"")
endif()
if(UNIX AND NOT APPLE)
    # only the SDK's overrides and C++ names exported: not the guest functions
    # named as a C library's (cmake/linux_exports.map)
    if(ANDROID)
        set(BAND3_EXPORTS ${CMAKE_CURRENT_SOURCE_DIR}/cmake/android_exports.map)
    else()
        set(BAND3_EXPORTS ${CMAKE_CURRENT_SOURCE_DIR}/cmake/linux_exports.map)
    endif()
    target_link_options(band3 PRIVATE "LINKER:--version-script=${BAND3_EXPORTS}")
    set_property(TARGET band3 APPEND PROPERTY LINK_DEPENDS ${BAND3_EXPORTS})
endif()

# dlopen, for libpipewire (src/Audio/pw_audio.cpp; its headers come from
# cmake/pipewire.cmake)
if(UNIX AND NOT APPLE)
    target_link_libraries(band3 PRIVATE ${CMAKE_DL_LIBS})
endif()

# UDP sockets for the RB3E network events (src/Net/events.cpp)
if(WIN32)
    target_link_libraries(band3 PRIVATE ws2_32)
    # the device list and WinUSB, for dongles on Zadig's drivers
    # (src/Input/usb_driver_check_windows.cpp, winusb_instruments_windows.cpp)
    target_link_libraries(band3 PRIVATE setupapi cfgmgr32 winusb)
    # symbol map, to resolve the frames src/crash_trace.cpp logs
    target_link_options(band3 PRIVATE "LINKER:/MAP:${CMAKE_BINARY_DIR}/band3.map")
    # band3.pdb with the public symbols (nothing is compiled with debug info),
    # for WinDbg to name the frames in crash_trace.cpp's minidumps; /DEBUG
    # would otherwise turn off the /OPT:REF and /OPT:ICF a release link has
    target_link_options(band3 PRIVATE "LINKER:/DEBUG" "LINKER:/OPT:REF" "LINKER:/OPT:ICF")
endif()

# Wi-Fi Direct (WinRT) and the adapters' addresses, for the Windows hotspot
# (src/Lights/wifi_direct_network.cpp)
if(WIN32)
    target_link_libraries(band3 PRIVATE windowsapp iphlpapi)
endif()

# Media Foundation, which decodes music videos without FFmpeg (src/Video/video_decoder_mf.cpp)
if(WIN32)
    target_link_libraries(band3 PRIVATE mfplat mfreadwrite mfuuid)
endif()

# the GPU performance counters and the process's memory, for the FPS
# counter's computer lines (src/resource_stats.cpp)
if(WIN32)
    target_link_libraries(band3 PRIVATE pdh psapi)
endif()

# band3's own presentation with its graphics driver (src/Render/v011/present_d3d12.cpp)
# and Dear ImGui's DX12 backend for the overlays (src/ThirdParty/imgui_backends)
if(WIN32)
    target_link_libraries(band3 PRIVATE d3d12 dxgi d3dcompiler)
endif()

# definitions, third-party and generated headers src/ compiles against,
# shared with the CI compile check (tools/compile_check)
include(cmake/band3_compile_setup.cmake)
band3_setup_compile(band3 ${CMAKE_CURRENT_SOURCE_DIR})

# the app itself: out/build/<preset>/band3_android/band3_android.apk
if(ANDROID)
    # after the SDK's own step, which copies its libraries beside band3's: the
    # app packs those copies. It takes SDL's and the C++ library from where they
    # were built, so theirs are listed after, which replaces them
    set(band3_libcxx "${CMAKE_SYSROOT}/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/libc++_shared.so")
    add_custom_command(TARGET band3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DSTRIP=${CMAKE_STRIP}" "-DLIB_DIR=$<TARGET_FILE_DIR:band3>"
            "-DBAND3=$<TARGET_FILE:band3>" "-DSYMBOLS=${CMAKE_CURRENT_BINARY_DIR}/symbols/libband3.so"
            "-DEXTRA=${band3_libcxx}" -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/android_strip.cmake
        VERBATIM)
    set_property(TARGET band3 APPEND PROPERTY LINK_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/android_strip.cmake)
    set_property(TARGET band3 APPEND PROPERTY REXGLUE_RUNTIME_FILES
        "$<TARGET_FILE_DIR:band3>/libc++_shared.so")
    rexglue_add_android_apk(band3_android
        TARGET band3
        PACKAGE io.github.idio_sync.slopband3
        LABEL "slopband3")
endif()

# tests of band3 code that needs the SDK (tests/sdk), built only on request
set(BAND3_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
add_subdirectory(tests/sdk EXCLUDE_FROM_ALL)
