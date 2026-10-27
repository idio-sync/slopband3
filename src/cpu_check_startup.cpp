// Stops band3 with a message, not an "illegal instruction" crash, on a
// processor without x86-64-v3 (cpu_check.h). It runs before every other
// static initializer of band3's: from .CRT$XCB on Windows, the first slot
// after the C runtime's own, and as a priority-101 constructor on Linux.
// BAND3_CPU_CHECK_TEST=1 shows the message with an Ivy Bridge's features.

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

constexpr char kNeeds[] =
    "band3 can't run on this computer's processor.\n\n"
    "It needs one with AVX2 (x86-64-v3): an Intel Core from 2013 (4th generation, Haswell) "
    "or newer, or an AMD Ryzen or a 2015 or newer AMD (Excavator). Intel Pentiums and "
    "Celerons from before about 2020 lack it.\n\n"
    "This processor lacks: ";

Registers Checked() {
    Registers r = ReadRegisters();
#ifdef _WIN32
    wchar_t test[4];
    const bool testing = GetEnvironmentVariableW(L"BAND3_CPU_CHECK_TEST", test, 4) == 1 &&
                         test[0] == L'1';
#else
    const char* test = std::getenv("BAND3_CPU_CHECK_TEST");
    const bool testing = test && test[0] == '1' && !test[1];
#endif
    if (testing) {
        // an Ivy Bridge: AVX and F16C, none of Haswell's
        r.leaf1_ecx &= ~((1u << 12) | (1u << 22));
        r.leaf7_ebx = 0;
        r.ext1_ecx &= ~(1u << 5);
    }
    return r;
}

void Check() {
    char missing[160];
    if (MissingFeatures(Checked(), missing, sizeof(missing)) == 0) return;
#ifdef _WIN32
    wchar_t text[sizeof(kNeeds) + sizeof(missing) + 1];
    size_t length = 0;
    for (const char* c = kNeeds; *c; c++) text[length++] = wchar_t(*c);
    for (const char* c = missing; *c; c++) text[length++] = wchar_t(*c);
    text[length++] = L'.';
    text[length] = L'\0';
    MessageBoxW(nullptr, text, L"band3", MB_OK | MB_ICONERROR);
    ExitProcess(1);
#else
    std::fprintf(stderr, "%s%s.\n", kNeeds, missing);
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
