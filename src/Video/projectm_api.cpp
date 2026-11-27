#include "src/Video/projectm_api.h"

#include <filesystem>
#include <mutex>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include "src/process_info.h"
#endif

namespace band3::video {

namespace {

// its file's names: an MSVC build's and a MinGW one's on Windows
#ifdef _WIN32
constexpr const char* kNames[] = {"projectM-4.dll", "libprojectM-4.dll"};
#elif defined(__APPLE__)
constexpr const char* kNames[] = {"libprojectM-4.4.dylib", "libprojectM-4.dylib"};
#else
constexpr const char* kNames[] = {"libprojectM-4.so.4", "libprojectM-4.so"};
#endif

void* OpenLibrary(const char* name) {
#ifdef _WIN32
    // beside band3
    return LoadLibraryExA(name, nullptr,
                          LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
    // band3's own beside it, else the system's
    std::error_code ec;
    const std::filesystem::path exe = ProcessExecutable();
    if (!exe.empty()) {
        const std::filesystem::path own = exe.parent_path() / name;
        if (std::filesystem::exists(own, ec))
            if (void* library = dlopen(own.c_str(), RTLD_NOW | RTLD_LOCAL)) return library;
    }
#ifdef __APPLE__
    for (const char* dir : {"/opt/homebrew/lib/", "/usr/local/lib/"}) {
        if (void* library = dlopen((std::string(dir) + name).c_str(), RTLD_NOW | RTLD_LOCAL))
            return library;
    }
#endif
    return dlopen(name, RTLD_NOW | RTLD_LOCAL);
#endif
}

void* Symbol(void* library, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name));
#else
    return dlsym(library, name);
#endif
}

}

const ProjectmApi* LoadProjectm(std::string& error) {
    static std::once_flag once;
    static ProjectmApi api;
    static const ProjectmApi* loaded = nullptr;
    static std::string failed;
    std::call_once(once, [] {
        void* library = nullptr;
        for (const char* name : kNames) {
            if ((library = OpenLibrary(name))) break;
        }
        if (!library) {
            failed = std::string("no ") + kNames[0];
            return;
        }
#define BAND3_PROJECTM_LOAD(field, name, required)                                    \
        api.field = reinterpret_cast<decltype(api.field)>(Symbol(library, name));     \
        if (required && !api.field) {                                                 \
            failed = std::string(name) + " missing from " + kNames[0];                \
            return;                                                                   \
        }
        BAND3_PROJECTM_LOAD(create, "projectm_create", true)
        BAND3_PROJECTM_LOAD(destroy, "projectm_destroy", true)
        BAND3_PROJECTM_LOAD(load_preset_file, "projectm_load_preset_file", true)
        BAND3_PROJECTM_LOAD(set_window_size, "projectm_set_window_size", true)
        BAND3_PROJECTM_LOAD(pcm_add_float, "projectm_pcm_add_float", true)
        BAND3_PROJECTM_LOAD(pcm_get_max_samples, "projectm_pcm_get_max_samples", true)
        BAND3_PROJECTM_LOAD(opengl_render_frame, "projectm_opengl_render_frame", true)
        BAND3_PROJECTM_LOAD(set_preset_locked, "projectm_set_preset_locked", true)
        BAND3_PROJECTM_LOAD(set_preset_duration, "projectm_set_preset_duration", true)
        BAND3_PROJECTM_LOAD(set_hard_cut_enabled, "projectm_set_hard_cut_enabled", true)
        BAND3_PROJECTM_LOAD(set_soft_cut_duration, "projectm_set_soft_cut_duration", true)
        BAND3_PROJECTM_LOAD(set_beat_sensitivity, "projectm_set_beat_sensitivity", true)
        BAND3_PROJECTM_LOAD(set_fps, "projectm_set_fps", true)
        BAND3_PROJECTM_LOAD(set_aspect_correction, "projectm_set_aspect_correction", true)
        BAND3_PROJECTM_LOAD(set_preset_switch_failed_event_callback,
                            "projectm_set_preset_switch_failed_event_callback", true)
        BAND3_PROJECTM_LOAD(opengl_render_frame_fbo, "projectm_opengl_render_frame_fbo", false)
        BAND3_PROJECTM_LOAD(set_frame_time, "projectm_set_frame_time", false)
        BAND3_PROJECTM_LOAD(set_texture_search_paths, "projectm_set_texture_search_paths", false)
#undef BAND3_PROJECTM_LOAD
        loaded = &api;
    });
    if (!loaded) error = failed;
    return loaded;
}

}
