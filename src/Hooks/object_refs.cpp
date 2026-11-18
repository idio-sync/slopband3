#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstring>
#include "generated/band3_init.h"
#include "src/sdk_export.h"

// ObDereferenceObject(object pointer) lets go of the object whose guest copy
// that is. The SDK's finds the object from a handle it keeps in the copy's
// header, and given a pointer whose header has none, it makes an object of its
// own for it, keeps that one's handle there and lets it go at once. RB3's
// song scan dereferences its cross-title enumerator's guest copy once a
// package (an enumerator's header has no handle), so from the second package
// on, each dereference let go of whatever had been given that handle since:
// with songs and loose files in the game folder, a character file the main
// menu was reading was closed under it (its next read failed with
// STATUS_INVALID_HANDLE and the game read on in stale buffers).
// band3 hands the SDK only a dereference whose pointer is an object's guest
// block, and drops any other. (rexglue v0.11 keeps its objects by guest
// address, so that's the object table's own lookup.)

namespace {

// whether pointer is the guest block of an object the SDK keeps
bool HeaderNamesItsObject(uint8_t*, uint32_t pointer) {
    rex::kernel::IObjectTable* objects = band3::sdk::Objects();
    return pointer && objects && static_cast<bool>(objects->GetByAddress(pointer));
}

}  // namespace

extern "C" REX_FUNC(__imp__ObDereferenceObject) {
    static band3::SdkFunction* const sdk = band3::SdkExport("__imp__ObDereferenceObject");
    const uint32_t pointer = ctx.r3.u32;
    if (!HeaderNamesItsObject(base, pointer)) {
        REXLOG_DEBUG("object refs: dropped a dereference of {:08X}, whose header names no "
                     "object of its own",
                     pointer);
        return;
    }
    if (sdk) sdk(ctx, base);
}
