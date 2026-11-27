// Checks the settings' rows made from the cvar registry
// (src/Launcher/generated_rows.h): where each goes, in what order, and with
// which widget.

#include <doctest/doctest.h>
#include <algorithm>
#include <string>
#include <vector>
#include "src/Launcher/band3_binds.h"
#include "src/Launcher/generated_rows.h"
#include "src/Launcher/key_names.h"

using namespace band3::launcher;

namespace {

RegistryCvar Cvar(std::string name, std::string category, ValueType type = ValueType::kBool) {
    RegistryCvar c;
    c.name = std::move(name);
    c.category = std::move(category);
    c.type = type;
    return c;
}

constexpr Setting kTable[] = {
    {.cvar = "lang", .category = Category::kGame, .section = "Profile", .label = "Language",
     .widget = Widget::kCombo},
    {.cvar = "native_view_msaa", .category = Category::kGraphics, .section = "Quality",
     .label = "Anti-aliasing", .widget = Widget::kCombo},
};

std::vector<std::string> Names(std::span<const Setting> rows, Category category) {
    std::vector<std::string> names;
    for (const Setting& s : rows) {
        if (s.category == category) names.emplace_back(s.cvar);
    }
    return names;
}

const Setting* Row(std::span<const Setting> rows, std::string_view cvar) {
    return FindSetting(rows, cvar);
}

}

TEST_CASE("generated rows go where their category says") {
    CHECK(PlaceFor("Band3/Advanced/Native renderer")->category == Category::kAdvanced);
    CHECK(PlaceFor("Band3/Advanced/Native renderer")->section == "Native renderer");
    CHECK(PlaceFor("Band3/Advanced")->section == "Other");
    CHECK(PlaceFor("Band3/Game")->category == Category::kGame);
    CHECK(PlaceFor("Band3/Game")->section == kMoreSettings);
    CHECK(PlaceFor("Band3/Controllers/MIDI drums")->category == Category::kMidi);
    CHECK(PlaceFor("Band3/Controllers/MIDI drums")->section == kMoreSettings);
    CHECK(PlaceFor("Band3/Online")->category == Category::kOnline);
    CHECK(PlaceFor("Band3/Lights")->category == Category::kLights);
    CHECK(PlaceFor("Band3/Videos")->category == Category::kVideos);
    CHECK(PlaceFor("Band3/Audio")->category == Category::kAudio);

    // the renderer groups show for the same renderers as the table's rows of theirs
    const auto native = PlaceFor("Band3/Graphics/Native");
    CHECK(native->category == Category::kGraphics);
    CHECK(native->section == kMoreSettings);
    CHECK(native->renderers == (kForNative | kForBoth));
    const auto emulated = PlaceFor("Band3/Graphics/Emulated");
    CHECK(emulated->section == kMoreSettings);
    CHECK(emulated->renderers == (kForEmulated | kForBoth));
    CHECK(PlaceFor("Band3/Graphics")->renderers == kForAnyRenderer);

    // the SDK's settings go to their own page, a section per category, the
    // key binds (band3's and the SDK's) as Keys
    CHECK(PlaceFor("GPU")->category == Category::kSdk);
    CHECK(PlaceFor("GPU")->section == "GPU");
    CHECK(PlaceFor("GPU")->renderers == kForAnyRenderer);
    CHECK(PlaceFor("Kernel/Memory")->section == "Kernel/Memory");
    CHECK(PlaceFor("Keybinds")->category == Category::kSdk);
    CHECK(PlaceFor("Keybinds")->section == kKeysSection);
    // the SDK's as built: band3's and the SDK's binds, then the controller's keys
    CHECK(PlaceFor("Input/Keybinds/System")->category == Category::kSdk);
    CHECK(PlaceFor("Input/Keybinds/System")->section == "Keys");
    CHECK(PlaceFor("Input/Keybinds/Controller")->category == Category::kSdk);
    CHECK(PlaceFor("Input/Keybinds/Controller")->section == "Controller keys");
    CHECK(PlaceFor("Input/Keybinds/Mouse")->section == "Keys (Mouse)");
    CHECK(PlaceFor("Keybinds/Debug")->section == "Keys (Debug)");
    // the plain Input category isn't keys
    CHECK(PlaceFor("Input")->section == "Input");
    CHECK(PlaceFor("")->section == "Other");
    CHECK(PlaceFor("Band3x/Game")->category == Category::kSdk);
    CHECK_FALSE(PlaceFor("Band3"));
    // a band3 category none is for still shows, under Advanced; the retired ones nowhere
    CHECK(PlaceFor("Band3/Experiments")->category == Category::kAdvanced);
    CHECK(PlaceFor("Band3/Experiments")->section == "Experiments");
    CHECK_FALSE(PlaceFor("Band3/Advanced/Retired"));
}

