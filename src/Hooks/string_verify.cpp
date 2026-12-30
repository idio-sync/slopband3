// Xbox Live's text check (XStringVerify), which passes every text here.
//
// RB3 has Live check each name before it goes to Rock Central (GoCentral): a
// battle's name and description when it's created (EditSetlistPanel), and the
// names of bands, characters and setlists when it checks one or uploads a
// profile's (XboxEntityUploader). No server answers the check any more, and the
// SDK fails it, so the game gave up there and none of it was sent. GoCentral has
// its own word list (profanity_list in its config, empty until its host fills
// it in).

#include <rex/kernel/types/status.h>
#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/types.h>

#include <cstdint>
#include <cstring>

#include "generated/band3_init.h"
#include "src/sdk_compat/kernel.h"

namespace {

namespace kx = rex::kernel;

// STRING_VERIFY_RESPONSE, packed: how many results (16 bits) and where they
// are; the results, an HRESULT for each text, follow it in the caller's buffer
constexpr uint32_t kResponse_Count = 0, kResponse_Results = 2, kResponseSize = 6;
constexpr uint32_t kResultSize = 4;  // HRESULT; 0 is a text that passed
constexpr uint32_t kMaxTexts = 0xFFFF;

uint32_t PassTexts(uint8_t* base, uint32_t count, uint32_t strings, uint32_t response_size,
                   uint32_t response) {
    if (!count || count > kMaxTexts || !strings || !response) return kx::X_ERROR_INVALID_PARAMETER;
    if (response_size < kResponseSize + count * kResultSize) return kx::X_ERROR_INSUFFICIENT_BUFFER;
    REX_STORE_U16(response + kResponse_Count, count);
    REX_STORE_U32(response + kResponse_Results, response + kResponseSize);
    std::memset(base + response + kResponseSize, 0, count * kResultSize);
    return kx::X_ERROR_SUCCESS;
}

}  // namespace

// XStringVerify(flags, locale, count, strings, response size, response, overlapped)
extern "C" REX_FUNC(XStringVerify) {
    const uint32_t count = ctx.r5.u32, overlapped = ctx.r9.u32;
    const uint32_t result = PassTexts(base, count, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32);
    REXLOG_INFO("Live text check: {} text(s) -> {}", count, result);
    ctx.r3.u64 = result;
    if (result != kx::X_ERROR_SUCCESS || !overlapped) return;
    // finished before it returns; the game asks the overlapped for the result
    rex::kernel::IOverlappedDispatcher* dispatcher = band3::sdk::Overlapped();
    if (!dispatcher) {
        ctx.r3.u64 = kx::X_ERROR_FUNCTION_FAILED;
        return;
    }
    dispatcher->Complete(overlapped, kx::CompletionOptions{.result = kx::X_ERROR_SUCCESS});
    ctx.r3.u64 = kx::X_ERROR_IO_PENDING;
}
