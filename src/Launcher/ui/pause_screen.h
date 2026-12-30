#pragma once
#include <functional>
#include <optional>
#include <string>
#include <span>
#include <vector>
#include <imgui.h>
#include "box.h"
#include "motion.h"
#include "navigation.h"
#include "skin.h"

// band3's pause menu in game, as Rock Band 3's: its pause container over the
// darkened game, with Resume, Settings, Profiles, Calibration, Instrument Lab,
// Rooms (while Liveless Rooms or LAN Play is on), the web page (while the web
// server is up), Report a Bug and Quit Game in caps (Quit Game asks first).
// Driven by controllers, the keyboard and the mouse.

namespace band3::launcher::ui {

struct PauseHost {
    std::function<void()> resume;
    std::function<void()> settings;
    // who's signed in on each controller, to switch or sign out (profiles_screen.h)
    std::function<void()> profiles;
    // the calibration presets (calibration_screen.h)
    std::function<void()> calibration;
    std::function<void()> instrument_lab;
    // the Liveless Rooms menu's item, while liveless_rooms or LAN Play
    // (liveless) is on: the menu is LAN GAMES' too. Named LAN Play while
    // only LAN Play is (`lan_only`), where it opens the LAN's games.
    std::function<bool()> rooms_on;
    std::function<bool()> lan_only;
    std::function<void()> rooms;
    // the web page's item: its name ("RhythmVerse", "Song Browser"), or empty
    // for none (the web server off); opening it leaves the menu up
    std::function<std::string()> web_page_label;
    std::function<void()> open_web_page;
    // opens the Report a Bug screen; the game stays paused
    std::function<void()> report_bug;
    std::function<void()> quit;
    // what quitting loses, for the box that asks: a song playing, unsaved settings
    std::function<bool()> in_song;
    std::function<bool()> unsaved_settings;
};

class PauseScreen {
public:
    PauseScreen(Skin& skin, PauseHost host);

    // shown again: Resume selected, and the press that opened it isn't one.
    // `from_game`: opened over the playing game, so the darkening fades in
    // (back from Settings it's dark already)
    void Show(bool from_game = false);
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);
    // B or the pause bind: back to the game, or out of the box
    void Back();

private:
    enum class Item { kResume, kSettings, kProfiles, kCalibration, kInstrumentLab, kRooms, kWebPage, kReportBug,
                      kQuit };
    struct Entry {
        Item item;
        std::string label;
    };
    // this frame's items: the web page's only while it has a name
    std::vector<Entry> Entries() const;
    void Handle(Action action);
    void Pick(Item item);

    Skin& skin_;
    PauseHost host_;
    PadActions pads_;
    int selected_ = 0;
    // the frame's items (Draw), which Handle's selection indexes
    std::vector<Entry> entries_;
    // the selection bar, gliding to the item picked
    Glide glide_;
    std::optional<Box> box_;
    bool keyboard_hints_ = false;
    // the frame it was shown in: that frame's keys opened it
    int shown_frame_ = -1;
    // when the darkening started fading in: -1 for full, -2 for from the next frame
    double fade_start_ = -1;
};

}