TEST_CASE("a category is key binds by a Keybinds part of its path; the controller's are lists") {
    CHECK(KeybindKindOf("Keybinds") == KeybindKind::kKey);
    CHECK(KeybindKindOf("Input/Keybinds/System") == KeybindKind::kKey);
    CHECK(KeybindKindOf("Input/Keybinds/Controller") == KeybindKind::kKeyList);
    CHECK(KeybindKindOf("Input/Keybinds/Mouse") == KeybindKind::kKey);
    CHECK(KeybindKindOf("Input/Keybinds") == KeybindKind::kKey);
    CHECK(KeybindKindOf("Keybinds/Controller") == KeybindKind::kKey);
    // a part, not a piece of one
    CHECK(KeybindKindOf("Input") == KeybindKind::kNone);
    CHECK(KeybindKindOf("") == KeybindKind::kNone);
    CHECK(KeybindKindOf("Input/MyKeybinds") == KeybindKind::kNone);
    CHECK(KeybindKindOf("Keybindsx/System") == KeybindKind::kNone);
    CHECK(KeybindKindOf("keybinds") == KeybindKind::kNone);
    CHECK(KeybindsSection("Input/Keybinds/System") == kKeysSection);
    CHECK(KeybindsSection("Keybinds") == kKeysSection);
    CHECK(KeybindsSection("Input/Keybinds/Controller") == kControllerKeysSection);
    CHECK(KeybindsSection("Input/Keybinds") == "Keys (Keybinds)");
}

TEST_CASE("the Advanced category lists Band3/Advanced's settings by group, then by name") {
    const std::vector<RegistryCvar> registry = {
        Cvar("test_port", "Band3/Advanced/Test harness", ValueType::kInt),
        Cvar("native_view_backend", "Band3/Advanced/Native renderer", ValueType::kString),
        Cvar("autoplay", "Band3/Advanced/Test harness"),
        Cvar("dred", "Band3/Advanced/Logging"),
        Cvar("native_math", "Band3/Advanced/Game code"),
        Cvar("main_heap_size", "Band3/Advanced/Memory", ValueType::kInt),
        Cvar("char_heap_size", "Band3/Advanced/Memory", ValueType::kInt),
        // not Advanced, or not band3's
        Cvar("fast_start", "Band3/Game"),
        Cvar("vsync", "GPU"),
    };
    const GeneratedRows generated(registry, kTable);
    const auto rows = generated.Rows();
    CHECK(Names(rows, Category::kAdvanced) ==
          std::vector<std::string>{"native_math", "dred", "char_heap_size", "main_heap_size",
                                   "native_view_backend", "autoplay", "test_port"});
    CHECK(SectionsOf(rows, Category::kAdvanced) ==
          std::vector<std::string_view>{"Game code", "Logging", "Memory", "Native renderer",
                                        "Test harness"});
    // labelled by name, the detail panel giving the description
    CHECK(Row(rows, "dred")->label == "dred");
    // the SDK's on its own page, after Advanced
    CHECK(Row(rows, "vsync")->category == Category::kSdk);
    CHECK(rows.back().cvar == "vsync");
}

