# projectM (libprojectM-4, LGPL 2.1), which plays MilkDrop presets for the
# visualizer's milkdrop style (src/Video/milkdrop.h). band3 loads it at run
# time (src/Video/projectm_api.h) and declares the few functions it calls
# itself, so nothing is built against it: this only puts the library beside
# the target, from deps/projectm-<version>-band3-win64.zip or
# deps/projectm-<version>-band3-linux-amd64.zip (tools/build_projectm.sh),
# unpacked into the build folder, or the folder -DBAND3_PROJECTM_ROOT names
# (its bin/ or lib/). Its license goes beside it too, for tools/package.py's
# licenses/projectm.txt.
#
# Without the zip (other platforms), band3 looks for the system's
# libprojectM-4 at run time, and without that the milkdrop style shows the
# warp instead. -DBAND3_PROJECTM=OFF leaves it out.

option(BAND3_PROJECTM "Put projectM beside band3, for the MilkDrop visualizer" ON)
set(BAND3_PROJECTM_ROOT "" CACHE PATH
    "A projectM shared build (bin/ or lib/) to use instead of deps/' zip")

set(BAND3_PROJECTM_VERSION "4.2.0-9e26f5b")
if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set(BAND3_PROJECTM_ZIP
        "${CMAKE_CURRENT_LIST_DIR}/../deps/projectm-${BAND3_PROJECTM_VERSION}-band3-win64.zip")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set(BAND3_PROJECTM_ZIP
        "${CMAKE_CURRENT_LIST_DIR}/../deps/projectm-${BAND3_PROJECTM_VERSION}-band3-linux-amd64.zip")
else()
    set(BAND3_PROJECTM_ZIP "")
endif()

# BAND3_PROJECTM_ROOT, or the zip unpacked (again when it changes); empty without
function(band3_projectm_root out)
    if(BAND3_PROJECTM_ROOT)
        set(${out} "${BAND3_PROJECTM_ROOT}" PARENT_SCOPE)
        return()
    endif()
    if(NOT BAND3_PROJECTM_ZIP OR NOT EXISTS "${BAND3_PROJECTM_ZIP}")
        set(${out} "" PARENT_SCOPE)
        return()
    endif()
    get_filename_component(name "${BAND3_PROJECTM_ZIP}" NAME_WLE)
    set(dir "${CMAKE_BINARY_DIR}/projectm")
    file(SHA256 "${BAND3_PROJECTM_ZIP}" hash)
    set(old "")
    if(EXISTS "${dir}/${name}.sha256" AND EXISTS "${dir}/${name}")
        file(READ "${dir}/${name}.sha256" old)
    endif()
    if(NOT old STREQUAL hash)
        file(REMOVE_RECURSE "${dir}/${name}")
        file(ARCHIVE_EXTRACT INPUT "${BAND3_PROJECTM_ZIP}" DESTINATION "${dir}")
        file(WRITE "${dir}/${name}.sha256" "${hash}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BAND3_PROJECTM_ZIP}")
    set(${out} "${dir}/${name}" PARENT_SCOPE)
endfunction()

function(band3_setup_projectm target)
    if(NOT BAND3_PROJECTM)
        return()
    endif()
    # an object library (tools/compile_check) only compiles: nothing to copy
    get_target_property(type ${target} TYPE)
    if(type STREQUAL "OBJECT_LIBRARY")
        return()
    endif()
    if(NOT WIN32)
        target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS})  # dlopen
    endif()
    band3_projectm_root(root)
    if(NOT root)
        return()
    endif()
    file(GLOB libs "${root}/bin/libprojectM-4.dll" "${root}/bin/projectM-4.dll"
                   "${root}/lib/libprojectM-4.so.4")
    if(NOT libs)
        message(WARNING "${root} has no libprojectM-4, so the MilkDrop visualizer needs the system's")
        return()
    endif()
    foreach(lib ${libs})
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${lib}" $<TARGET_FILE_DIR:${target}>)
    endforeach()
    set(license "")
    foreach(part LICENSE.txt COPYING.LGPLv2.1)
        if(EXISTS "${root}/${part}")
            file(READ "${root}/${part}" text)
            string(APPEND license "${text}

")
        endif()
    endforeach()
    if(license)
        file(WRITE "${CMAKE_BINARY_DIR}/projectm-license.txt" "${license}")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_BINARY_DIR}/projectm-license.txt" $<TARGET_FILE_DIR:${target}>)
    endif()
endfunction()
