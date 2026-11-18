#include "sdk_export.h"
#include <rex/logging/logger.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace band3 {

SdkFunction* SdkExport(const char* name) {
#ifdef _WIN32
    HMODULE kernel = GetModuleHandleA(BAND3_SDK_KERNEL_DLL);
    auto* fn = kernel ? reinterpret_cast<SdkFunction*>(GetProcAddress(kernel, name)) : nullptr;
#else
    // band3's overrides interpose on the SDK's names, so look in the kernel
    // library itself (already loaded: band3 links it) rather than globally
    static void* const kernel = dlopen(BAND3_SDK_KERNEL_DLL, RTLD_NOW | RTLD_NOLOAD);
    auto* fn = kernel ? reinterpret_cast<SdkFunction*>(dlsym(kernel, name)) : nullptr;
#endif
    if (!fn) REXLOG_ERROR("sdk: {} has no {}", BAND3_SDK_KERNEL_DLL, name);
    return fn;
}

}  // namespace band3
