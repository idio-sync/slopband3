#pragma once

// touch_controls' default (settings.cpp), chosen when band3 is built, as
// renderer_default.h's is: on where the screen is what there is to play with.

namespace band3::settings {

#ifdef __ANDROID__
inline constexpr bool kDefaultTouchControls = true;
#else
inline constexpr bool kDefaultTouchControls = false;
#endif

}
