#pragma once
#include <string_view>

// band3's own key binds: each a key the player can rebind on the SDK settings
// page's Keys section (generated_rows.h), saved as `name = "Key"`. Band3App
// registers them with rex::ui::RegisterBind as its dialogs are made, after the
// settings reference has been written and the launcher has shown, so the
// reference (launcher_cvars.h's WriteSettingsReference) lists them from here.

namespace band3::launcher {

struct Band3Bind {
    std::string_view name;
    // a key name rex::ui::ParseVirtualKey takes
    std::string_view key;
    std::string_view description;
};

inline constexpr Band3Bind kBand3Binds[] = {
    {"bind_pause_menu", "Escape", "Open band3's pause menu: resume, settings, the Instrument Lab, quit"},
    {"bind_instrument_lab", "F6", "Toggle the Instrument Lab"},
    {"bind_renderer", "F8",
     "Switch between the native and the emulated GPU's picture (renderer both only)"},
    {"bind_native_view", "F9", "Toggle the native view (experimental)"},
    {"bind_liveless_rooms", "F10", "Open or close the Liveless Rooms menu"},
    {"bind_music_video_earlier", "LBracket", "Show the playing music video 50 ms earlier"},
    {"bind_music_video_later", "RBracket", "Show the playing music video 50 ms later"},
    {"bind_visualizer_style", "Backslash",
     "Change the visualizer showing to its next style, kept for the song"},
    {"bind_visualizer_preset", "Slash",
     "Change the MilkDrop visualizer showing to its next preset, kept for the song"},
};

// the bind of that name, at compile time: a name not in kBand3Binds doesn't build
consteval const Band3Bind& Band3BindNamed(std::string_view name) {
    for (const Band3Bind& bind : kBand3Binds) {
        if (bind.name == name) return bind;
    }
    throw "not one of band3's binds";
}

}
