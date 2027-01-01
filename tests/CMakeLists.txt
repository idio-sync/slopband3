# band3 unit tests: the code that doesn't need the ReXGlue SDK or the game
# (instrument encoding and similar pure logic). Builds on its own:
#
#   cmake -S tests -B out/tests
#   cmake --build out/tests
#   ctest --test-dir out/tests --output-on-failure

cmake_minimum_required(VERSION 3.25)
project(band3_tests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(BAND3_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# The launcher's config writer needs toml++, but these tests don't need the
# ReXGlue SDK. Fetch the same header-only version shipped with the SDK.
include(FetchContent)
FetchContent_Declare(tomlplusplus
    URL https://codeload.github.com/marzer/tomlplusplus/tar.gz/refs/tags/v3.4.0
    URL_HASH SHA256=8517f65938a4faae9ccf8ebb36631a38c1cadfb5efa85d9a72e15b9e97d25155
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM
)
FetchContent_MakeAvailable(tomlplusplus)

# src/Launcher/key_names.cpp names ImGui's keys: imgui.h for its ImGuiKey enum
# alone (nothing of ImGui is built or linked), the version the SDK ships
FetchContent_Declare(imgui
    URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.92.5
    URL_HASH SHA256=0eb50fe9aeba1a51f96b5843c7f630a32ed2e9362d693c61b87e4fa870cf826d
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(imgui)

add_executable(band3_tests
    main.cpp
    bug_report_test.cpp
    instruments_test.cpp
    gpu_residency_test.cpp
    gpu_submit_test.cpp
    pipeline_cache_test.cpp
    gpu_instancing_test.cpp
    gpu_hoist_test.cpp
    vr_pose_test.cpp
    vr_hud_test.cpp
    vr_venue_test.cpp
    text_encoding_test.cpp
    vr_timing_test.cpp
    vr_teleport_test.cpp
    target_premake_test.cpp
    camera_cut_test.cpp
    guest_memory_file_test.cpp
    ps3_instruments_test.cpp
    ps4_instruments_test.cpp
    gip_instruments_test.cpp
    hid_capture_test.cpp
    gamepad_guitar_test.cpp
    midi_drums_test.cpp
    midi_guitar_test.cpp
    midi_keys_test.cpp
    midi_port_test.cpp
    restart_debounce_test.cpp
    driver_follow_test.cpp
    raw_gamma_test.cpp
    menu_shortcut_test.cpp
    mouse_cursor_test.cpp
    mouse_menus_test.cpp
    touch_play_test.cpp
    touch_pointer_test.cpp
    mouse_hover_test.cpp
    keyboard_search_test.cpp
    song_pause_test.cpp
    song_state_test.cpp
    usb_mic_test.cpp
    mic_fx_test.cpp
    game_status_test.cpp
    player_slots_test.cpp
    seat_table_test.cpp
    steam_pads_test.cpp
    steam_shortcuts_test.cpp
    steam_library_test.cpp
    xbox360_wireless_test.cpp
    character_list_test.cpp
    character_sections_test.cpp
    test_commands_test.cpp
    ui_round_trip_test.cpp
    test_inputs_test.cpp
    capture_file_test.cpp
    shade_model_test.cpp
    fur_test.cpp
    soft_raster_test.cpp
    char_inspect_test.cpp
    sample_model_test.cpp
    deferred_decode_test.cpp
    texture_cache_test.cpp
    deluxe_own_player_test.cpp
    bitmap_readback_test.cpp
    movie_planes_test.cpp
    music_video_test.cpp
    visualizer_test.cpp
    mogg_test.cpp
    mogg_crypt_test.cpp
    ark_archive_test.cpp
    video_fetch_test.cpp
    video_official_check_test.cpp
    video_search_test.cpp
    ytdlp_test.cpp
    ytmusic_test.cpp
    sync_align_test.cpp
    video_decoder_test.cpp
    frame_compose_test.cpp
    post_params_test.cpp
    post_model_test.cpp
    spot_model_test.cpp
    query_coverage_test.cpp
    present_model_test.cpp
    vblank_model_test.cpp
    song_memory_test.cpp
    music_readahead_test.cpp
    aspect_model_test.cpp
    http_request_test.cpp
    album_art_test.cpp
    milo_test.cpp
    song_pick_qr_test.cpp
    game_assets_test.cpp
    lyrics_test.cpp
    live_events_test.cpp
    paths_test.cpp
    song_cache_files_test.cpp
    loose_name_test.cpp
    milo_scene_paths_test.cpp
    package_scan_test.cpp
    package_list_test.cpp
    stfs_reader_test.cpp
    package_files_test.cpp
    game_overlay_paths_test.cpp
    enumerated_items_test.cpp
    open_ahead_test.cpp
    announce_batch_test.cpp
    quiet_wait_test.cpp
    legacy_options_test.cpp
    achievement_banners_test.cpp
    window_capture_test.cpp
    save_import_test.cpp
    content_import_test.cpp
    content_import_runtime_test.cpp
    content_import_rb3_test.cpp
    autochart_test.cpp
    clonehero_songs_test.cpp
    song_zip_test.cpp
    song_unpack_test.cpp
    drop_songs_test.cpp
    profiles_test.cpp
    calibration_presets_test.cpp
    json_test.cpp
    score_history_test.cpp
    rhythmverse_test.cpp
    download_records_test.cpp
    file_hosts_test.cpp
    song_inventory_test.cpp
    song_id_test.cpp
    song_id_list_test.cpp
    screen_list_test.cpp
    modifiers_test.cpp
    casual_timing_test.cpp
    open_tap_test.cpp
    two_lane_test.cpp
    blitz_test.cpp
    head_to_head_tug_test.cpp
    head_to_head_gauge_test.cpp
    head_to_head_gauge_look_test.cpp
    imported_venues_test.cpp
    imported_movies_test.cpp
    deluxe_settings_test.cpp
    imported_content_test.cpp
    classic_characters_test.cpp
    custom_character_names_test.cpp
    custom_character_lengths_test.cpp
    head_shape_test.cpp
    unbaked_ao_test.cpp
    classic_clothes_test.cpp
    classic_sounds_test.cpp
    mix_recorder_test.cpp
    mix_low_pass_test.cpp
    overshell_pc_menu_test.cpp
    main_hub_anim_test.cpp
    party_mode_test.cpp
    party_queue_test.cpp
    menu_lock_test.cpp
    autopilot_test.cpp
    party_api_test.cpp
    party_relay_test.cpp
    band_picks_test.cpp
    av_settings_menu_test.cpp
    speaker_output_test.cpp
    pc_text_test.cpp
    online_test.cpp
    discord_test.cpp
    liveless_rooms_protocol_test.cpp
    lan_play_protocol_test.cpp
    lan_clock_test.cpp
    song_requests_test.cpp
    liveless_rooms_client_test.cpp
    liveless_rooms_check_test.cpp
    song_names_test.cpp
    gocentral_check_test.cpp
    mqtt_protocol_test.cpp
    mqtt_client_test.cpp
    ha_entities_test.cpp
    ha_commands_test.cpp
    master_volume_test.cpp
    song_mix_test.cpp
    scrobble_test.cpp
    update_release_test.cpp
    deluxe_news_test.cpp
    update_install_test.cpp
    sha256_test.cpp
    zip_reader_test.cpp
    inflate_test.cpp
    update_apply_test.cpp
    update_notice_test.cpp
    port_mapping_protocol_test.cpp
    port_mapping_lifecycle_test.cpp
    native_socket_test.cpp
    frame_pacing_test.cpp
    frame_steps_test.cpp
    world_poll_test.cpp
    char_physics_test.cpp
    fast_clock_test.cpp
    proc_stats_test.cpp
    cpu_check_test.cpp
    xapo_params_test.cpp
    audio_idle_test.cpp
    voice_gc_test.cpp
    vorbis_mdct_test.cpp
    vorbis_codebook_test.cpp
    launcher_start_test.cpp
    launcher_ui_test.cpp
    launcher_settings_test.cpp
    settings_categories_test.cpp
    settings_rows_test.cpp
    onscreen_keyboard_test.cpp
    online_overlay_test.cpp
    fps_counter_test.cpp
    hub_model_test.cpp
    game_search_test.cpp
    game_source_test.cpp
    disc_image_test.cpp
    game_copy_test.cpp
    game_version_test.cpp
    tu5_xex_test.cpp
    version_job_test.cpp
    setup_model_test.cpp
    board_model_test.cpp
    setup_facts_test.cpp
    generated_rows_test.cpp
    key_names_test.cpp
    key_capture_test.cpp
    settings_reference_test.cpp
    config_file_test.cpp
    relaunch_test.cpp
    instrument_decode_test.cpp
    device_lists_test.cpp
    input_backend_test.cpp
    guitar_type_test.cpp
    xinput_caps_test.cpp
    usb_driver_check_test.cpp
    device_view_test.cpp
    dred_report_test.cpp
    crash_report_test.cpp
    issue_report_test.cpp
    sync_cp_test.cpp
    sync_gpu_test.cpp
    renderer_mode_test.cpp
    gpu_timing_model_test.cpp
    fsr_model_test.cpp
    stagekit_test.cpp
    pico_fleet_test.cpp
    kit_sender_test.cpp
    lights_view_test.cpp
    hotspot_plan_test.cpp
    hotspot_windows_plan_test.cpp
    heap_report_test.cpp
    missing_include_test.cpp
    groovy_test.cpp
    crt_layout_test.cpp
    gpu_clock_watch_test.cpp
    ${BAND3_ROOT}/src/cpu_check.cpp
    ${BAND3_ROOT}/src/Groovy/groovy_protocol.cpp
    ${BAND3_ROOT}/src/Groovy/crt_picture.cpp
    ${BAND3_ROOT}/src/Groovy/crt_audio.cpp
    ${BAND3_ROOT}/src/ThirdParty/lz4/lz4.c
    ${BAND3_ROOT}/src/Audio/mic_mapping_status.cpp
    ${BAND3_ROOT}/src/Audio/usb_mic.cpp
    ${BAND3_ROOT}/src/Audio/mic_fx.cpp
    ${BAND3_ROOT}/src/Audio/master_volume.cpp
    ${BAND3_ROOT}/src/Audio/song_mix.cpp
    ${BAND3_ROOT}/src/Audio/mix_recorder.cpp
    ${BAND3_ROOT}/src/Audio/mix_low_pass.cpp
    ${BAND3_ROOT}/src/Audio/vorbis_mdct.cpp
    ${BAND3_ROOT}/src/Audio/vorbis_codebook.cpp
    ${BAND3_ROOT}/src/Content/ark_archive.cpp
    ${BAND3_ROOT}/src/Content/package_scan.cpp
    ${BAND3_ROOT}/src/Content/header_cache.cpp
    ${BAND3_ROOT}/src/Content/package_list.cpp
    ${BAND3_ROOT}/src/Content/stfs_reader.cpp
    ${BAND3_ROOT}/src/Content/package_files.cpp
    ${BAND3_ROOT}/src/Content/game_overlay_paths.cpp
    ${BAND3_ROOT}/src/Content/game_source.cpp
    ${BAND3_ROOT}/src/Content/disc_image.cpp
    ${BAND3_ROOT}/src/Content/game_copy.cpp
    ${BAND3_ROOT}/src/Content/xex_identity.cpp
    ${BAND3_ROOT}/src/Content/archive_parts.cpp
    ${BAND3_ROOT}/src/Content/game_version.cpp
    ${BAND3_ROOT}/src/Content/version_install.cpp
    ${BAND3_ROOT}/src/Content/tu5_xex.cpp
    ${BAND3_ROOT}/src/Launcher/version_job.cpp
    ${BAND3_ROOT}/src/Launcher/ui/setup_model.cpp
    ${BAND3_ROOT}/src/Launcher/ui/board_model.cpp
    ${BAND3_ROOT}/src/Launcher/setup_facts.cpp
    ${BAND3_ROOT}/src/Content/enumerated_items.cpp
    ${BAND3_ROOT}/src/sdk_compat/legacy_options.cpp
    ${BAND3_ROOT}/src/Steam/shortcuts.cpp
    ${BAND3_ROOT}/src/Steam/artwork.cpp
    ${BAND3_ROOT}/src/Steam/steam_library.cpp
    ${BAND3_ROOT}/src/Game/achievement_banners.cpp
    ${BAND3_ROOT}/src/Test/window_capture_pixels.cpp
    ${BAND3_ROOT}/src/Content/save_import.cpp
    ${BAND3_ROOT}/src/Content/content_import.cpp
    ${BAND3_ROOT}/src/Content/content_import_runtime.cpp
    ${BAND3_ROOT}/src/Content/content_import_rb3.cpp
    ${BAND3_ROOT}/src/Content/autochart.cpp
    ${BAND3_ROOT}/src/Content/clonehero_songs.cpp
    ${BAND3_ROOT}/src/Content/song_zip.cpp
    ${BAND3_ROOT}/src/Content/drop_songs.cpp
    ${BAND3_ROOT}/src/Content/drop_messages.cpp
    ${BAND3_ROOT}/src/Content/profiles.cpp
    ${BAND3_ROOT}/src/Content/game_song_list.cpp
    ${BAND3_ROOT}/src/Content/character_list.cpp
    ${BAND3_ROOT}/src/Content/character_sections.cpp
    ${BAND3_ROOT}/src/Content/song_dta.cpp
    ${BAND3_ROOT}/src/Content/song_inventory.cpp
    ${BAND3_ROOT}/src/Game/calibration_presets.cpp
    ${BAND3_ROOT}/src/Game/deluxe_own_player.cpp
    ${BAND3_ROOT}/src/Game/deluxe_settings.cpp
    ${BAND3_ROOT}/src/Game/heap_report.cpp
    ${BAND3_ROOT}/src/Game/missing_include.cpp
    ${BAND3_ROOT}/src/Game/main_hub_anim.cpp
    ${BAND3_ROOT}/src/Game/overshell_pc_menu.cpp
    ${BAND3_ROOT}/src/Game/party_mode.cpp
    ${BAND3_ROOT}/src/Game/song_cache_files.cpp
    ${BAND3_ROOT}/src/Party/party_queue.cpp
    ${BAND3_ROOT}/src/Party/menu_lock.cpp
    ${BAND3_ROOT}/src/Party/autopilot.cpp
    ${BAND3_ROOT}/src/Party/band_picks.cpp
    ${BAND3_ROOT}/src/Party/party_api.cpp
    ${BAND3_ROOT}/src/Party/party_screen.cpp
    ${BAND3_ROOT}/src/Party/party_relay.cpp
    ${BAND3_ROOT}/src/Game/song_id.cpp
    ${BAND3_ROOT}/src/Game/song_id_list.cpp
    ${BAND3_ROOT}/src/Input/gamepad_guitar.cpp
    ${BAND3_ROOT}/src/Input/gip_instruments.cpp
    ${BAND3_ROOT}/src/Input/hid_capture.cpp
    ${BAND3_ROOT}/src/Input/hid_instrument_types.cpp
    ${BAND3_ROOT}/src/Input/instrument_kind.cpp
    ${BAND3_ROOT}/src/Input/guitar_type.cpp
    ${BAND3_ROOT}/src/Input/instruments.cpp
    ${BAND3_ROOT}/src/Input/joypad_lag_status.cpp
    ${BAND3_ROOT}/src/Input/keyboard_search.cpp
    ${BAND3_ROOT}/src/Input/menu_shortcut.cpp
    ${BAND3_ROOT}/src/Input/midi_drums.cpp
    ${BAND3_ROOT}/src/Input/midi_guitar.cpp
    ${BAND3_ROOT}/src/Input/midi_keys.cpp
    ${BAND3_ROOT}/src/Input/midi_port_select.cpp
    ${BAND3_ROOT}/src/Input/player_slots.cpp
    ${BAND3_ROOT}/src/Input/v011/seat_table.cpp
    ${BAND3_ROOT}/src/Input/steam_pads.cpp
    ${BAND3_ROOT}/src/Input/xbox360_wireless.cpp
    ${BAND3_ROOT}/src/Input/mouse_cursor.cpp
    ${BAND3_ROOT}/src/Input/mouse_hover.cpp
    ${BAND3_ROOT}/src/Input/mouse_menus.cpp
    ${BAND3_ROOT}/src/Input/touch_play.cpp
    ${BAND3_ROOT}/src/Input/touch_pointer.cpp
    ${BAND3_ROOT}/src/Input/ps3_instruments.cpp
    ${BAND3_ROOT}/src/Input/ps4_instruments.cpp
    ${BAND3_ROOT}/src/Input/song_pause.cpp
    ${BAND3_ROOT}/src/Input/song_state.cpp
    ${BAND3_ROOT}/src/Input/usb_driver_check.cpp
    ${BAND3_ROOT}/src/Input/xinput_caps.cpp
    ${BAND3_ROOT}/src/Launcher/config_file.cpp
    ${BAND3_ROOT}/src/Launcher/device_names.cpp
    ${BAND3_ROOT}/src/Launcher/device_view_model.cpp
    ${BAND3_ROOT}/src/Launcher/game_data_check.cpp
    ${BAND3_ROOT}/src/Launcher/game_search.cpp
    ${BAND3_ROOT}/src/Launcher/generated_rows.cpp
    ${BAND3_ROOT}/src/Launcher/key_names.cpp
    ${BAND3_ROOT}/src/Launcher/key_capture.cpp
    ${BAND3_ROOT}/src/Launcher/launcher_settings.cpp
    ${BAND3_ROOT}/src/Game/imported_content.cpp
    ${BAND3_ROOT}/src/Launcher/launcher_start.cpp
    ${BAND3_ROOT}/src/Launcher/ui/font_plan.cpp
    ${BAND3_ROOT}/src/Launcher/ui/motion.cpp
    ${BAND3_ROOT}/src/Launcher/ui/navigation.cpp
    ${BAND3_ROOT}/src/Launcher/ui/settings_rows.cpp
    ${BAND3_ROOT}/src/Launcher/ui/onscreen_keyboard.cpp
    ${BAND3_ROOT}/src/Launcher/ui/online_model.cpp
    ${BAND3_ROOT}/src/Launcher/ui/fps_counter_model.cpp
    ${BAND3_ROOT}/src/Launcher/ui/box.cpp
    ${BAND3_ROOT}/src/Launcher/ui/hub_model.cpp
    ${BAND3_ROOT}/src/Launcher/ui/skin_images.cpp
    ${BAND3_ROOT}/src/Launcher/settings_reference.cpp
    ${BAND3_ROOT}/src/Launcher/mic_level.cpp
    ${BAND3_ROOT}/src/Lights/hotspot_plan.cpp
    ${BAND3_ROOT}/src/Lights/hotspot_windows_plan.cpp
    ${BAND3_ROOT}/src/Lights/kit_sender.cpp
    ${BAND3_ROOT}/src/Lights/lights_view.cpp
    ${BAND3_ROOT}/src/Lights/pico_fleet.cpp
    ${BAND3_ROOT}/src/Lights/stagekit.cpp
    ${BAND3_ROOT}/src/Video/child_process.cpp
    ${BAND3_ROOT}/src/Video/mogg.cpp
    ${BAND3_ROOT}/src/Video/mogg_crypt.cpp
    ${BAND3_ROOT}/src/ThirdParty/tinyaes/aes.c
    ${BAND3_ROOT}/src/Video/still_check.cpp
    ${BAND3_ROOT}/src/Video/video_fetch.cpp
    ${BAND3_ROOT}/src/Video/video_job_state.cpp
    ${BAND3_ROOT}/src/Video/video_search.cpp
    ${BAND3_ROOT}/src/Video/video_suggestions.cpp
    ${BAND3_ROOT}/src/Video/ytdlp.cpp
    ${BAND3_ROOT}/src/Video/ytmusic.cpp
    ${BAND3_ROOT}/src/Video/picture_convert.cpp
    ${BAND3_ROOT}/src/Video/song_audio.cpp
    ${BAND3_ROOT}/src/Video/sync_align.cpp
    ${BAND3_ROOT}/src/Video/sync_cache.cpp
    ${BAND3_ROOT}/src/Video/video_files.cpp
    ${BAND3_ROOT}/src/Video/music_video_icon.cpp
    ${BAND3_ROOT}/src/Video/milkdrop_presets.cpp
    ${BAND3_ROOT}/src/Video/visualizer_audio.cpp
    ${BAND3_ROOT}/src/Video/visualizer_palette.cpp
    ${BAND3_ROOT}/src/Video/visualizer_song.cpp
    ${BAND3_ROOT}/src/Video/visualizer_styles.cpp
    ${BAND3_ROOT}/src/Video/visualizer_text.cpp
    ${BAND3_ROOT}/src/bug_report.cpp
    ${BAND3_ROOT}/src/bug_report_files.cpp
    ${BAND3_ROOT}/src/Net/zip_writer.cpp
    ${BAND3_ROOT}/src/Net/album_art.cpp
    ${BAND3_ROOT}/src/Net/broadcast_addresses.cpp
    ${BAND3_ROOT}/src/Net/local_address.cpp
    ${BAND3_ROOT}/src/Net/ha_entities.cpp
    ${BAND3_ROOT}/src/Net/ha_commands.cpp
    ${BAND3_ROOT}/src/Net/lan_play_protocol.cpp
    ${BAND3_ROOT}/src/Net/lan_clock.cpp
    ${BAND3_ROOT}/src/Net/liveless_rooms_check.cpp
    ${BAND3_ROOT}/src/Net/song_names.cpp
    ${BAND3_ROOT}/src/Net/gocentral_check.cpp
    ${BAND3_ROOT}/src/Net/liveless_rooms_client.cpp
    ${BAND3_ROOT}/src/Net/liveless_rooms_protocol.cpp
    ${BAND3_ROOT}/src/Net/mqtt_client.cpp
    ${BAND3_ROOT}/src/Net/mqtt_protocol.cpp
    ${BAND3_ROOT}/src/Net/native_socket.cpp
    ${BAND3_ROOT}/src/Net/online.cpp
    ${BAND3_ROOT}/src/Net/discord_format.cpp
    ${BAND3_ROOT}/src/Net/discord_join.cpp
    ${BAND3_ROOT}/src/Net/port_mapping_protocol.cpp
    ${BAND3_ROOT}/src/Net/port_mapping_lifecycle.cpp
    ${BAND3_ROOT}/src/Net/http_request.cpp
    ${BAND3_ROOT}/src/Net/json.cpp
    ${BAND3_ROOT}/src/Net/report_sender_reply.cpp
    ${BAND3_ROOT}/src/History/score_history.cpp
    ${BAND3_ROOT}/src/Net/milo.cpp
    ${BAND3_ROOT}/src/Net/song_pick_qr_model.cpp
    ${BAND3_ROOT}/src/Hooks/blitz_model.cpp
    ${BAND3_ROOT}/src/Hooks/head_to_head_gauge.cpp
    ${BAND3_ROOT}/src/Hooks/head_to_head_gauge_look.cpp
    ${BAND3_ROOT}/src/ThirdParty/qrcodegen/qrcodegen.cpp
    ${BAND3_ROOT}/src/Net/game_assets.cpp
    ${BAND3_ROOT}/src/Net/lyrics.cpp
    ${BAND3_ROOT}/src/Net/live_events.cpp
    ${BAND3_ROOT}/src/Net/rhythmverse.cpp
    ${BAND3_ROOT}/src/Net/download_records.cpp
    ${BAND3_ROOT}/src/Net/file_hosts.cpp
    ${BAND3_ROOT}/src/Net/sha1.cpp
    ${BAND3_ROOT}/src/Net/md5.cpp
    ${BAND3_ROOT}/src/Net/scrobble_protocol.cpp
    ${BAND3_ROOT}/src/Net/song_requests_protocol.cpp
    ${BAND3_ROOT}/src/Net/update_release.cpp
    ${BAND3_ROOT}/src/Net/deluxe_news.cpp
    ${BAND3_ROOT}/src/Net/update_install.cpp
    ${BAND3_ROOT}/src/Net/sha256.cpp
    ${BAND3_ROOT}/src/Net/zip_reader.cpp
    ${BAND3_ROOT}/src/Net/song_unpack.cpp
    ${BAND3_ROOT}/src/Net/inflate.cpp
    ${BAND3_ROOT}/src/Net/update_apply.cpp
    ${BAND3_ROOT}/src/Net/update_notice.cpp
    ${BAND3_ROOT}/src/paths.cpp
    ${BAND3_ROOT}/src/Render/capture_file.cpp
    ${BAND3_ROOT}/src/Render/frame_compose.cpp
    ${BAND3_ROOT}/src/Render/post_model.cpp
    ${BAND3_ROOT}/src/Render/shade_model.cpp
    ${BAND3_ROOT}/src/Render/soft_raster.cpp
    ${BAND3_ROOT}/src/Render/spot_model.cpp
    ${BAND3_ROOT}/src/Render/vr_pose.cpp
    ${BAND3_ROOT}/src/Render/sync_gpu/sync_cp.cpp
    ${BAND3_ROOT}/src/Render/sync_gpu/sync_monitor.cpp
    ${BAND3_ROOT}/src/Test/game_state.cpp
    ${BAND3_ROOT}/src/Test/test_commands.cpp
    ${BAND3_ROOT}/src/notices.cpp
    ${BAND3_ROOT}/src/Test/test_inputs.cpp
)
# instrument captures replayed by hid_capture_test.cpp, and the Liveless Rooms
# packets liveless_rooms_protocol_test.cpp shares with tools/liveless_rooms_mock.py (and
# port_mapping_protocol_test.cpp's with tools/port_mapping_mock.py); the repository,
# for settings_reference_test.cpp to check docs/settings-reference.md against
# src/settings.cpp
target_compile_definitions(band3_tests PRIVATE
    BAND3_CAPTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/captures"
    BAND3_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden"
    BAND3_ROOT_DIR="${BAND3_ROOT}"
)
# capture_file.cpp saves with fopen and game_search.cpp reads getenv, as band3's
# own build lets them
set_source_files_properties(${BAND3_ROOT}/src/Render/capture_file.cpp
    ${BAND3_ROOT}/src/Launcher/game_search.cpp PROPERTIES
    COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS
)
target_include_directories(band3_tests PRIVATE
    ${BAND3_ROOT}
    ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty
)
target_include_directories(band3_tests SYSTEM PRIVATE ${imgui_SOURCE_DIR})
target_link_libraries(band3_tests PRIVATE tomlplusplus::tomlplusplus)

# auto-sync logs and reads its setting through the SDK: built, with its test,
# against stand-ins for the headers it uses
add_library(band3_auto_sync_test OBJECT
    auto_sync_test.cpp
    ${BAND3_ROOT}/src/Video/auto_sync.cpp
)
target_include_directories(band3_auto_sync_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/stubs
    ${BAND3_ROOT}
    ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty
)
target_sources(band3_tests PRIVATE $<TARGET_OBJECTS:band3_auto_sync_test>)

# src/Content/package_scan.cpp scans folders on threads of its own
find_package(Threads REQUIRED)
target_link_libraries(band3_tests PRIVATE Threads::Threads)
# src/Net/native_socket.cpp and liveless_rooms_client.cpp send and receive over Winsock
if(WIN32)
    target_link_libraries(band3_tests PRIVATE ws2_32)
endif()
# video_decoder_test.cpp decodes clips through FFmpeg (with it) and Media Foundation
target_sources(band3_tests PRIVATE
    ${BAND3_ROOT}/src/Video/video_decoder.cpp
    ${BAND3_ROOT}/src/Video/video_decoder_ffmpeg.cpp
    ${BAND3_ROOT}/src/process_info_posix.cpp)
include(${BAND3_ROOT}/cmake/ffmpeg.cmake)
band3_setup_ffmpeg(band3_tests)
if(WIN32)
    target_sources(band3_tests PRIVATE ${BAND3_ROOT}/src/Video/video_decoder_mf.cpp)
    target_link_libraries(band3_tests PRIVATE mfplat mfreadwrite mfuuid)
endif()

# tools/lyrics_dump: a MIDI file's lyrics as /lyrics serves them, for checking
# songs and for tools/web_preview.py
add_executable(band3_lyrics
    ${BAND3_ROOT}/tools/lyrics_dump/lyrics_dump.cpp
    ${BAND3_ROOT}/src/Net/lyrics.cpp
    ${BAND3_ROOT}/src/Net/http_request.cpp
)
target_include_directories(band3_lyrics PRIVATE ${BAND3_ROOT})

# tools/milo_font: a font milo's metrics and texture as /game_asset/font serves
# them, for checking fonts and for tools/web_preview.py
add_executable(band3_milo_font
    ${BAND3_ROOT}/tools/milo_font/milo_font.cpp
    ${BAND3_ROOT}/src/Net/milo.cpp
    ${BAND3_ROOT}/src/Net/album_art.cpp
)
target_include_directories(band3_milo_font PRIVATE ${BAND3_ROOT})

# tools/party_sim: the party queue with a pretend game, for tools/party_preview.py
add_executable(band3_party_sim
    ${BAND3_ROOT}/tools/party_sim/party_sim.cpp
    ${BAND3_ROOT}/src/Party/party_queue.cpp
    ${BAND3_ROOT}/src/Party/menu_lock.cpp
    ${BAND3_ROOT}/src/Party/autopilot.cpp
    ${BAND3_ROOT}/src/Party/band_picks.cpp
    ${BAND3_ROOT}/src/Party/party_api.cpp
    ${BAND3_ROOT}/src/Party/party_screen.cpp
    ${BAND3_ROOT}/src/Party/party_relay.cpp
    ${BAND3_ROOT}/src/Net/http_request.cpp
    ${BAND3_ROOT}/src/Net/json.cpp
    ${BAND3_ROOT}/src/Net/album_art.cpp
    ${BAND3_ROOT}/src/Net/milo.cpp
    ${BAND3_ROOT}/src/Net/song_pick_qr_model.cpp
    ${BAND3_ROOT}/src/Render/frame_compose.cpp
    ${BAND3_ROOT}/src/ThirdParty/qrcodegen/qrcodegen.cpp
)
target_include_directories(band3_party_sim PRIVATE ${BAND3_ROOT})
# with the page online too, on a band3-party
find_package(Threads REQUIRED)
target_sources(band3_party_sim PRIVATE ${BAND3_ROOT}/src/Net/web_client.cpp)
target_link_libraries(band3_party_sim PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(band3_party_sim PRIVATE winhttp)
endif()

if(MSVC)
    target_compile_options(band3_tests PRIVATE /W4)
else()
    target_compile_options(band3_tests PRIVATE -Wall -Wextra)
endif()

# band3.toml written by the launcher's writer, for tools/test_config_file.py
add_executable(band3_write_config
    write_config.cpp
    ${BAND3_ROOT}/src/Launcher/config_file.cpp
)
target_include_directories(band3_write_config PRIVATE ${BAND3_ROOT})
target_link_libraries(band3_write_config PRIVATE tomlplusplus::tomlplusplus)
if(MSVC)
    target_compile_options(band3_write_config PRIVATE /W4)
else()
    target_compile_options(band3_write_config PRIVATE -Wall -Wextra)
endif()

# a stand-in for yt-dlp that answers from tests/data, for ytdlp_test.cpp and
# video_fetch_test.cpp
add_executable(band3_fake_ytdlp fake_ytdlp.cpp)
target_compile_definitions(band3_fake_ytdlp PRIVATE BAND3_ROOT_DIR="${BAND3_ROOT}")
add_dependencies(band3_tests band3_fake_ytdlp)
target_compile_definitions(band3_tests PRIVATE BAND3_FAKE_YTDLP="$<TARGET_FILE:band3_fake_ytdlp>")

enable_testing()
add_test(NAME band3_tests COMMAND band3_tests)
