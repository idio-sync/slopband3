#pragma once

// Defaults of the graphics settings that cost the most (settings.cpp), chosen
// when band3 is built, as renderer_default.h's is and for its reason: a phone's
// GPU has a fraction of a PC's power, and shares its battery and heat with the
// rest. All of them stay the player's to change. Both sets are here whatever
// is being built, so the unit tests can check them.

namespace band3::settings {

struct GraphicsDefaults {
    const char* frame_cap;
    int max_height;  // native_max_height: 0 = the window's
    bool fsr;
    bool depth_of_field;
    bool motion_blur;
};

inline constexpr GraphicsDefaults kPcGraphics{
    .frame_cap = "display",
    .max_height = 0,
    .fsr = false,
    .depth_of_field = true,
    .motion_blur = true,
};

inline constexpr GraphicsDefaults kPhoneGraphics{
    // the console's 60, not the display's (often 120): half the work
    .frame_cap = "60",
    // a phone's screen has up to 1440 lines, four times 720's pixels; FSR keeps
    // the notes' and text's edges sharp on the way up
    .max_height = 720,
    .fsr = true,
    // passes over the whole picture, which a phone's GPU, drawing in tiles, is
    // slow at. Bloom stays: the venues' lights look wrong without it
    .depth_of_field = false,
    .motion_blur = false,
};

#ifdef __ANDROID__
inline constexpr GraphicsDefaults kDefaultGraphics = kPhoneGraphics;
#else
inline constexpr GraphicsDefaults kDefaultGraphics = kPcGraphics;
#endif

}
