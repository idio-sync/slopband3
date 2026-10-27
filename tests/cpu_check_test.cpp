// Checks src/cpu_check.h: the instruction sets a build needs (x86-64-v3 with
// the presets, x86-64-v2 for an older processor's build) are named when a
// processor's CPUID bits lack them, AVX's only count when the OS saves their
// registers, and this computer, which runs the rest of the tests, has v3's.

#include <doctest/doctest.h>
#include <cstring>
#include "src/cpu_check.h"

using namespace band3::cpu_check;

namespace {

// CPUID as a Haswell or newer reports it, with Windows saving AVX's registers
Registers AllOfV3() {
    Registers r;
    r.leaf1_ecx = (1u << 0) | (1u << 9) | (1u << 12) | (1u << 13) | (1u << 19) | (1u << 20) |
                  (1u << 22) | (1u << 23) | (1u << 27) | (1u << 28) | (1u << 29);
    r.leaf7_ebx = (1u << 3) | (1u << 5) | (1u << 8);
    r.ext1_ecx = (1u << 0) | (1u << 5);
    r.xcr0 = 0x7;
    return r;
}

// an Ivy Bridge: AVX and F16C but none of Haswell's additions
Registers IvyBridge() {
    Registers r = AllOfV3();
    r.leaf1_ecx &= ~((1u << 12) | (1u << 22));  // FMA, MOVBE
    r.leaf7_ebx = 0;
    r.ext1_ecx &= ~(1u << 5);  // LZCNT
    return r;
}

}  // namespace

TEST_CASE("a processor with all of x86-64-v3 lacks nothing") {
    char names[128];
    CHECK(MissingFeatures(AllOfV3(), kV3, names, sizeof(names)) == 0);
    CHECK(std::strcmp(names, "") == 0);
}

TEST_CASE("an Ivy Bridge processor lacks AVX2 and the rest of Haswell's") {
    char names[128];
    CHECK(MissingFeatures(IvyBridge(), kV3, names, sizeof(names)) == 6);
    CHECK(std::strcmp(names, "AVX2, BMI1, BMI2, FMA, LZCNT, MOVBE") == 0);
}

TEST_CASE("an Ivy Bridge processor has all a v2 build needs") {
    char names[128];
    CHECK(MissingFeatures(IvyBridge(), kV2, names, sizeof(names)) == 0);
}

TEST_CASE("a Core 2 lacks SSE4.2 and POPCNT for a v2 build") {
    Registers r;
    r.leaf1_ecx = (1u << 0) | (1u << 9) | (1u << 13) | (1u << 19);  // SSE3, SSSE3, CX16, SSE4.1
    r.ext1_ecx = 1u << 0;                                            // LAHF
    char names[128];
    CHECK(MissingFeatures(r, kV2, names, sizeof(names)) == 2);
    CHECK(std::strcmp(names, "SSE4.2, POPCNT") == 0);
}

TEST_CASE("AVX doesn't count when the OS doesn't save its registers") {
    Registers r = AllOfV3();
    r.xcr0 = 0x3;  // x87 and SSE state only
    char names[128];
    CHECK(MissingFeatures(r, kV3, names, sizeof(names)) == 4);
    CHECK(std::strcmp(names, "AVX, AVX2, FMA, F16C") == 0);
}

TEST_CASE("the names stop at the end of a short buffer") {
    char names[8];
    CHECK(MissingFeatures(Registers{}, kV3, names, sizeof(names)) > 0);
    CHECK(std::strlen(names) == 7);
}

TEST_CASE("this computer has everything the presets' build needs") {
    char names[128];
    CHECK(MissingFeatures(ReadRegisters(), kV3, names, sizeof(names)) == 0);
    INFO(names);
}
