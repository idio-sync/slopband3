# band3 - ReXGlue Recompiled Project
#
# This file is yours to edit. 'rexglue migrate' will NOT overwrite it.
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(band3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(generated/rexglue.cmake)

# Cross-compiling (cmake/toolchains/), the target SDK's rexglue can't run here:
# codegen runs the host's, whose C++ output is the same for every target.
# BAND3_HOST_REXGLUE names it; by default it's the host SDK in .rexglue-sdk.
if(CMAKE_CROSSCOMPILING AND TARGET rex::rexglue)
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

# rexglue.cmake compiles the generated code with asynchronous EH for guest SEH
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

if(WIN32)
    add_executable(band3 WIN32 ${BAND3_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/band3.rc)
else()
    add_executable(band3 ${BAND3_SOURCES})
endif()

rexglue_setup_target(band3 GPU_PLUGINS xenos)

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
    if(TARGET band3_recomp)
        target_compile_options(band3_recomp PRIVATE -mcmodel=small)
    endif()
endif()

target_link_libraries(band3 PRIVATE ${CMAKE_DL_LIBS})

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
# the SDK stages its runtime beside band3 on Windows and macOS only; Linux
# looks for it there too ($ORIGIN)
if(UNIX AND NOT APPLE)
    add_custom_command(TARGET band3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:rex::runtime>
                $<TARGET_FILE_DIR:band3>)
    # only the SDK's overrides and C++ names exported: not the guest functions
    # named as a C library's (cmake/linux_exports.map)
    set(BAND3_EXPORTS ${CMAKE_CURRENT_SOURCE_DIR}/cmake/linux_exports.map)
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

# definitions, third-party and generated headers src/ compiles against,
# shared with the CI compile check (tools/compile_check)
include(cmake/band3_compile_setup.cmake)
band3_setup_compile(band3 ${CMAKE_CURRENT_SOURCE_DIR})
