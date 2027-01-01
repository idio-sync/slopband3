# Stops the build when something replaces a function of the game that the
# generated code calls directly, which would go past the replacement: for each
# one not in hooked.txt, its weak name and the function itself have to be at the
# same address.
# -DMAP= the link map, -DREGISTER= the generated source that registers every
# function, -DHOOKED= hooked.txt, -DEXE= band3, deleted so that the next build
# links and checks it again

file(STRINGS "${REGISTER}" functions REGEX "SetFunction\\(0x[0-9A-F]+, ")
list(TRANSFORM functions REPLACE "^.*SetFunction\\(0x[0-9A-F]+, ([A-Za-z0-9_]+)\\).*$" "\\1")
list(REMOVE_DUPLICATES functions)
list(LENGTH functions total)
file(STRINGS "${HOOKED}" hooked)
list(REMOVE_ITEM functions ${hooked})
# the SDK's, which are always called by their weak name
list(FILTER functions EXCLUDE REGEX "^(__imp__|rexshim_)")

# "name address" of the functions themselves, and of every symbol: lld's map for
# Windows has "section:offset name address", for Linux "address address size align name"
file(STRINGS "${MAP}" symbols REGEX "^ [0-9a-f]+:[0-9a-f]+ +[A-Za-z_][A-Za-z0-9_]* +[0-9a-f]+ ")
list(TRANSFORM symbols REPLACE "^ [0-9a-f]+:[0-9a-f]+ +([A-Za-z0-9_]+) +([0-9a-f]+) .*$" "\\1 \\2")
if(NOT symbols)
    file(STRINGS "${MAP}" symbols REGEX "^ *[0-9a-f]+ +[0-9a-f]+ +[0-9a-f]+ +[0-9]+ +[A-Za-z_][A-Za-z0-9_]*$")
    list(TRANSFORM symbols REPLACE "^ *([0-9a-f]+) .* ([A-Za-z0-9_]+)$" "\\2 \\1")
endif()
set(selves ${symbols})
list(FILTER selves INCLUDE REGEX "^__imp__")
list(TRANSFORM selves REPLACE "^__imp__" "")

# the ones where both are the same, then the functions that isn't so for
set(others ${selves})
list(REMOVE_ITEM others ${symbols})
set(same ${selves})
if(others)
    list(REMOVE_ITEM same ${others})
endif()
list(TRANSFORM same REPLACE " .*$" "")
set(replaced ${functions})
if(same)
    list(REMOVE_ITEM replaced ${same})
endif()

list(LENGTH replaced count)
if(total EQUAL 0 OR count GREATER 0)
    file(REMOVE "${EXE}")
    list(SUBLIST replaced 0 20 some)
    string(REPLACE ";" "\n  " some "${some}")
    message(FATAL_ERROR
        "band3: ${count} of the game's ${total} functions are replaced, or missing from the link "
        "map, but called directly:\n  ${some}\n"
        "A hook has to start its line with a macro in capitals that names the function, such as "
        "extern \"C\" REX_FUNC(<function>), for cmake/direct_calls_lists.cmake to "
        "find it. A function named as one of Windows' or the C library's needs another name in "
        "band3_functions.toml. -DBAND3_DIRECT_CALLS=OFF builds without direct calls.")
endif()
