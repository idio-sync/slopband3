# Compiles band3's own sources (src/) against the ReXGlue SDK without running
# codegen, so it needs neither the game's default.xex nor its assets. A
# stand-in for generated/band3_init.h is written at configure time. Nothing is
# linked; this only proves the sources compile.
#
#   cmake -S tools/compile_check -B out/compile_check -G Ninja \
#         -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
#         -DCMAKE_PREFIX_PATH=<path to the rexglue SDK>
#   cmake --build out/compile_check
#
# Pass the build type: Windows toolchains default an unset one to Debug, which
# also turns on the SDK's profiling (Tracy) definitions.

cmake_minimum_required(VERSION 3.25)
project(band3_compile_check LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(BAND3_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

find_package(rexglue CONFIG REQUIRED)

# the same sources as the band3 target, less what the rexglue 0.11 port leaves
# out (CMakeLists.txt's BAND3_PORT_STUBS, src/port_stubs/README.md)
file(GLOB_RECURSE BAND3_SOURCES CONFIGURE_DEPENDS
    "${BAND3_ROOT}/src/*.cpp" "${BAND3_ROOT}/src/*.c")
list(FILTER BAND3_SOURCES EXCLUDE REGEX "/src/(Hooks/ring_buffer\\.cpp$|Input/input_system\\.cpp$|Audio/pw_audio_driver\\.cpp$)")
# Dear ImGui's DX12 backend, on Windows only, as in band3's CMakeLists.txt
if(NOT WIN32)
    list(FILTER BAND3_SOURCES EXCLUDE REGEX "/src/ThirdParty/imgui_backends/")
endif()

# every recompiled function the sources call as name(<context>, base), whatever
# the context is called (ctx, or a PPCContext of the hook's own, as in
# char_physics.cpp), leaving out member calls and the helpers src/ declares
# itself with a PPCContext parameter. Functions src/ hooks (extern "C"
# REX_FUNC(name)) are still declared: the generated header declares them too,
# and other sources call them (camera_shake.cpp calls TaskMgr__DeltaSeconds,
# which char_physics.cpp hooks); REX_EXTERN matches REX_FUNC's signature.
file(GLOB_RECURSE BAND3_HEADERS CONFIGURE_DEPENDS "${BAND3_ROOT}/src/*.h")
set(guest_functions "")
set(own_functions "")
foreach(source ${BAND3_SOURCES} ${BAND3_HEADERS})
    file(READ "${source}" contents)
    string(REGEX MATCHALL "[^A-Za-z0-9_.>][A-Za-z_][A-Za-z0-9_]*\\( *[A-Za-z_][A-Za-z0-9_]* *, *base *\\)"
        calls "${contents}")
    foreach(call ${calls})
        string(REGEX REPLACE "^.([A-Za-z0-9_]+)\\(.*" "\\1" name "${call}")
        list(APPEND guest_functions "${name}")
    endforeach()
    string(REGEX MATCHALL "[A-Za-z_][A-Za-z0-9_]*\\( *(const +)?PPCContext" declared "${contents}")
    foreach(match ${declared})
        string(REGEX REPLACE "^([A-Za-z0-9_]+).*" "\\1" name "${match}")
        list(APPEND own_functions "${name}")
    endforeach()
    # pointers to the SDK's exports that src/ calls the same way (sdk_export.h)
    string(REGEX MATCHALL "SdkFunction *\\* *(const +)?[A-Za-z_][A-Za-z0-9_]*" pointers "${contents}")
    foreach(match ${pointers})
        string(REGEX REPLACE ".*[* ]([A-Za-z_][A-Za-z0-9_]*)$" "\\1" name "${match}")
        list(APPEND own_functions "${name}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES guest_functions)
if(own_functions)
    list(REMOVE_ITEM guest_functions ${own_functions})
endif()
list(SORT guest_functions)

set(BAND3_GUEST_FUNCTION_DECLS "")
foreach(name ${guest_functions})
    string(APPEND BAND3_GUEST_FUNCTION_DECLS "REX_EXTERN(${name});\n")
endforeach()

set(stub_dir "${CMAKE_CURRENT_BINARY_DIR}/stub")
configure_file(band3_init.h.in "${stub_dir}/generated/band3_init.h" @ONLY)
list(LENGTH guest_functions guest_function_count)
message(STATUS "band3 compile check: ${guest_function_count} recompiled functions declared")

add_library(band3_compile_check OBJECT ${BAND3_SOURCES})
# the stand-in comes first, so it wins over a real generated/ from a local codegen run
target_include_directories(band3_compile_check PRIVATE
    "${stub_dir}"
    "${BAND3_ROOT}"
    "${BAND3_ROOT}/src"
)
target_link_libraries(band3_compile_check PRIVATE rex::sdk)
# everything else the band3 target compiles with: definitions, third-party
# and generated headers (cmake/band3_compile_setup.cmake)
include("${BAND3_ROOT}/cmake/band3_compile_setup.cmake")
band3_setup_compile(band3_compile_check ${BAND3_ROOT})
