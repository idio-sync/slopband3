#pragma once
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "launcher_settings.h"

// Rows for the settings made from the cvar registry rather than the table,
// so a setting band3 adds shows up without anyone editing a table:
//
// - Band3/Advanced/<group>: the Developer settings page behind Advanced
//   (Category::kDeveloper), a section per group, groups and rows by name.
//   Band3/Advanced/Retired's show nowhere.
// - Band3/<category>[/<sub>] settings the table doesn't have: a "More
//   settings" section at the end of their category, by name.
//   Band3/Graphics/Native's and Band3/Graphics/Emulated's show for the same
//   renderers as the table's rows of theirs.
// - every other registry category (the SDK's): the SDK settings page
//   (Category::kSdk), a section per category, by name. The key binds (a
//   category with a "Keybinds" part, KeybindKindOf), less the SDK's binds
//   band3 unregisters (bind_settings, bind_console...): band3's and the SDK's
//   own (Input/Keybinds/System, or plain Keybinds) are kKey rows in "Keys",
//   the controller's keys (Input/Keybinds/Controller) kKeyList rows in
//   "Controller keys", for any the table doesn't have (Controllers' Keyboard
//   keys page has them all). The SDK's settings a band3 row sets for the player
//   (window_width, draw_resolution_scale_x, gpu_plugin...) aren't shown.
//
// A row of the table's own setting is never made again, whatever its category.
// Each row is labelled with the setting's name (the detail panel gives its
// description) and drawn with a widget for its type: on and off, a number, a
// list of its allowed values, or text. Pure: the game fills the registry in
// from rex::cvar (launcher_cvars.h), tests by hand.

namespace band3::launcher {

// one registered cvar, as the registry describes it
struct RegistryCvar {
    std::string name;
    std::string category;
    ValueType type = ValueType::kString;
    std::optional<double> min;
    std::optional<double> max;
    std::vector<std::string> allowed;
    // for the settings reference (settings_reference.h)
    std::string description;
    std::string default_value;
    Lifecycle lifecycle = Lifecycle::kHotReload;
};

// where a band3 registry category's generated rows go: their category and
// section, and the renderers they show for
struct RowPlace {
    Category category = Category::kGame;
    std::string section;
    uint8_t renderers = kForAnyRenderer;
};

// nullopt for a registry category band3's settings don't show (band3's
// retired ones)
std::optional<RowPlace> PlaceFor(std::string_view category);

// the section the generated rows of a category other than Developer settings go in
inline constexpr std::string_view kMoreSettings = "More settings";
// the SDK settings page's section of key binds, a key each (the registry's
// Input/Keybinds/System: band3's and the SDK's)
inline constexpr std::string_view kKeysSection = "Keys";
// and of the controller's keys, lists of chords (Input/Keybinds/Controller)
inline constexpr std::string_view kControllerKeysSection = "Controller keys";
// the registry category rex::ui::RegisterBind gives a bind, band3's included,
// in the SDK as built (its keybinds.h says "Keybinds")
inline constexpr std::string_view kSystemKeybindsCategory = "Input/Keybinds/System";

// What a registry category's string settings are as key binds: a category
// "Keybinds", or with "Keybinds" as a part of its path ("Input/Keybinds/
// System"), holds them. Input/Keybinds/Controller's are lists of chords
// (key_names.h), the rest a key each (rex::ui::ParseVirtualKey's). The SDK
// settings page's section for them: Input/Keybinds/System's and Keybinds'
// are kKeysSection, Input/Keybinds/Controller's kControllerKeysSection, any
// other's "Keys (<its last part>)".
enum class KeybindKind { kNone, kKey, kKeyList };
KeybindKind KeybindKindOf(std::string_view category);
std::string KeybindsSection(std::string_view category);

// the order of sections: by name, whatever the case (rexglue v0.11's scopes are
// lower case, band3's sections not: apu, Controller keys, gpu, Keys)
bool SectionBefore(std::string_view a, std::string_view b);

class GeneratedRows {
public:
    // rows for every cvar in `registry` that PlaceFor places and `table`
    // doesn't already have, but the binds band3 unregisters
    GeneratedRows(std::span<const RegistryCvar> registry, std::span<const Setting> table);
    GeneratedRows(const GeneratedRows&) = delete;
    GeneratedRows& operator=(const GeneratedRows&) = delete;

    // the rows by category, section and name (Developer settings', then the SDK's, last).
    // Their string_views point into this object.
    std::span<const Setting> Rows() const { return rows_; }

private:
    // the rows' text, kept where it doesn't move
    std::string_view Keep(std::string text);

    std::deque<std::string> strings_;
    std::deque<std::vector<Choice>> choices_;
    std::vector<Setting> rows_;
};

// band3's key binds (band3_binds.h) `registry` doesn't have yet, added as
// RegisterBind would register them: before Band3App makes its dialogs (the
// settings reference), they aren't
void AddBand3Binds(std::vector<RegistryCvar>& registry);

// `table`'s rows, then `extra`'s: the Settings screen's whole table
std::vector<Setting> JoinTables(std::span<const Setting> table, std::span<const Setting> extra);

}
