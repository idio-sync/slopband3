#pragma once
#include <initializer_list>
#include <string_view>
#include <utility>
#include <imgui.h>
#include "skin.h"
#include "theme.h"
#include "widgets.h"

// The theme's pieces (widgets.h) as ImGui items, for a window laid out with
// ImGui and driven by the mouse rather than a screen that places everything
// itself: the Instrument Lab's. Each takes its place at ImGui's cursor and
// answers ImGui's item questions (IsItemActive, IsItemHovered) after.

namespace band3::launcher::ui {

// ImGui's own pieces (tables, sliders, scrollbars, tooltips) in the theme's
// colours, over launcher_style.h's ApplyStyle for its sizes
void ApplyThemeStyle(ImGuiStyle& style);

class Controls {
public:
    explicit Controls(const Skin& skin) : skin_(skin) {}

    // a section's teal band across the window, `right` in smaller caps at its end
    void Heading(std::string_view text, std::string_view right = {}) const;

    // A button in caps, on the yellow bar while it's pressed, or in its own
    // colour (`tint`: a fret's, a pad's), which marks its lower edge otherwise.
    // True as it's let go, as ImGui's.
    bool Button(const char* label, ImU32 tint = 0) const;
    // the same, staying lit while `*on`; true when it changes
    bool Toggle(const char* label, bool* on, ImU32 tint = 0) const;
    // a toggle `width` wide (at 1280x720) in a key's own colours: light, or
    // dark for a sharp; true when clicked
    bool PianoKey(const char* label, bool on, bool sharp, float width) const;

    // A settings row across the window, on the yellow bar under the mouse.
    // Clicked: -1 left of its value's middle, by its left arrow, else 1; 0
    // when it wasn't. `look`'s `selected` and `arrows` are filled in here.
    int Row(const char* id, RowLook look, bool arrows) const;

    // a level with its label left of it and its value right, the bar `width`
    // wide (at 1280x720); Ctrl and a click types a value, as in ImGui's sliders
    bool Slider(const char* label, int* value, int low, int high, float width = 400) const;
    bool Slider(const char* label, float* value, float low, float high, float width = 400) const;

    // the table's column names, in the theme's caps on its teal
    void TableHeader() const;
    // hex or digits, each character as wide as the next, so a value that
    // changes doesn't shift what follows it
    void Digits(std::string_view text) const;
    // names and their values (Digits) along a line
    void Fields(std::initializer_list<std::pair<const char*, std::string_view>> fields) const;

private:
    bool Item(const char* label, bool on, ImU32 tint) const;
    // a slider of ImGui's `type`: `fraction` of the way up, over `steps` whole
    // numbers (0: not whole), its value `shown` right of it
    bool Level(const char* label, ImGuiDataType type, void* value, const void* low, const void* high,
               const char* format, float fraction, int steps, std::string_view shown, float width_720) const;

    const Skin& skin_;
};

}
