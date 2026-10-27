// What band3's other files were compiled to use, from the compiler's macros
// under band3's own flags (CMakePresets.json's -march), for the CPU check
// (cpu_check.h). Compiled with those flags, unlike the check itself, but it's
// constant data: nothing here runs.

#include "cpu_check.h"

namespace band3::cpu_check {

extern const uint32_t kBuildFeatures = 0
#ifdef __SSE3__
    | kSse3
#endif
#ifdef __SSSE3__
    | kSsse3
#endif
#ifdef __SSE4_1__
    | kSse41
#endif
#ifdef __SSE4_2__
    | kSse42
#endif
#ifdef __POPCNT__
    | kPopcnt
#endif
#ifdef __GCC_HAVE_SYNC_COMPARE_AND_SWAP_16
    | kCx16
#endif
#ifdef __LAHF_SAHF__
    | kLahf
#endif
#ifdef __AVX__
    | kAvx
#endif
#ifdef __AVX2__
    | kAvx2
#endif
#ifdef __BMI__
    | kBmi1
#endif
#ifdef __BMI2__
    | kBmi2
#endif
#ifdef __FMA__
    | kFma
#endif
#ifdef __F16C__
    | kF16c
#endif
#ifdef __LZCNT__
    | kLzcnt
#endif
#ifdef __MOVBE__
    | kMovbe
#endif
    ;

}  // namespace band3::cpu_check
