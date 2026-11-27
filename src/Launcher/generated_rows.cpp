#include "generated_rows.h"
#include <algorithm>
#include <tuple>
#include "band3_binds.h"

namespace band3::launcher {

namespace {

constexpr std::string_view kBand3 = "Band3/";
constexpr std::string_view kAdvancedPrefix = "Advanced/";

// the registry's secrets, which the registry can't mark: passwords, so never
// shown or logged (SettingsModel::Secret)
constexpr std::string_view kSecrets[] = {"lastfm_api_secret"};

// the key binds' registry category, or a part of its path: "Keybinds" in
// rex/ui/keybinds.h; "Input/Keybinds/System" (band3's and the SDK's binds) and
// "Input/Keybinds/Controller" (mnk_mode's pad buttons) in the SDK as built
constexpr std::string_view kKeybinds = "Keybinds";
constexpr std::string_view kControllerKeybinds = "Input/Keybinds/Controller";

// the SDK's binds band3 unregisters as its dialogs are made (Band3App::
// CreateSettings): their overlays are gone, so their keys do nothing
constexpr std::string_view kDroppedBinds[] = {"bind_settings", "bind_debug_overlay",
                                              "bind_console", "bind_achievements",
                                              // rexglue v0.11's, locked unbound
                                              // (sdk_overlays.h)
                                              "ui.bind.settings", "ui.bind.debug",
                                              "ui.bind.console", "ui.bind.achievements"};

// the SDK's settings a row of band3's sets for the player, so the SDK page
// leaves them out rather than show a second way to the same thing, or one
// band3 overrides
constexpr std::string_view kBand3OwnedSdkSettings[] = {
    // Display > Window size (resolution) sets the window and the game's video mode
    "window_width", "window_height", "video_mode_width", "video_mode_height",
    // Graphics > Render scale (resolution_scale) sets both
    "draw_resolution_scale_x", "draw_resolution_scale_y",
    // Graphics > Renderer picks it as band3 starts (Band3App::OnPreSetup):
    // none with renderer native, xenos when empty otherwise
    "gpu_plugin",
    // native_query_sample_count's default answers the occlusion queries with
    // either GPU, so this is read only when that's set to 0 or more
    "query_occlusion_fake_sample_count",
    // the same on rexglue v0.11, by the names rex::cvar::SdkRegistry gives
    // them (window_width and window_height keep theirs): Window size is its
    // ui.resolution, Renderer picks gpu.driver (band3's or the emulated GPU)
    "ui.video_mode_width", "ui.video_mode_height", "gpu.driver",
    "gpu.xenos.query_occlusion_fake_sample_count",
    // Render scale is band3's resolution_scale, which sets both
    // (src/Render/v011/resolution_scale.h)
    "gpu.resolution_scale_x", "gpu.resolution_scale_y",
};

// band3's settings a screen of their own sets (lists of names, no use as a text
// field): the Characters screen (Game > Characters) and the Party mode items
// screen (under party_mode)
constexpr std::string_view kScreenOwnedSettings[] = {"hidden_characters", "favorite_characters",
                                                     "party_hidden_items"};

// where a registry category's rows go: the first that starts it
struct RegistryPlace {
    std::string_view prefix;
    Category category;
};
constexpr RegistryPlace kRegistryPlaces[] = {
    {"Controllers/MIDI", Category::kMidi},
    {"Game", Category::kGame},
    {"Graphics", Category::kGraphics},
    {"Audio", Category::kAudio},
    {"Controllers", Category::kControllers},
    {"Online", Category::kOnline},
    {"Lights", Category::kLights},
    {"Videos", Category::kVideos},
};

}

KeybindKind KeybindKindOf(std::string_view category) {
    bool keybinds = false;
    for (std::string_view rest = category; !keybinds;) {
        const size_t slash = rest.find('/');
        keybinds = rest.substr(0, slash) == kKeybinds;
        if (slash == std::string_view::npos) break;
        rest.remove_prefix(slash + 1);
    }
    if (!keybinds) return KeybindKind::kNone;
    return category == kControllerKeybinds ? KeybindKind::kKeyList : KeybindKind::kKey;
}

std::string KeybindsSection(std::string_view category) {
    if (category == kControllerKeybinds) return std::string(kControllerKeysSection);
    if (category == kKeybinds || category == kSystemKeybindsCategory) return std::string(kKeysSection);
    const size_t slash = category.rfind('/');
    const std::string_view last = slash == std::string_view::npos ? category : category.substr(slash + 1);
    return std::string(kKeysSection) + " (" + std::string(last) + ")";
}

std::optional<RowPlace> PlaceFor(std::string_view category) {
    // band3's, though none of its settings is in "Band3" itself
    if (category == kBand3.substr(0, kBand3.size() - 1)) return std::nullopt;
    // the SDK's, on their own page: a section per registry category, the key
    // binds' (band3's too) named for what they are
    if (!category.starts_with(kBand3)) {
        if (KeybindKindOf(category) != KeybindKind::kNone) {
            return RowPlace{Category::kSdk, KeybindsSection(category)};
        }
        return RowPlace{Category::kSdk, category.empty() ? "Other" : std::string(category)};
    }
    const std::string_view rest = category.substr(kBand3.size());
    if (rest.empty() || rest == "Advanced/Retired") return std::nullopt;
    if (rest == "Advanced") return RowPlace{Category::kAdvanced, "Other"};
    if (rest.starts_with(kAdvancedPrefix)) {
        return RowPlace{Category::kAdvanced, std::string(rest.substr(kAdvancedPrefix.size()))};
    }
    // the native renderer's and the emulated GPU's, for the renderers the
    // table's rows of theirs are
    if (rest == "Graphics/Native") {
        return RowPlace{Category::kGraphics, std::string(kMoreSettings), kForNative | kForBoth};
    }
    if (rest == "Graphics/Emulated") {
        return RowPlace{Category::kGraphics, std::string(kMoreSettings), kForEmulated | kForBoth};
    }
    for (const RegistryPlace& place : kRegistryPlaces) {
        if (rest.starts_with(place.prefix)) {
            return RowPlace{place.category, std::string(kMoreSettings)};
        }
    }
    // a category of band3's none is for: Advanced, so nothing of band3's is
    // left to the SDK's settings alone
    return RowPlace{Category::kAdvanced, std::string(rest)};
}

bool SectionBefore(std::string_view a, std::string_view b) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
    return std::ranges::lexicographical_compare(a, b, {}, lower, lower);
}

