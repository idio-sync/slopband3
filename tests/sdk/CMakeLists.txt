# band3's tests that need the ReXGlue SDK: the settings compatibility layer
# (src/sdk_compat). Part of the main build, left out of the default target:
#
#   cmake --build out/build/win-amd64-release --target band3_sdk_tests
#   out/build/win-amd64-release/tests/sdk/band3_sdk_tests

add_executable(band3_sdk_tests
    main.cpp
    cvar_compat_test.cpp
    pad_convert_test.cpp
    legacy_adapter_test.cpp
    merged_directory_test.cpp
    imgui_dialog_test.cpp
    bind_table_test.cpp
    game_input_block_test.cpp
    key_names_sdk_test.cpp
    sdk_settings_owned_test.cpp
    stfs_provider_test.cpp
    game_source_provider_test.cpp
    ${BAND3_ROOT}/src/Launcher/key_names.cpp
    ${BAND3_ROOT}/src/Launcher/sdk_overlays.cpp
    ${BAND3_ROOT}/src/Render/v011/resolution_scale.cpp
    ${BAND3_ROOT}/src/sdk_compat/cvar.cpp
    ${BAND3_ROOT}/src/paths.cpp
    ${BAND3_ROOT}/src/Launcher/bind_table.cpp
    ${BAND3_ROOT}/src/Input/v011/game_input_block.cpp
    ${BAND3_ROOT}/src/sdk_compat/ui_host.cpp
    ${BAND3_ROOT}/src/Content/merged_directory.cpp
    ${BAND3_ROOT}/src/Content/stfs_provider.cpp
    ${BAND3_ROOT}/src/Content/stfs_reader.cpp
    ${BAND3_ROOT}/src/Content/game_source_provider.cpp
    ${BAND3_ROOT}/src/Content/game_source.cpp
    ${BAND3_ROOT}/src/Content/disc_image.cpp
    ${BAND3_ROOT}/src/Input/v011/pad_convert.cpp
    ${BAND3_ROOT}/src/Input/v011/legacy_adapter.cpp
)
target_include_directories(band3_sdk_tests PRIVATE
    ${BAND3_ROOT}
    ${BAND3_ROOT}/tests/ThirdParty
)
# the v0.10 stand-ins band3's drivers are written against
target_include_directories(band3_sdk_tests AFTER PRIVATE ${BAND3_ROOT}/src/sdk_compat/v010)
target_link_libraries(band3_sdk_tests PRIVATE rex::base)
# the SDK's compile and link settings, and its host allocator: strings and
# vectors cross into the SDK's DLLs, which allocate through it, so the test's
# operator new and delete must be the same ones band3.exe gets
rexglue_apply_target_settings(band3_sdk_tests)
rexglue_link_host_allocator(band3_sdk_tests)
# the SDK's DLLs beside the test, which finds them at start
if(WIN32)
    add_custom_command(TARGET band3_sdk_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:band3_sdk_tests>
                $<TARGET_FILE_DIR:band3_sdk_tests>
        COMMAND_EXPAND_LISTS)
endif()
