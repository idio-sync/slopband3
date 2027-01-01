# Profile-guided optimization. Include before the targets it's for: it sets the
# directory's compile options.
#
# profiles/band3.proftext counts how often each piece of the recompiled game and
# of band3 ran while tools/record_profile.py played. The compiler lays the code
# out and inlines for that. A function the profile doesn't have, or that has
# changed since it was recorded, is compiled as without a profile.
#
# The profile is kept as text, which every LLVM version reads; llvm-profdata
# makes the form this compiler reads from it.

include("${CMAKE_CURRENT_LIST_DIR}/profile_names.cmake")

set(BAND3_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/profiles/band3.proftext" CACHE STRING
    "The profile to optimize for, off, or record: a band3 that writes one")

# file-local functions named with their source's name, not its whole path, which
# differs from computer to computer
set(band3_profile_names "SHELL:-mllvm -static-func-full-module-prefix=false")

if(BAND3_PROFILE STREQUAL "record")
    # writes the profile as it quits (src/exit_now.cpp)
    add_compile_options(-fprofile-generate ${band3_profile_names})
    add_link_options(-fprofile-generate)
    add_compile_definitions(BAND3_PROFILE_RECORD)
    message(STATUS "band3: records a profile (tools/record_profile.py)")
elseif(BAND3_PROFILE AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    if(NOT EXISTS "${BAND3_PROFILE}")
        message(FATAL_ERROR "BAND3_PROFILE: no profile at ${BAND3_PROFILE}")
    endif()

    # the compiler's own: another version's may write a form it can't read
    get_filename_component(band3_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    string(REGEX MATCH "^[0-9]+" band3_clang_major "${CMAKE_CXX_COMPILER_VERSION}")
    find_program(BAND3_LLVM_PROFDATA
        NAMES llvm-profdata-${band3_clang_major} llvm-profdata
        HINTS "${band3_compiler_dir}" "/usr/lib/llvm-${band3_clang_major}/bin")

    set(band3_profdata "")
    if(BAND3_LLVM_PROFDATA)
        # the name follows the contents, so that a new profile recompiles; and what
        # its names for this folder are made from (profile_names.cmake)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BAND3_PROFILE}")
        file(SHA256 "${BAND3_PROFILE}" band3_profile_hash)
        if(WIN32)
            string(SHA256 band3_profile_hash "${band3_profile_hash} ${CMAKE_CURRENT_SOURCE_DIR} \
${CMAKE_CXX_COMPILER_VERSION} 1")
        endif()
        string(SUBSTRING "${band3_profile_hash}" 0 12 band3_profile_hash)
        set(band3_profdata "${CMAKE_CURRENT_BINARY_DIR}/band3-${band3_profile_hash}.profdata")
        if(NOT EXISTS "${band3_profdata}")
            set(band3_profile_here "${BAND3_PROFILE}")
            if(WIN32)
                set(band3_profile_here "${CMAKE_CURRENT_BINARY_DIR}/band3.proftext")
                band3_profile_for_folder("${BAND3_PROFILE}" "${band3_profile_here}"
                    "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles")
            endif()
            execute_process(
                COMMAND "${BAND3_LLVM_PROFDATA}" merge -o "${band3_profdata}" "${band3_profile_here}"
                RESULT_VARIABLE band3_profdata_result ERROR_VARIABLE band3_profdata_error)
            if(NOT band3_profdata_result EQUAL 0)
                file(REMOVE "${band3_profdata}")
                set(band3_profdata "")
                message(WARNING "band3: compiled without its profile, which "
                                "${BAND3_LLVM_PROFDATA} can't read: ${band3_profdata_error}")
            endif()
        endif()
    else()
        message(WARNING "band3: compiled without its profile, so a little slower: no "
                        "llvm-profdata found for clang ${CMAKE_CXX_COMPILER_VERSION} "
                        "(BAND3_LLVM_PROFDATA names it; BAND3_PROFILE=off does without)")
    endif()
    if(band3_profdata)
        include(CheckCXXSourceCompiles)
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        set(CMAKE_REQUIRED_FLAGS "\"-fprofile-use=${band3_profdata}\"")
        check_cxx_source_compiles("int band3_probe() { return 0; }"
            BAND3_PROFILE_READS_${band3_profile_hash})
        unset(CMAKE_REQUIRED_FLAGS)
        unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
        if(NOT BAND3_PROFILE_READS_${band3_profile_hash})
            # so that the next configure tries again
            unset(BAND3_PROFILE_READS_${band3_profile_hash} CACHE)
            file(REMOVE "${band3_profdata}")
            set(band3_profdata "")
            message(WARNING "band3: compiled without its profile, so a little slower: the "
                            "compiler can't read what ${BAND3_LLVM_PROFDATA} makes of it")
        endif()
    endif()
    if(band3_profdata)
        add_compile_options("-fprofile-use=${band3_profdata}" ${band3_profile_names}
            -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled)
        message(STATUS "band3: optimized for the profile ${BAND3_PROFILE}")
    endif()
endif()
