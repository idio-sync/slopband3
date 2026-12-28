#pragma once

namespace band3 {

// Ends band3 at once with `code`, the log written out first: for quitting
// while the SDK's systems run. Windows runs every DLL's clean-up in
// std::quick_exit (ExitProcess), and since rexglue v0.11 made the runtime
// several DLLs that waits forever on threads it has already ended.
[[noreturn]] void ExitNow(int code);

}  // namespace band3
