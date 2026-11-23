#include "menu_shortcut_dialog.h"
#include "src/Game/party_mode.h"
#include "src/settings.h"

namespace band3::input {

void MenuShortcutDialog::OnDraw(ImGuiIO& io) {
    (void)io;
    const auto now = MenuShortcut::Clock::now();
    // not while party mode hides PC Menu: a guest's pad would get in this way
    const bool allowed =
        REXCVAR_GET(menu_shortcut) &&
        party::ChordAllowed(party::Hidden(REXCVAR_GET(party_mode), REXCVAR_GET(party_hidden_items)));
    const uint16_t buttons = allowed ? GameChordPads().Held(now) : 0;
    const MenuShortcutAction action = shortcut_.Update(buttons, now);
    if (action != MenuShortcutAction::kNone && on_action_) on_action_(action);
}

}
