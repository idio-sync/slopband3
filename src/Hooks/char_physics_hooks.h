#pragma once

#include <cstdint>

// The game-side half of char_physics.h (char_physics.cpp).

namespace band3::char_physics {

// App::DrawRegular, once a frame: counts the frames the game's clock moved on
// (paused ones don't count), the clock every object's steps are taken from
void CountFrame(uint8_t* base);

// While CharLookAt::Poll or CharIKHead::Poll runs, the guest address of the
// filter whose per-poll blend is replaced, and the share it gets instead
// (math.cpp's _Interp_Vector3)
extern thread_local uint32_t t_filter_dst;
extern thread_local double t_filter_share;

inline double FilterShare(uint32_t dst, double share) {
    return t_filter_dst != 0 && dst == t_filter_dst ? t_filter_share : share;
}

}  // namespace band3::char_physics
