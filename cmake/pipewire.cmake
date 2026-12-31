# PipeWire's headers, for pipewire_audio (src/Audio/pw_audio.cpp). band3 opens
# libpipewire-0.3.so.0 itself when the setting is on, so it only compiles
# against the headers and starts on systems without PipeWire. Without the
# headers the setting does nothing; BAND3_REQUIRE_PIPEWIRE (the nightly and
# CI turn it on) makes that an error instead.

option(BAND3_REQUIRE_PIPEWIRE "Fail on Linux when PipeWire's headers aren't found" OFF)

function(band3_setup_pipewire target)
    if(NOT UNIX OR APPLE OR ANDROID)
        return()
    endif()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(BAND3_PIPEWIRE QUIET libpipewire-0.3)
    endif()
    if(NOT BAND3_PIPEWIRE_FOUND)
        if(BAND3_REQUIRE_PIPEWIRE)
            message(FATAL_ERROR "band3: PipeWire's headers weren't found (libpipewire-0.3-dev), "
                                "which pipewire_audio needs")
        endif()
        message(STATUS "band3: no PipeWire headers (libpipewire-0.3-dev); pipewire_audio does nothing")
        return()
    endif()
    target_include_directories(${target} SYSTEM PRIVATE ${BAND3_PIPEWIRE_INCLUDE_DIRS})
    target_compile_definitions(${target} PRIVATE BAND3_HAVE_PIPEWIRE=1)
    message(STATUS "band3: PipeWire ${BAND3_PIPEWIRE_VERSION} headers, for pipewire_audio")
endfunction()
