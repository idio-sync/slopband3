#include <rex/ppc/context.h>
#include "src/sdk_compat/kernel.h"

// With non_argument_as_local and non_volatile_as_local (band3_manifest.toml)
// each guest function keeps its own copy of most registers. The functions in
// band3_registers.toml share theirs through the context: codegen writes the
// caller's copies there before the call and takes r14 and up back after it, but
// not r11, a register a function normally leaves in any state.
//
// lock_fhandle (the C runtime's, for each use of a file handle) does need it:
// its cleanup code at 0x82837630 leaves the address of the handle table in r11,
// and the code after the call finds the handle's lock from there.
void SharedR11Hook(PPCRegister& r13, PPCRegister& r11) {
    r11 = band3::sdk::ContextOf(r13).r11;
}