TEST_CASE("a new band3 setting shows without a table entry") {
    std::vector<RegistryCvar> registry = {Cvar("dred", "Band3/Advanced/Logging")};
    {
        const GeneratedRows before(registry, kTable);
        CHECK_FALSE(Row(before.Rows(), "native_new_switch"));
    }
    registry.push_back(Cvar("native_new_switch", "Band3/Advanced/Native renderer"));
    const GeneratedRows after(registry, kTable);
    REQUIRE(Row(after.Rows(), "native_new_switch"));
    CHECK(Row(after.Rows(), "native_new_switch")->section == "Native renderer");
}

TEST_CASE("settings a screen of their own sets get no generated row") {
    const std::vector<RegistryCvar> registry = {
        Cvar("hidden_characters", "Band3/Game", ValueType::kString),
        Cvar("favorite_characters", "Band3/Game", ValueType::kString),
        Cvar("party_hidden_items", "Band3/Game", ValueType::kString),
        Cvar("fast_start", "Band3/Game"),
    };
    const GeneratedRows rows(registry, kTable);
    CHECK_FALSE(Row(rows.Rows(), "hidden_characters"));
    CHECK_FALSE(Row(rows.Rows(), "favorite_characters"));
    CHECK_FALSE(Row(rows.Rows(), "party_hidden_items"));
    CHECK(Row(rows.Rows(), "fast_start"));
}

TEST_CASE("the table's own settings aren't generated again; the rest go to More settings") {
    const std::vector<RegistryCvar> registry = {
        Cvar("lang", "Band3/Game", ValueType::kString),
        Cvar("native_view_msaa", "Band3/Graphics/Native", ValueType::kInt),
        Cvar("native_new_limit", "Band3/Graphics/Native", ValueType::kInt),
        Cvar("menu_shortcut", "Band3/Controllers"),
        Cvar("midi_drums_notes", "Band3/Controllers/MIDI drums", ValueType::kString),
        Cvar("liveless_rooms", "Band3/Online"),
        Cvar("debug_overlay", "Band3/Graphics"),
    };
    const GeneratedRows generated(registry, kTable);
    const auto rows = generated.Rows();
    CHECK_FALSE(Row(rows, "lang"));
    CHECK_FALSE(Row(rows, "native_view_msaa"));
    CHECK(Names(rows, Category::kControllers) == std::vector<std::string>{"menu_shortcut"});
    CHECK(Names(rows, Category::kMidi) == std::vector<std::string>{"midi_drums_notes"});
    CHECK(Row(rows, "menu_shortcut")->section == kMoreSettings);
    CHECK(Row(rows, "liveless_rooms")->category == Category::kOnline);
    CHECK(Row(rows, "debug_overlay")->section == kMoreSettings);
    CHECK(Row(rows, "native_new_limit")->section == kMoreSettings);
    CHECK(Row(rows, "native_new_limit")->renderers == (kForNative | kForBoth));

    // joined after the table, they extend its sections and add their own at the end
    const auto joined = JoinTables(kTable, rows);
    CHECK(SectionsOf(joined, Category::kGraphics) ==
          std::vector<std::string_view>{"Quality", kMoreSettings});
    CHECK(joined.front().cvar == "lang");
}

