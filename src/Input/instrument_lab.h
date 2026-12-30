#pragma once
#include <functional>
#include <imgui.h>
#include <rex/ui/imgui_dialog.h>
#include "virtual_instrument.h"
#include "src/Launcher/ui/motion.h"

namespace band3::launcher::ui {
class Controls;
class Skin;
}

namespace band3::input {

// The Instrument Lab (bind_instrument_lab, F6), a window over the game
// in the look of band3's menus (src/Launcher/ui), for the mouse alone: the
// game reads the controllers and the keyboard meanwhile. Its pages:
// - Virtual instrument: plays the virtual instrument with the mouse and shows
//   the exact report and capabilities it sends, to check how RB3 reads each
//   instrument
// - Connected instruments: each instrument the HID driver has open, its raw
//   reports next to what band3 sends, and a button to save a capture
// - MIDI drums: the MIDI port being played and what each recent note played
// - Pro instruments: per player, the instrument type RB3 sees and the Pro Keys /
//   Pro Guitar bytes band3 hands it
// - Microphones: what records each mic slot, how far the game has got with it,
//   and which mic the game gives each player
// - Lag: the extra lag the game builds in for each player's controller type
class InstrumentLabDialog : public rex::ui::ImGuiDialog {
public:
    // the menus' textures, read and ready to draw with; asked for as it draws
    using SkinGetter = std::function<const launcher::ui::Skin&()>;

    InstrumentLabDialog(rex::ui::ImGuiDrawer* imgui_drawer, SkinGetter skin);

    void Toggle() { visible_ = !visible_; }

protected:
    void OnDraw(ImGuiIO& io) override;

private:
    // the window itself, in whatever style OnDraw has set; whether the Virtual
    // instrument page showed
    bool DrawLab(const ImGuiIO& io, const launcher::ui::Skin& skin);
    // the title and the key that closes it, over `min`-`max`, the window
    void DrawHeader(ImDrawList* dl, ImVec2 min, ImVec2 max, const launcher::ui::Skin& skin);
    // the pages' names, picked with a click; returns how wide the list is
    float DrawPageList(ImDrawList* dl, ImVec2 at, const launcher::ui::Skin& skin);
    void DrawVirtualInstrument(const launcher::ui::Controls& ui, InstrumentInputs& in);

    SkinGetter skin_;
    bool visible_ = false;
    // the page showing, and the bar over its name
    int page_ = 0;
    launcher::ui::Glide glide_;
    // the scale the window was last placed at
    float scale_ = 0;
    // the Virtual instrument page was showing last frame, so its buttons may be held
    bool showing_virtual_ = false;
    int velocity_ = 100;
};

}
