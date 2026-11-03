#pragma once

#include <cstdint>
#include <string>

struct PPCContext;

// A texture loaded from a file into a material of its own, as the game's
// DynamicTex (rb3-xenon meta_band/TexLoadPanel.cpp) does for album art: for
// band3's icons (origin_icons.cpp, music_video_marks.cpp). The material blends
// by the texture's alpha and ignores depth. Called from a hook, on the game's
// thread: the guest functions run on a stack below the hook's caller's frame.

namespace band3 {

// a DynamicTex showing the file `path` (an ARK path: ui/x.png is read as
// ui/gen/x.png_xbox), its material named mat_name; 0 if it didn't load
uint32_t LoadDynamicTex(PPCContext& ctx, uint8_t* base, const std::string& path,
                        const std::string& mat_name);

// its material
uint32_t DynamicTexMat(uint8_t* base, uint32_t dynamic_tex);

// deleted, with its material and texture
void FreeDynamicTex(PPCContext& ctx, uint8_t* base, uint32_t dynamic_tex);

}
