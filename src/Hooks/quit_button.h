#pragma once

struct PPCContext;

namespace band3::quit_button {

// Each frame, on the game thread (frame_counter.cpp's App::DrawRegular): when
// party_mode or party_hidden_items changes while the main menu is on screen
// (the host flipping it from the pause menu there), the main menu's buttons
// follow at once rather than the next time the menu shows. Elsewhere the
// menu's Enter applies them as it shows.
void RunFrame(PPCContext& ctx, uint8_t* base);

}
