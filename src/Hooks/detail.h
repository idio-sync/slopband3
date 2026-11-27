#pragma once

#include <cstdint>

// The level of detail the game drops to, kept (detail.cpp).

namespace band3::detail {

// force_crowd_detail, around WorldCrowd::DrawShowing (vr_view.cpp's hook):
// the crowd's cards drawn from its sharpest picture. Returns what to hand
// back to EndCrowdDraw.
int32_t BeginCrowdDraw(uint8_t* base, uint32_t crowd);
void EndCrowdDraw(uint8_t* base, uint32_t crowd, int32_t had);

}  // namespace band3::detail
