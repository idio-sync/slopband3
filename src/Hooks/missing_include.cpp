// A data file's #include of a file the game can't read crashed the game.
//
// DataArray::Load, meeting an #include or #merge node in a .dtb, takes the
// file from the macro table where an earlier load left it, or reads it with
// DataReadFile(FileMakePath(...), true), then reads the result's size without
// checking it. DataReadFile gives null when the file can't be read (it isn't
// in the game data, or its .ark part is missing or cut short), so the game
// read guest address 8: an access violation reading 0x100000008, at boot
// under SystemInit when it's one of the config files (the crash reported
// 2026-12-19, from a copy of the game missing files).
//
// This catches the null at that call, logs and shows which file it was and
// which file includes it, and closes band3, rather than crashing.

#include "src/sdk_compat/filesystem.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>

#include <SDL3/SDL_messagebox.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "src/Game/missing_include.h"
#include "src/config.h"
#include "src/exit_now.h"
#include "src/settings.h"

extern "C" void __imp__DataReadFile(PPCContext& ctx, uint8_t* base);

namespace {

// DataArray::Load's call of DataReadFile for an #include's or #merge's file,
// by return address
constexpr uint32_t kIncludeReturn = 0x8274D7F0;

// the files DataReadFile is reading on this thread, outermost first: the last
// is the one whose load reached an #include
thread_local std::vector<std::string> t_reading;

std::string GuestString(const uint8_t* base, uint32_t addr) {
    if (!addr) return {};
    const char* s = reinterpret_cast<const char*>(base + addr);
    return std::string(s, strnlen(s, 1024));
}

[[noreturn]] void Report(const std::string& included, const std::string& including) {
    const std::string message = band3::missing_include::Message(
        included, including, rex::string::PathToUTF8(band3::GameDataRoot()));
    REXLOG_ERROR("DataReadFile: can't read {}, which {} includes: the game data is missing files",
                 included, including.empty() ? std::string("a data file") : including);
    // no box for the test harness, which nobody watches
    if (REXCVAR_GET(test_port) == 0) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "band3", message.c_str(), nullptr);
    }
    band3::ExitNow(1);
}

}  // namespace

// DataReadFile(const char* file, bool dtb): the file's DataArray, or null
extern "C" REX_FUNC(DataReadFile)
{
    const uint32_t from = static_cast<uint32_t>(ctx.lr);
    std::string file = GuestString(base, ctx.r3.u32);
    const std::string including = from == kIncludeReturn && !t_reading.empty() ? t_reading.back() : std::string();
    t_reading.push_back(file);
    __imp__DataReadFile(ctx, base);
    t_reading.pop_back();
    if (from == kIncludeReturn && ctx.r3.u32 == 0) Report(file, including);
}
