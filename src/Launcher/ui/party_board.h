#pragma once
#include <imgui.h>
#include "src/Net/song_pick_qr_model.h"
#include "src/Party/party_screen.h"

// The party queue on the game's screen (src/Party/party_screen.h), in the
// menus' type and colours. Drawing only. The page's scale is set first, to the
// game's picture (`frame`, in window pixels). `code` is the address's, null
// without one.

namespace band3::launcher::ui {

void DrawPartyScreen(ImDrawList* dl, ImVec2 window, const song_pick_qr::Rect& frame,
                     const party_queue::ScreenInfo& info, const song_pick_qr::Modules* code);

}  // namespace band3::launcher::ui
