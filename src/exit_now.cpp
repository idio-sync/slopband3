#include "src/exit_now.h"

#include <cstdlib>

#include <rex/logging/log_category.h>

#ifdef _WIN32
#include <windows.h>
#endif

#ifdef BAND3_PROFILE_RECORD
extern "C" int __llvm_profile_write_file(void);
#endif

namespace band3 {

void ExitNow(int code) {
    rex::log::Flush();
#ifdef BAND3_PROFILE_RECORD
    // normally written by an atexit handler, which this skips (CMakeLists.txt)
    __llvm_profile_write_file();
#endif
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), UINT(code));
#endif
    std::_Exit(code);
}

}  // namespace band3
