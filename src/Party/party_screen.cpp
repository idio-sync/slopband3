#include "party_screen.h"

namespace band3::party_queue {

ScreenKind WhatToShow(const ScreenNow& now, const ScreenRules& rules) {
    const ScreenKind corner = rules.spot == ScreenSpot::kOff ? ScreenKind::kNone : ScreenKind::kCorner;
    if (now.in_song) return corner;
    // the players read these
    if (now.screen == "part_difficulty_screen") return ScreenKind::kNone;
    const bool library = now.screen == "song_select_screen";
    const bool board = rules.board && (now.locked || now.guests) && !now.failed &&
                       now.since_menus_s >= kStepAside && (library || (now.results && now.results_s >= kResultsFirst));
    if (board) return ScreenKind::kBoard;
    // The song list has a code of its own (song_pick_qr.h), the corner could
    // cover a score at the results, and an unlocked menu is being used
    return library || now.results || !now.locked ? ScreenKind::kNone : corner;
}

}  // namespace band3::party_queue