TEST_CASE("each type gets its widget") {
    RegistryCvar ranged = Cvar("native_view_shadow_scale", "Band3/Advanced/Native renderer",
                               ValueType::kInt);
    ranged.min = 1;
    ranged.max = 4;
    RegistryCvar open = Cvar("native_slow_frame_ms", "Band3/Advanced/Native renderer",
                             ValueType::kInt);
    open.min = 0;
    RegistryCvar choices = Cvar("emulated_gpu", "Band3/Advanced/Old", ValueType::kString);
    choices.allowed = {"", "on", "off"};
    RegistryCvar speed = Cvar("speed", "Band3/Advanced/Game code", ValueType::kFloat);
    speed.min = 0.1;
    speed.max = 10;
    const std::vector<RegistryCvar> registry = {
        Cvar("dred", "Band3/Advanced/Logging"),
        ranged,
        open,
        choices,
        Cvar("liveless_gateway", "Band3/Advanced/Test harness", ValueType::kString),
        speed,
        Cvar("lastfm_api_key", "Band3/Advanced/Scrobbling", ValueType::kString),
        Cvar("lastfm_api_secret", "Band3/Advanced/Scrobbling", ValueType::kString),
    };
    const GeneratedRows generated(registry, kTable);
    const auto rows = generated.Rows();
    CHECK(Row(rows, "dred")->widget == Widget::kCheckbox);

    const Setting* shadow = Row(rows, "native_view_shadow_scale");
    CHECK(shadow->widget == Widget::kIntStepper);
    REQUIRE(shadow->range);
    CHECK(shadow->range->min == 1);
    CHECK(shadow->range->max == 4);
    // a limit on one side only isn't a range to clamp to
    CHECK(Row(rows, "native_slow_frame_ms")->widget == Widget::kIntStepper);
    CHECK_FALSE(Row(rows, "native_slow_frame_ms")->range);

    const Setting* combo = Row(rows, "emulated_gpu");
    CHECK(combo->widget == Widget::kCombo);
    REQUIRE(combo->choices.size() == 3);
    CHECK(combo->choices[0].value == "");
    CHECK(combo->choices[0].label == "(empty)");
    CHECK(combo->choices[2].label == "off");

    CHECK(Row(rows, "liveless_gateway")->widget == Widget::kText);
    CHECK(Row(rows, "speed")->widget == Widget::kFloatInput);
    CHECK(Row(rows, "speed")->range->max == 10);
    // a secret is a password; the key that goes with it isn't
    CHECK(Row(rows, "lastfm_api_secret")->widget == Widget::kPassword);
    CHECK(Row(rows, "lastfm_api_key")->widget == Widget::kText);
}

TEST_CASE("a setting read only as band3 starts can't be changed on the launcher either") {
    RegistryCvar reference = Cvar("settings_reference", "Band3/Advanced/Startup", ValueType::kString);
    reference.lifecycle = Lifecycle::kInitOnly;
    const std::vector<RegistryCvar> registry = {reference, Cvar("dred", "Band3/Advanced/Logging")};
    const GeneratedRows generated(registry, kTable);
    CHECK(Row(generated.Rows(), "settings_reference")->command_line_only);
    CHECK_FALSE(Row(generated.Rows(), "dred")->command_line_only);

    class Store : public CvarStore {
    public:
        std::string Get(std::string_view) const override { return ""; }
        bool Set(std::string_view, std::string_view) override { return true; }
    } store;
    Environment env;
    for (const char* name : {"settings_reference", "dred"}) {
        CvarFacts f;
        f.exists = true;
        env.cvars[name] = f;
    }
    env.cvars["settings_reference"].lifecycle = Lifecycle::kInitOnly;
    SettingsModel launcher(generated.Rows(), env, store);
    CHECK(launcher.ReadOnly("settings_reference"));
    CHECK_FALSE(launcher.Set("settings_reference", "out.md"));
    CHECK_FALSE(launcher.ReadOnly("dred"));
}

TEST_CASE("the SDK's settings make their own page, a section per category, by name") {
    RegistryCvar max_frames = Cvar("audio_max_frames", "Audio", ValueType::kInt);
    const std::vector<RegistryCvar> registry = {
        Cvar("vsync_override", "GPU"),
        max_frames,
        Cvar("d3d12_debug", "GPU"),
        Cvar("dred", "Band3/Advanced/Logging"),
        // the table has it: never made again, whatever its category
        Cvar("native_view_msaa", "GPU", ValueType::kInt),
    };
    const GeneratedRows generated(registry, kTable);
    const auto rows = generated.Rows();
    CHECK(Names(rows, Category::kSdk) ==
          std::vector<std::string>{"audio_max_frames", "d3d12_debug", "vsync_override"});
    CHECK(SectionsOf(rows, Category::kSdk) == std::vector<std::string_view>{"Audio", "GPU"});
    CHECK(Row(rows, "native_view_msaa") == nullptr);
    CHECK(Row(rows, "audio_max_frames")->widget == Widget::kIntStepper);
    CHECK(Row(rows, "d3d12_debug")->label == "d3d12_debug");
    CHECK(IsSdkRow(*Row(rows, "d3d12_debug")));
    CHECK_FALSE(IsSdkRow(*Row(rows, "dred")));
    // the page isn't a category of the list, nor in Advanced
    CHECK(std::ranges::find(Categories(), Category::kSdk) == Categories().end());
    CHECK(Names(rows, Category::kAdvanced) == std::vector<std::string>{"dred"});
}

