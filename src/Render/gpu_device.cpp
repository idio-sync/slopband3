#include "gpu_device.h"
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_properties.h>
#include <atomic>
#include <string>
#include <rex/logging/logger.h>

namespace band3::render {

namespace {

std::atomic<bool> g_anisotropy{true};

#ifndef _WIN32
// Nothing band3 draws clips by distance or draws indirectly, and every
// pipeline of its own clips by depth rather than clamping.
SDL_GPUDevice* CreateWithout(bool anisotropy) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    if (!props) return nullptr;
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
    for (const char* feature : {SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN,
                                SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN,
                                SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN}) {
        SDL_SetBooleanProperty(props, feature, false);
    }
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, anisotropy);
    SDL_GPUDevice* device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return device;
}
#endif

}

SDL_GPUDevice* CreateGpuDevice() {
    SDL_GPUDevice* device =
        SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC | SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
    if (device) {
        g_anisotropy = true;
        return device;
    }
#ifndef _WIN32
    const std::string first = SDL_GetError();
    for (const bool anisotropy : {true, false}) {
        device = CreateWithout(anisotropy);
        if (!device) continue;
        g_anisotropy = anisotropy;
        REXLOG_INFO("gpu: the driver lacks some optional features ({}); running without them{}",
                    first, anisotropy ? "" : " or anisotropic filtering");
        return device;
    }
#endif
    return nullptr;
}

bool GpuDeviceHasAnisotropy() { return g_anisotropy; }

}
