#pragma once
#include <SDL3/SDL_gpu.h>

namespace band3::render {

// The GPU device band3 draws with, in the shader formats it has (DXBC and
// SPIR-V); null, with SDL's error, without one. SDL_CreateGPUDevice turns down
// a Vulkan driver without every optional feature SDL knows of, as some phones'
// are, so where it does, a device is asked for again without the ones band3
// doesn't need.
SDL_GPUDevice* CreateGpuDevice();

// whether that device filters anisotropically: a sampler that asks for it
// without the feature is invalid
bool GpuDeviceHasAnisotropy();

}
