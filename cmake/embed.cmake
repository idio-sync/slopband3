# Files compiled into band3 as byte arrays: the launcher's fonts
# (src/ThirdParty/montserrat), which the release zip doesn't carry beside the
# executable. Each becomes a header in the build folder,
#   inline constexpr unsigned char <name>[] = {...};
# made again when its file changes (embed_file_write.cmake).

# Call from the directory that adds the target's sources.
function(band3_embed_file target input name)
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/embedded")
    set(out "${dir}/${name}.h")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} "-DIN=${input}" "-DOUT=${out}" "-DNAME=${name}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/embed_file_write.cmake"
        DEPENDS "${input}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/embed_file_write.cmake"
        COMMENT "Embedding ${name}"
        VERBATIM)
    # a source of the target, so it's made before what includes it compiles
    target_sources(${target} PRIVATE "${out}")
    target_include_directories(${target} PRIVATE "${dir}")
endfunction()

# Text compiled into band3 as a std::string_view: the web server's library page
# (web/library.html), which band3-bot's build takes from the same file. The
# header, made again when the file changes (embed_text_write.cmake), holds
#   namespace <namespace> { inline constexpr std::string_view <name> = R"<delim>(...)<delim>"; }
# with line endings as LF, whatever the checkout has. A raw string this long is
# fine for clang and GCC, not for MSVC (the unit tests), so only band3 takes it.
function(band3_embed_text target input header namespace name delim)
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/embedded")
    set(out "${dir}/${header}")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} "-DIN=${input}" "-DOUT=${out}" "-DNAMESPACE=${namespace}"
            "-DNAME=${name}" "-DDELIM=${delim}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/embed_text_write.cmake"
        DEPENDS "${input}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/embed_text_write.cmake"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/embed_text.h.in"
        COMMENT "Embedding ${header}"
        VERBATIM)
    target_sources(${target} PRIVATE "${out}")
    target_include_directories(${target} PRIVATE "${dir}")
endfunction()
