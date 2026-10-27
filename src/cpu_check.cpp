#include "cpu_check.h"

#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)
#include <intrin.h>  // the unit tests' MSVC
#elif defined(__x86_64__) || defined(_M_X64)
#include <cpuid.h>
#endif

namespace band3::cpu_check {

namespace {

enum class Leaf { k1Ecx, k7Ebx, kExt1Ecx };

struct Feature {
    const char* name;
    uint32_t mask;  // its bit in cpu_check.h's enum
    Leaf leaf;
    int bit;
    bool needs_avx_state;  // usable only when the OS saves the YMM registers
};

// x86-64-v2's and v3's, in the order they're named
constexpr Feature kFeatures[] = {
    {"SSE3", kSse3, Leaf::k1Ecx, 0, false},
    {"SSSE3", kSsse3, Leaf::k1Ecx, 9, false},
    {"SSE4.1", kSse41, Leaf::k1Ecx, 19, false},
    {"SSE4.2", kSse42, Leaf::k1Ecx, 20, false},
    {"POPCNT", kPopcnt, Leaf::k1Ecx, 23, false},
    {"CMPXCHG16B", kCx16, Leaf::k1Ecx, 13, false},
    {"LAHF", kLahf, Leaf::kExt1Ecx, 0, false},
    {"AVX", kAvx, Leaf::k1Ecx, 28, true},
    {"AVX2", kAvx2, Leaf::k7Ebx, 5, true},
    {"BMI1", kBmi1, Leaf::k7Ebx, 3, false},
    {"BMI2", kBmi2, Leaf::k7Ebx, 8, false},
    {"FMA", kFma, Leaf::k1Ecx, 12, true},
    {"F16C", kF16c, Leaf::k1Ecx, 29, true},
    {"LZCNT", kLzcnt, Leaf::kExt1Ecx, 5, false},
    {"MOVBE", kMovbe, Leaf::k1Ecx, 22, false},
};

constexpr int kOsxsaveBit = 27;   // CPUID 1 ECX: XGETBV is there
constexpr uint64_t kYmmState = 0x6;  // XCR0: SSE and AVX registers saved

}  // namespace

Registers ReadRegisters() {
    Registers r;
#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)
    int regs[4];
    __cpuid(regs, 0);
    const int max_leaf = regs[0];
    if (max_leaf >= 1) {
        __cpuid(regs, 1);
        r.leaf1_ecx = uint32_t(regs[2]);
    }
    if (max_leaf >= 7) {
        __cpuidex(regs, 7, 0);
        r.leaf7_ebx = uint32_t(regs[1]);
    }
    __cpuid(regs, int(0x80000000));
    if (uint32_t(regs[0]) >= 0x80000001) {
        __cpuid(regs, int(0x80000001));
        r.ext1_ecx = uint32_t(regs[2]);
    }
    if (r.leaf1_ecx & (1u << kOsxsaveBit)) r.xcr0 = _xgetbv(0);
#elif defined(__x86_64__) || defined(_M_X64)
    unsigned a, b, c, d;
    const unsigned max_leaf = __get_cpuid_max(0, nullptr);
    if (max_leaf >= 1) {
        __cpuid(1, a, b, c, d);
        r.leaf1_ecx = c;
    }
    if (max_leaf >= 7) {
        __cpuid_count(7, 0, a, b, c, d);
        r.leaf7_ebx = b;
    }
    if (__get_cpuid_max(0x80000000, nullptr) >= 0x80000001) {
        __cpuid(0x80000001, a, b, c, d);
        r.ext1_ecx = c;
    }
    if (r.leaf1_ecx & (1u << kOsxsaveBit)) {
        // XGETBV's own bytes: _xgetbv needs the xsave target feature
        unsigned lo, hi;
        __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0));
        r.xcr0 = (uint64_t(hi) << 32) | lo;
    }
#endif
    return r;
}

int MissingFeatures(const Registers& registers, uint32_t required, char* names, size_t size) {
    const bool avx_state = (registers.leaf1_ecx & (1u << kOsxsaveBit)) &&
                           (registers.xcr0 & kYmmState) == kYmmState;
    int missing = 0;
    size_t length = 0;
    auto append = [&](const char* text) {
        for (; *text && length + 1 < size; text++) names[length++] = *text;
    };
    for (const Feature& feature : kFeatures) {
        if (!(required & feature.mask)) continue;
        uint32_t bits = 0;
        switch (feature.leaf) {
            case Leaf::k1Ecx: bits = registers.leaf1_ecx; break;
            case Leaf::k7Ebx: bits = registers.leaf7_ebx; break;
            case Leaf::kExt1Ecx: bits = registers.ext1_ecx; break;
        }
        if ((bits & (1u << feature.bit)) && (avx_state || !feature.needs_avx_state)) continue;
        if (missing++) append(", ");
        append(feature.name);
    }
    if (size) names[length] = '\0';
    return missing;
}

}  // namespace band3::cpu_check
