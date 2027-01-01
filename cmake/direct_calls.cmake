# Direct calls between the recompiled game's functions, and link-time
# optimization, which then inlines them (docs/building.md, "Direct calls").
#
# The generated code calls every function by a weak name, so that a hook in src
# can replace any of them; the compiler can't inline a function that may be
# replaced. Here the calls to the functions no hook replaces name the function
# itself. Which ones are hooked is read from src as part of the build, a list
# for each generated source, so a new hook recompiles only what calls it. After
# linking, the link map is checked for a hook the lists don't have, which the
# direct calls would go past.

string(TOLOWER "${CMAKE_BUILD_TYPE}" band3_build_type)
set(band3_direct_calls_default OFF)
if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" AND band3_build_type STREQUAL "release"
        AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(band3_direct_calls_default ON)
endif()
option(BAND3_DIRECT_CALLS
    "Call the game's unhooked functions directly and optimize at link time (Windows x86-64)"
    ${band3_direct_calls_default})

# band3_direct_calls(<target> <target of the generated code> <generated folder> <sources>...)
# after rexglue_setup_target, which clears the generated sources' options
function(band3_direct_calls target recompiled generated_dir)
    if(NOT WIN32)
        message(FATAL_ERROR "BAND3_DIRECT_CALLS: only Windows' link map can be checked for hooks")
    endif()
    set(dir "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
    set(out "${CMAKE_CURRENT_BINARY_DIR}/direct_calls")
    get_target_property(generated ${recompiled} SOURCES)
    list(FILTER generated INCLUDE REGEX "_recomp\\.[0-9]+\\.cpp$")

    set(lists "")
    foreach(source IN LISTS generated)
        get_filename_component(name "${source}" NAME_WLE)
        list(APPEND lists "${out}/${name}.h")
        # after the precompiled header, whose macros it replaces
        set_property(SOURCE "${source}" APPEND PROPERTY COMPILE_OPTIONS
            "--include=${out}/${name}.h")
    endforeach()

    file(GLOB_RECURSE hook_sources CONFIGURE_DEPENDS src/*.cpp src/*.c src/*.h)
    add_custom_command(
        OUTPUT "${out}/lists.stamp"
        BYPRODUCTS ${lists} "${out}/hooked.txt"
        COMMAND ${CMAKE_COMMAND} "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/src"
                "-DGENERATED=${generated_dir}" "-DOUT=${out}"
                "-DMACROS=${dir}/direct_calls.h" -P "${dir}/direct_calls_lists.cmake"
        DEPENDS ${hook_sources} ${generated} "${dir}/direct_calls_lists.cmake"
        COMMENT "Listing the game functions band3 hooks"
        VERBATIM)
    add_custom_target(${target}_direct_calls DEPENDS "${out}/lists.stamp")
    add_dependencies(${target}_direct_calls ${target}_codegen)
    add_dependencies(${recompiled} ${target}_direct_calls)

    foreach(each IN ITEMS ${target} ${recompiled})
        target_compile_options(${each} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:-flto=thin>")
    endforeach()
    target_link_options(${target} PRIVATE -flto=thin "LINKER:/opt:lldlto=3"
        "LINKER:/lldltocache:${CMAKE_CURRENT_BINARY_DIR}/lto_cache")

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DMAP=${CMAKE_BINARY_DIR}/${target}.map"
                "-DREGISTER=${generated_dir}/${target}_register.cpp"
                "-DHOOKED=${out}/hooked.txt" "-DEXE=$<TARGET_FILE:${target}>"
                -P "${dir}/direct_calls_check.cmake"
        VERBATIM)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${dir}/direct_calls_check.cmake")
    message(STATUS "band3: direct calls and link-time optimization")
endfunction()
