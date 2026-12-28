#include "src/exit_now.h"

#include <cstdlib>

#include <rex/logging/log_category.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace band3 {

void ExitNow(int code) {
    rex::log::Flush();
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), UINT(code));
#endif
    std::_Exit(code);
}

}  // namespace band3
