// rexglue 0.11 port stub, removed by milestone F (content and online on v0.11):
// what the rest of band3 calls in Content/content_hooks.cpp, which
// BAND3_PORT_STUBS leaves out (see README.md). game_writes.cpp is back (F, Task 2).

#include "src/Content/content_hooks.h"

namespace band3 {

namespace content {

// band3's content hooks are left out, so there are no SDK exports to hand on to
bool ResolveSdkContentExports() {
    return true;
}

}  // namespace content
}  // namespace band3
