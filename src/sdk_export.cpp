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
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <cstring>
#endif
#endif

namespace band3 {

#ifndef _WIN32
namespace {

void* OpenKernel() {
#ifdef __APPLE__
    // a bare file name needn't match the library as dyld loaded it (by
    // @rpath/...), so its full path, from the images loaded
    constexpr const char* kName = BAND3_SDK_KERNEL_DLL;
    const size_t name_length = std::strlen(kName);
    for (uint32_t i = 0, n = _dyld_image_count(); i < n; i++) {
        const char* path = _dyld_get_image_name(i);
        const size_t length = path ? std::strlen(path) : 0;
        if (length > name_length && path[length - name_length - 1] == '/' &&
            std::strcmp(path + length - name_length, kName) == 0)
            return dlopen(path, RTLD_NOW | RTLD_NOLOAD);
    }
    return nullptr;
#else
    return dlopen(BAND3_SDK_KERNEL_DLL, RTLD_NOW | RTLD_NOLOAD);
#endif
}

}  // namespace
#endif

SdkFunction* SdkExport(const char* name) {
#ifdef _WIN32
    HMODULE kernel = GetModuleHandleA(BAND3_SDK_KERNEL_DLL);
    auto* fn = kernel ? reinterpret_cast<SdkFunction*>(GetProcAddress(kernel, name)) : nullptr;
#else
    // band3's overrides interpose on the SDK's names, so look in the kernel
    // library itself (already loaded: band3 links it) rather than globally
    static void* const kernel = OpenKernel();
    auto* fn = kernel ? reinterpret_cast<SdkFunction*>(dlsym(kernel, name)) : nullptr;
#endif
    if (!fn) REXLOG_ERROR("sdk: {} has no {}", BAND3_SDK_KERNEL_DLL, name);
    return fn;
}

}  // namespace band3