TEST_CASE("every key bind is a Keys row of its own widget, but the binds band3 unregisters") {
    RegistryCvar choices = Cvar("bind_mode", "Keybinds", ValueType::kString);
    choices.allowed = {"hold", "toggle"};
    const std::vector<RegistryCvar> registry = {
        Cvar("bind_pause_menu", "Keybinds", ValueType::kString),
        Cvar("bind_instrument_lab", "Keybinds", ValueType::kString),
        Cvar("bind_settings", "Keybinds", ValueType::kString),
        Cvar("bind_debug_overlay", "Keybinds", ValueType::kString),
        Cvar("bind_console", "Keybinds", ValueType::kString),
        Cvar("bind_achievements", "Keybinds", ValueType::kString),
        Cvar("bind_repeat", "Keybinds", ValueType::kBool),
        choices,
        Cvar("window_title", "Display", ValueType::kString),
    };
    const GeneratedRows generated(registry, kTable);
    const auto rows = generated.Rows();
    CHECK(Names(rows, Category::kSdk) ==
          std::vector<std::string>{"window_title", "bind_instrument_lab", "bind_mode",
                                   "bind_pause_menu", "bind_repeat"});
    CHECK(Row(rows, "bind_pause_menu")->section == kKeysSection);
    CHECK(Row(rows, "bind_pause_menu")->widget == Widget::kKey);
    CHECK(Row(rows, "bind_instrument_lab")->widget == Widget::kKey);
    // a key is a string; anything else in Keybinds keeps its type's widget
    CHECK(Row(rows, "bind_repeat")->widget == Widget::kCheckbox);
    CHECK(Row(rows, "bind_mode")->widget == Widget::kCombo);
    // text elsewhere is text
    CHECK(Row(rows, "window_title")->widget == Widget::kText);
    for (const char* gone : {"bind_settings", "bind_debug_overlay", "bind_console", "bind_achievements"}) {
        CHECK_MESSAGE(Row(rows, gone) == nullptr, gone);
    }
}

TEST_CASE("the SDK's binds as built: System's are Keys, a key each; Controller's are Controller keys, lists") {
    const std::vector<RegistryCvar> registry = {
        Cvar("bind_pause_menu", "Input/Keybinds/System", ValueType::kString),
        Cvar("bind_renderer", "Input/Keybinds/System", ValueType::kString),
        Cvar("bind_console", "Input/Keybinds/System", ValueType::kString),
        Cvar("bind_settings", "Input/Keybinds/System", ValueType::kString),
        Cvar("keybind_b", "Input/Keybinds/Controller", ValueType::kString),
        Cvar("keybind_a", "Input/Keybinds/Controller", ValueType::kString),
        Cvar("mnk_mode", "Input", ValueType::kString),
    };
    const GeneratedRows generated(registry, kTable);
    const auto rows = generated.Rows();
    // sections by name: Controller keys, Input, Keys
    CHECK(Names(rows, Category::kSdk) ==
          std::vector<std::string>{"keybind_a", "keybind_b", "mnk_mode", "bind_pause_menu", "bind_renderer"});
    CHECK(Row(rows, "bind_pause_menu")->section == kKeysSection);
    CHECK(Row(rows, "bind_pause_menu")->widget == Widget::kKey);
    CHECK(Row(rows, "bind_renderer")->widget == Widget::kKey);
    CHECK(Row(rows, "keybind_a")->section == kControllerKeysSection);
    CHECK(Row(rows, "keybind_a")->widget == Widget::kKeyList);
    CHECK(Row(rows, "keybind_b")->widget == Widget::kKeyList);
    CHECK(Row(rows, "mnk_mode")->widget == Widget::kText);
    // the binds band3 unregisters still go, whatever their category
    CHECK(Row(rows, "bind_console") == nullptr);
    CHECK(Row(rows, "bind_settings") == nullptr);
    // band3's own categories never make key rows
    const std::vector<RegistryCvar> band3 = {Cvar("odd_keys", "Band3/Keybinds", ValueType::kString)};
    const GeneratedRows ours(band3, kTable);
    CHECK(Row(ours.Rows(), "odd_keys")->widget == Widget::kText);
}