std::string_view GeneratedRows::Keep(std::string text) {
    return strings_.emplace_back(std::move(text));
}

GeneratedRows::GeneratedRows(std::span<const RegistryCvar> registry,
                             std::span<const Setting> table) {
    struct Placed {
        const RegistryCvar* cvar;
        RowPlace place;
    };
    std::vector<Placed> placed;
    for (const RegistryCvar& cvar : registry) {
        if (FindSetting(table, cvar.name)) continue;
        if (std::ranges::find(kDroppedBinds, cvar.name) != std::end(kDroppedBinds)) continue;
        if (std::ranges::find(kBand3OwnedSdkSettings, cvar.name) != std::end(kBand3OwnedSdkSettings))
            continue;
        if (std::ranges::find(kScreenOwnedSettings, cvar.name) != std::end(kScreenOwnedSettings))
            continue;
        if (auto place = PlaceFor(cvar.category)) placed.push_back({&cvar, std::move(*place)});
    }
    std::ranges::sort(placed, [](const Placed& a, const Placed& b) {
        if (a.place.category != b.place.category) return a.place.category < b.place.category;
        if (SectionBefore(a.place.section, b.place.section)) return true;
        if (SectionBefore(b.place.section, a.place.section)) return false;
        return a.cvar->name < b.cvar->name;
    });

    for (const Placed& p : placed) {
        const RegistryCvar& c = *p.cvar;
        Setting row{.cvar = Keep(c.name),
                    .category = p.place.category,
                    .section = Keep(p.place.section),
                    .label = {},
                    .widget = Widget::kText,
                    .renderers = p.place.renderers};
        row.label = row.cvar;
        // the SDK's are changed on the launcher, for the next start, as its
        // own settings window let them be (SettingsModel::ReadOnly in game)
        row.command_line_only = c.lifecycle == Lifecycle::kInitOnly && !IsSdkRow(row);
        const bool bounded = c.min && c.max && *c.min < *c.max;
        switch (c.type) {
        case ValueType::kBool: row.widget = Widget::kCheckbox; break;
        case ValueType::kInt:
            row.widget = Widget::kIntStepper;
            if (bounded) row.range = Range{*c.min, *c.max, 1};
            break;
        case ValueType::kFloat:
            row.widget = Widget::kFloatInput;
            if (bounded) row.range = Range{*c.min, *c.max, 0};
            break;
        case ValueType::kString:
            if (!c.allowed.empty()) {
                std::vector<Choice>& choices = choices_.emplace_back();
                for (const std::string& value : c.allowed) {
                    const std::string_view kept = Keep(value);
                    choices.push_back({kept, value.empty() ? Keep("(empty)") : kept});
                }
                row.widget = Widget::kCombo;
                row.choices = choices;
            } else if (const KeybindKind kind = KeybindKindOf(c.category);
                       kind != KeybindKind::kNone && IsSdkRow(row)) {
                row.widget = kind == KeybindKind::kKeyList ? Widget::kKeyList : Widget::kKey;
            } else if (std::ranges::find(kSecrets, row.cvar) != std::end(kSecrets)) {
                row.widget = Widget::kPassword;
            }
            break;
        }
        rows_.push_back(row);
    }
}

void AddBand3Binds(std::vector<RegistryCvar>& registry) {
    for (const Band3Bind& bind : kBand3Binds) {
        if (std::ranges::find(registry, bind.name, &RegistryCvar::name) != registry.end()) continue;
        registry.push_back({.name = std::string(bind.name),
                            .category = std::string(kSystemKeybindsCategory),
                            .type = ValueType::kString,
                            .description = std::string(bind.description),
                            .default_value = std::string(bind.key)});
    }
}

std::vector<Setting> JoinTables(std::span<const Setting> table, std::span<const Setting> extra) {
    std::vector<Setting> out(table.begin(), table.end());
    out.insert(out.end(), extra.begin(), extra.end());
    return out;
}

}
