#pragma once

#include <cstddef>
#include <cstdint>

// band3 is compiled for x86-64-v3 (CMakePresets.json): AVX2, FMA, BMI1/2,
// LZCNT and MOVBE, which the recompiled game uses for nearly every guest
// memory read. A processor without them (Intel before Haswell, Pentiums and
// Celerons before about 2020, AMD before Excavator) stops on the first one
// with Windows' "illegal instruction" box, before the launcher or the crash
// report can say anything (issue #4). cpu_check_startup.cpp asks CPUID
// before any of band3's other startup code runs and says what's missing.
//
// cpu_check.cpp and cpu_check_startup.cpp are compiled for plain x86-64 and
// call nothing inline or templated: the linker keeps one copy of such a
// function, which could be another file's x86-64-v3 copy. What the check asks
// for is kBuildFeatures, data cpu_check_build.cpp records from the compiler's
// macros with band3's own flags, so a build for an older processor
// (-march=x86-64-v2) asks only for what it uses.

namespace band3::cpu_check {

// the features checked, one bit each, in the order they're named
enum : uint32_t {
    kSse3 = 1u << 0,
    kSsse3 = 1u << 1,
    kSse41 = 1u << 2,
    kSse42 = 1u << 3,
    kPopcnt = 1u << 4,
    kCx16 = 1u << 5,
    kLahf = 1u << 6,
    kAvx = 1u << 7,
    kAvx2 = 1u << 8,
    kBmi1 = 1u << 9,
    kBmi2 = 1u << 10,
    kFma = 1u << 11,
    kF16c = 1u << 12,
    kLzcnt = 1u << 13,
    kMovbe = 1u << 14,
};
constexpr uint32_t kV2 = kSse3 | kSsse3 | kSse41 | kSse42 | kPopcnt | kCx16 | kLahf;
constexpr uint32_t kV3 = kV2 | kAvx | kAvx2 | kBmi1 | kBmi2 | kFma | kF16c | kLzcnt | kMovbe;

// the features band3's other files were compiled to use (cpu_check_build.cpp)
extern const uint32_t kBuildFeatures;

// the CPUID and XCR0 bits the check reads; a leaf the processor lacks reads 0
struct Registers {
    uint32_t leaf1_ecx = 0;  // CPUID 1
    uint32_t leaf7_ebx = 0;  // CPUID 7, subleaf 0
    uint32_t ext1_ecx = 0;   // CPUID 0x80000001
    uint64_t xcr0 = 0;       // the state the OS saves (XGETBV 0), 0 without OSXSAVE
};

// this processor's (all zero off x86-64)
Registers ReadRegisters();

// Writes the names of the `required` features `registers` lacks to `names`,
// comma-separated and cut to fit, and returns how many there are. AVX, AVX2,
// FMA and F16C count only when the OS saves AVX's registers.
int MissingFeatures(const Registers& registers, uint32_t required, char* names, size_t size);

}  // namespace band3::cpu_check