TEST_CASE("the SDK's settings a band3 row sets aren't on the SDK page") {
    const std::vector<RegistryCvar> registry = {
        Cvar("window_width", "UI/Window", ValueType::kInt),
        Cvar("window_height", "UI/Window", ValueType::kInt),
        Cvar("video_mode_width", "Display", ValueType::kInt),
        Cvar("video_mode_height", "Display", ValueType::kInt),
        Cvar("video_mode_refresh_rate", "Display", ValueType::kFloat),
        Cvar("draw_resolution_scale_x", "GPU", ValueType::kInt),
        Cvar("draw_resolution_scale_y", "GPU", ValueType::kInt),
        Cvar("gpu_plugin", "GPU", ValueType::kString),
        Cvar("query_occlusion_fake_sample_count", "GPU", ValueType::kInt),
        Cvar("d3d12_debug", "UI/D3D12"),
    };
    const GeneratedRows generated(registry, kTable);
    // a refresh rate the player sets is kept over the frame cap's, so it stays
    CHECK(Names(generated.Rows(), Category::kSdk) ==
          std::vector<std::string>{"video_mode_refresh_rate", "d3d12_debug"});
}

// the same on rexglue v0.11, by the names its registry lists them under
// (rex::cvar::SdkRegistry: band3's v0.10 name where it keeps one, else the
// full name)
TEST_CASE("the SDK's settings a band3 row sets aren't on the SDK page, by v0.11's names") {
    const std::vector<RegistryCvar> registry = {
        Cvar("window_width", "ui", ValueType::kInt),
        Cvar("window_height", "ui", ValueType::kInt),
        Cvar("ui.video_mode_width", "ui", ValueType::kInt),
        Cvar("ui.video_mode_height", "ui", ValueType::kInt),
        Cvar("ui.video_mode_refresh_rate", "ui", ValueType::kFloat),
        Cvar("gpu.driver", "gpu", ValueType::kString),
        Cvar("gpu.xenos.query_occlusion_fake_sample_count", "gpu.xenos", ValueType::kInt),
        // Render scale sets both (band3's resolution_scale, resolution_scale.h)
        Cvar("gpu.resolution_scale_x", "gpu", ValueType::kInt),
        Cvar("gpu.resolution_scale_y", "gpu", ValueType::kInt),
        Cvar("gpu.present_dither", "gpu"),
    };
    const GeneratedRows generated(registry, kTable);
    CHECK(Names(generated.Rows(), Category::kSdk) ==
          std::vector<std::string>{"gpu.present_dither", "ui.video_mode_refresh_rate"});
}

