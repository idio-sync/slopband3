# The profile's names of functions in unnamed namespaces, for this folder.
#
# On Windows clang names what's in an unnamed namespace by a hash of its source's
# path (?A0x31C4428B), so a profile recorded in one folder would match none of it
# in another. profiles/band3.proftext has the source in its place
# (?A0x{src/Render/gpu_view.cpp}; tools/record_profile.py puts it there), and
# band3_profile_for_folder writes a profile with this folder's hashes. The compiler
# is asked for each, as how it makes them is its own business.
#
#   band3_profile_for_folder(<profile> <written> <scratch folder>)
#
# A source that's gone, or one the compiler gives no hash for, is left as it is:
# the profile then has names nothing matches.

function(band3_profile_for_folder profile written scratch)
    file(READ "${profile}" text)
    string(REGEX MATCHALL "\\?A0x{[^}\n]*}" sources "${text}")
    list(REMOVE_DUPLICATES sources)
    # what any source is taken to hold, the file itself being there already
    file(WRITE "${scratch}/unnamed.cpp"
        "namespace { __declspec(noinline) void F() { __debugbreak(); } }\nvoid G() { F(); }\n")

    set(found 0)
    set(missing "")
    set(commands "")
    set(batch "")
    list(LENGTH sources left)
    foreach(source IN LISTS sources)
        string(REGEX REPLACE "^\\?A0x{(.*)}$" "\\1" source "${source}")
        math(EXPR left "${left} - 1")
        # as CMake gives the compiler its sources
        set(path "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
        if(EXISTS "${path}")
            list(LENGTH batch n)
            # in a file, as ; would part the argument
            file(WRITE "${scratch}/unnamed${n}.rsp"
                "-S -o \"${scratch}/unnamed${n}.s\" -Xclang -remap-file "
                "-Xclang \"${path};${scratch}/unnamed.cpp\" \"${path}\"")
            file(REMOVE "${scratch}/unnamed${n}.s")
            list(APPEND commands COMMAND "${CMAKE_CXX_COMPILER}" "@${scratch}/unnamed${n}.rsp")
            list(APPEND batch "${source}")
        else()
            list(APPEND missing "${source}")
        endif()
        # some at a time: execute_process runs its commands together
        list(LENGTH batch n)
        if(n EQUAL 16 OR (left EQUAL 0 AND n GREATER 0))
            execute_process(${commands} OUTPUT_QUIET ERROR_QUIET)
            set(i 0)
            foreach(name IN LISTS batch)
                set(hash "")
                if(EXISTS "${scratch}/unnamed${i}.s")
                    file(STRINGS "${scratch}/unnamed${i}.s" line REGEX "\\?A0x[0-9A-F]+@" LIMIT_COUNT 1)
                    if(line MATCHES "\\?A0x([0-9A-F]+)@")
                        set(hash "${CMAKE_MATCH_1}")
                    endif()
                endif()
                if(hash)
                    string(REPLACE "?A0x{${name}}" "?A0x${hash}" text "${text}")
                    math(EXPR found "${found} + 1")
                else()
                    list(APPEND missing "${name}")
                endif()
                math(EXPR i "${i} + 1")
            endforeach()
            set(commands "")
            set(batch "")
        endif()
    endforeach()
    file(WRITE "${written}" "${text}")
    message(STATUS "band3: the profile's unnamed namespaces are of ${found} sources here")
    if(missing)
        list(JOIN missing ", " missing)
        message(STATUS "band3: without a profile for the unnamed namespaces of ${missing}")
    endif()
endfunction()
