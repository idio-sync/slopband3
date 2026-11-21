#pragma once
#include <cstdint>
#include <cstring>

struct PPCContext;

// Turn Off Controller in a player's overshell Options (overshell_power_off.cpp),
// for an Xbox 360 wireless controller or instrument that band3 reads itself
// (xbox360_wireless_driver.h).

namespace band3::overshell_power_off {

// the list item's symbol, and its text for a locale that has none
inline constexpr const char* kToken = "band3_power_off_controller";
inline constexpr const char* kLabel = "Turn Off Controller";

inline const char* FallbackName(const char* token) {
    return std::strcmp(token, kToken) == 0 ? kLabel : nullptr;
}

// {band3_can_power_off pad}: 1 when pad (0-3, LocalUser get_pad_num) is
// played on a controller band3 can turn off, else 0
void CanPowerOffHandler(PPCContext& ctx, uint8_t* base);

// {band3_power_off_controller pad}: turns that controller off; 1 when one was
void PowerOffHandler(PPCContext& ctx, uint8_t* base);

// the OvershellSlot whose view is updating (OvershellSlot::UpdateView, which
// sets its options list), or 0; game thread
uint32_t SlotUpdatingView();

}
