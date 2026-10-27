// Stops band3 with a message, not an "illegal instruction" crash, on a
// processor without what the build uses (cpu_check.h): x86-64-v3, or v2 for
// an older processor's build. It runs before every other static initializer
// of band3's: from .CRT$XCB on Windows, the first slot after the C runtime's
// own, and as a priority-101 constructor on Linux. BAND3_CPU_CHECK_TEST=1
// checks an Ivy Bridge's features instead of this processor's, and 2 a
// Core 2's.

#include "cpu_check.h"

#if defined(__x86_64__) || defined(_M_X64)

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdio>
#include <cstdlib>
#endif

namespace band3::cpu_check {
namespace {

constexpr char kNeedsV3[] =
    "band3 can't run on this computer's processor.\n\n"
    "It needs one with AVX2 (x86-64-v3): an Intel Core from 2013 (4th generation, Haswell) "
    "or newer, or an AMD Ryzen or a 2015 or newer AMD (Excavator). Intel Pentiums and "
    "Celerons from before about 2020 lack it.\n\n"
    "This processor lacks: ";
constexpr char kNeedsV2[] =
    "This build of band3 can't run on this computer's processor.\n\n"
    "It needs one with SSE4.2 (x86-64-v2): an Intel Core i3, i5 or i7 (2008) or newer, or "
    "an AMD Bulldozer (2011), Jaguar or Ryzen or newer. Core 2s and older lack it.\n\n"
    "This processor lacks: ";
static_assert(sizeof(kNeedsV3) >= sizeof(kNeedsV2), "Check sizes its text by kNeedsV3");

Registers Checked() {
    Registers r = ReadRegisters();
#ifdef _WIN32
    wchar_t test[4];
    const int testing =
        GetEnvironmentVariableW(L"BAND3_CPU_CHECK_TEST", test, 4) == 1 ? test[0] - L'0' : 0;
#else
    const char* test = std::getenv("BAND3_CPU_CHECK_TEST");
    const int testing = test && test[0] && !test[1] ? test[0] - '0' : 0;
#endif
    if (testing == 1) {
        // an Ivy Bridge: AVX and F16C, none of Haswell's
        r.leaf1_ecx &= ~((1u << 12) | (1u << 22));
        r.leaf7_ebx = 0;
        r.ext1_ecx &= ~(1u << 5);
    } else if (testing == 2) {
        // a Core 2 (Penryn): SSE4.1 but not SSE4.2 or POPCNT, nor anything later
        r.leaf1_ecx &= (1u << 0) | (1u << 9) | (1u << 13) | (1u << 19);
        r.leaf7_ebx = 0;
        r.ext1_ecx &= 1u << 0;
        r.xcr0 = 0;
    }
    return r;
}

void Check() {
    char missing[160];
    if (MissingFeatures(Checked(), kBuildFeatures, missing, sizeof(missing)) == 0) return;
    const char* needs = kBuildFeatures & kAvx2 ? kNeedsV3 : kNeedsV2;
#ifdef _WIN32
    wchar_t text[sizeof(kNeedsV3) + sizeof(missing) + 1];
    size_t length = 0;
    for (const char* c = needs; *c; c++) text[length++] = wchar_t(*c);
    for (const char* c = missing; *c; c++) text[length++] = wchar_t(*c);
    text[length++] = L'.';
    text[length] = L'\0';
    MessageBoxW(nullptr, text, L"band3", MB_OK | MB_ICONERROR);
    ExitProcess(1);
#else
    std::fprintf(stderr, "%s%s.\n", needs, missing);
    std::_Exit(1);
#endif
}

}  // namespace
}  // namespace band3::cpu_check

#ifdef _WIN32
#pragma section(".CRT$XCB", read)
extern "C" __declspec(allocate(".CRT$XCB")) __attribute__((used)) void (*const band3_cpu_check)() =
    band3::cpu_check::Check;
#else
__attribute__((constructor(101))) static void band3_cpu_check() { band3::cpu_check::Check(); }
#endif

#endif
