# Run after an Android link (cmake -P, from CMakeLists.txt): strips the symbols
# of the libraries the app packs, all of them in LIB_DIR, which come to 490 MB
# with them and 73 without. band3's own goes to SYMBOLS first, whole:
# tools/symbolize.py names a crash report's frames from it. What the libraries
# export for each other, their unwind tables (a crash report's stack) and their
# build ids stay in them.
#
#   STRIP    the NDK's llvm-strip
#   LIB_DIR  band3's build folder, with the SDK's libraries copied into it
#   BAND3    band3's library, just linked
#   SYMBOLS  where its unstripped copy goes
#   EXTRA    a library from elsewhere (the C++ one), stripped into LIB_DIR

function(strip_library from to)
    execute_process(COMMAND "${STRIP}" --strip-unneeded -o "${to}" "${from}"
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "couldn't strip ${from}")
    endif()
endfunction()

get_filename_component(symbols_dir "${SYMBOLS}" DIRECTORY)
file(MAKE_DIRECTORY "${symbols_dir}")
file(RENAME "${BAND3}" "${SYMBOLS}")
strip_library("${SYMBOLS}" "${BAND3}")

get_filename_component(extra_name "${EXTRA}" NAME)
strip_library("${EXTRA}" "${LIB_DIR}/${extra_name}")

file(GLOB libraries "${LIB_DIR}/lib*.so")
list(REMOVE_ITEM libraries "${BAND3}" "${LIB_DIR}/${extra_name}")
foreach(library IN LISTS libraries)
    strip_library("${library}" "${library}")
endforeach()