// v0.11's overlay hotkeys band3 locks unbound (sdk_overlays.h), as main drops
// v0.10's binds for them: they'd change nothing
TEST_CASE("the SDK's overlay hotkeys aren't on the SDK page") {
    const std::vector<RegistryCvar> registry = {
        Cvar("ui.bind.settings", "Input/Keybinds/System", ValueType::kString),
        Cvar("ui.bind.debug", "Input/Keybinds/System", ValueType::kString),
        Cvar("ui.bind.console", "Input/Keybinds/System", ValueType::kString),
        Cvar("ui.bind.achievements", "Input/Keybinds/System", ValueType::kString),
        Cvar("bind_pause_menu", "Input/Keybinds/System", ValueType::kString),
    };
    const GeneratedRows generated(registry, kTable);
    CHECK(Names(generated.Rows(), Category::kSdk) == std::vector<std::string>{"bind_pause_menu"});
}

TEST_CASE("band3's key binds join a registry that hasn't got them yet, as RegisterBind registers them") {
    std::vector<RegistryCvar> registry = {
        Cvar("bind_pause_menu", std::string(kSystemKeybindsCategory), ValueType::kString),
        Cvar("d3d12_debug", "UI/D3D12"),
    };
    registry[0].default_value = "Escape";
    AddBand3Binds(registry);
    CHECK(registry.size() == 1 + std::size(kBand3Binds));
    // not twice
    CHECK(std::ranges::count(registry, std::string("bind_pause_menu"), &RegistryCvar::name) == 1);
    const auto renderer = std::ranges::find(registry, std::string("bind_renderer"), &RegistryCvar::name);
    REQUIRE(renderer != registry.end());
    CHECK(renderer->default_value == "F8");
    CHECK(renderer->type == ValueType::kString);
    CHECK_FALSE(renderer->description.empty());

    const GeneratedRows generated(registry, kTable);
    for (const Band3Bind& bind : kBand3Binds) {
        const Setting* row = Row(generated.Rows(), bind.name);
        REQUIRE_MESSAGE(row != nullptr, bind.name);
        CHECK(row->section == kKeysSection);
        CHECK(row->widget == Widget::kKey);
    }
}

TEST_CASE("band3's key binds have names of their own and keys the SDK reads") {
    std::vector<std::string_view> names;
    for (const Band3Bind& bind : kBand3Binds) {
        CHECK(bind.name.starts_with("bind_"));
        CHECK_MESSAGE(SdkKeyCode(bind.key) != 0, bind.key);
        CHECK(std::ranges::find(names, bind.name) == names.end());
        names.push_back(bind.name);
    }
    static_assert(Band3BindNamed("bind_renderer").key == "F8");
}

TEST_CASE("the SDK's settings read only as band3 starts are changed on the launcher, for the next start") {
    RegistryCvar backend = Cvar("gpu_backend", "GPU", ValueType::kString);
    backend.lifecycle = Lifecycle::kInitOnly;
    RegistryCvar reference = Cvar("settings_reference", "Band3/Advanced/Startup", ValueType::kString);
    reference.lifecycle = Lifecycle::kInitOnly;
    const std::vector<RegistryCvar> registry = {backend, reference};
    const GeneratedRows generated(registry, kTable);
    CHECK_FALSE(Row(generated.Rows(), "gpu_backend")->command_line_only);
    CHECK(Row(generated.Rows(), "settings_reference")->command_line_only);

    class Store : public CvarStore {
    public:
        std::string Get(std::string_view) const override { return ""; }
        bool Set(std::string_view, std::string_view) override { return true; }
    } store;
    Environment env;
    for (const char* name : {"gpu_backend", "settings_reference"}) {
        CvarFacts f;
        f.exists = true;
        f.lifecycle = Lifecycle::kInitOnly;
        env.cvars[name] = f;
    }
    SettingsModel launcher(generated.Rows(), env, store);
    CHECK_FALSE(launcher.ReadOnly("gpu_backend"));
    CHECK(launcher.Set("gpu_backend", "vulkan"));
    CHECK(launcher.ReadOnly("settings_reference"));

    env.in_game = true;
    SettingsModel in_game(generated.Rows(), env, store);
    CHECK(in_game.ReadOnly("gpu_backend"));
    CHECK_FALSE(in_game.Set("gpu_backend", "vulkan"));
    CHECK(in_game.NextStartOnly("gpu_backend"));
}