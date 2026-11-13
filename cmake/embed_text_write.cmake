# Writes IN's text to OUT as a raw string named NAME in NAMESPACE (embed.cmake),
# CRLFs made LF so the bytes are the same on every checkout.
file(READ "${IN}" text)
string(REPLACE "\r\n" "\n" text "${text}")
# the raw string would end early
string(FIND "${text}" ")${DELIM}\"" at)
if(NOT at EQUAL -1)
    message(FATAL_ERROR "${IN} has )${DELIM}\" in it, which ends its raw string")
endif()
get_filename_component(file "${IN}" NAME)
# through configure_file (embed_text.h.in is only its @BAND3_EMBED_TEXT@), as
# file(WRITE) writes CRLFs on Windows, and in the raw string they'd be the text's
string(CONCAT BAND3_EMBED_TEXT
    "// ${file}, embedded by cmake/embed.cmake; don't edit\n"
    "#pragma once\n"
    "#include <string_view>\n"
    "namespace ${NAMESPACE} {\n"
    "inline constexpr std::string_view ${NAME} = R\"${DELIM}(${text})${DELIM}\";\n"
    "}\n")
configure_file("${CMAKE_CURRENT_LIST_DIR}/embed_text.h.in" "${OUT}" @ONLY NEWLINE_STYLE UNIX)
