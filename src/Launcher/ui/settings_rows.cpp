#include "settings_rows.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include "src/Audio/usb_mic.h"
#include "src/Input/midi_keys.h"
#include "src/Input/player_slots.h"
#include "src/Launcher/device_view_model.h"
#include "src/Launcher/device_names.h"
#include "src/Launcher/generated_rows.h"
#include "src/Launcher/key_names.h"
#include "src/paths.h"

namespace band3::launcher::ui {

namespace {

std::string Number(double v) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%g", v);
    return buffer;
}

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

Row ControlRow(Control control, std::string label) {
    return Row{.kind = RowKind::kControl, .control = control, .label = std::move(label)};
}

ValueType TypeOf(const SettingsModel& model, std::string_view cvar) {
    const CvarFacts* facts = model.Facts(cvar);
    return facts ? facts->type : ValueType::kString;
}

// the setting's saved slots, as many as there are singers
std::vector<std::string> MicSlots(const SettingsModel& model, const Setting& s) {
    std::vector<std::string> slots = audio::usb_mic::ParseDeviceList(model.Value(s.cvar));
    slots.resize(audio::usb_mic::kSingers);
    return slots;
}

// a window size as the SDK reads resolution: a preset, or WxH
std::optional<std::pair<int, int>> SizeOf(std::string_view value) {
    constexpr std::pair<std::string_view, std::pair<int, int>> kPresets[] = {
        {"480p", {640, 480}},    {"540p", {960, 540}},    {"720p", {1280, 720}},
        {"900p", {1600, 900}},   {"1080p", {1920, 1080}}, {"1440p", {2560, 1440}},
        {"1800p", {3200, 1800}}, {"4k", {3840, 2160}},    {"2160p", {3840, 2160}},
    };
    const std::string lower = Lower(value);
    for (const auto& [name, size] : kPresets) {
        if (lower == name) return size;
    }
    const size_t x = lower.find('x');
    if (x == std::string::npos) return std::nullopt;
    int w = 0, h = 0;
    const char* end = lower.data() + lower.size();
    const auto [wend, wec] = std::from_chars(lower.data(), lower.data() + x, w);
    const auto [hend, hec] = std::from_chars(lower.data() + x + 1, end, h);
    if (wec != std::errc() || hec != std::errc() || wend != lower.data() + x || hend != end ||
        w <= 0 || h <= 0) {
        return std::nullopt;
    }
    return std::pair<int, int>(w, h);
}

// a size's shape when it isn't the game's 16:9 ("4:3"), or ""
std::string_view ShapeOf(int w, int h) {
    constexpr std::pair<std::string_view, double> kShapes[] = {
        {"4:3", 4.0 / 3.0},    {"5:4", 5.0 / 4.0},   {"3:2", 3.0 / 2.0},
        {"16:10", 16.0 / 10.0}, {"21:9", 64.0 / 27.0}, {"32:9", 32.0 / 9.0},
    };
    const double aspect = double(w) / double(h);
    if (std::abs(aspect / (16.0 / 9.0) - 1.0) < 0.01) return {};
    for (const auto& [name, shape] : kShapes) {
        // 21:9 monitors are 2560x1080 (2.37) and 3440x1440 (2.39)
        if (std::abs(aspect / shape - 1.0) < 0.02) return name;
    }
    return {};
}

// "1440 x 1080 (4:3, desktop)": the size, its shape if not 16:9, and a note
std::string SizeLabel(int w, int h, std::string_view note = {}) {
    std::string label = std::to_string(w) + " x " + std::to_string(h);
    const std::string_view shape = ShapeOf(w, h);
    if (shape.empty() && note.empty()) return label;
    label += " (";
    label += shape;
    if (!shape.empty() && !note.empty()) label += ", ";
    label += note;
    return label + ")";
}

const char* WindowModeValue(WindowMode mode) {
    switch (mode) {
    case WindowMode::kWindowed: return "windowed";
    case WindowMode::kBorderless: return "borderless";
    case WindowMode::kExclusive: return "exclusive";
    }
    return "windowed";
}

// the MIDI port a driver opens with its setting empty, for "First port (...)"
std::string FirstPortLabel(const SettingsModel& model, const Setting& s, const DeviceLists& lists) {
    // the guitar's pedal reads the guitar's own port unless it's given one
    if (s.cvar == "midi_guitar_overdrive_device") return "Same as guitar";
    std::vector<std::string> ports;
    for (const MidiPort& p : lists.midi_ports) ports.push_back(p.port);
    // the drivers start kit, keyboard, guitar, each passing over the ports
    // those before it hold; this one is taken as empty
    static constexpr std::string_view kDrivers[] = {"midi_drums", "midi_keys", "midi_guitar"};
    std::vector<std::string> saved;
    std::vector<MidiDriverSetting> drivers;
    size_t mine = 0;
    for (size_t i = 0; i < std::size(kDrivers); i++) {
        const std::string device = std::string(kDrivers[i]) + "_device";
        const bool this_one = s.cvar == device;
        if (this_one) mine = i;
        saved.push_back(this_one ? std::string() : model.Value(device));
    }
    for (size_t i = 0; i < std::size(kDrivers); i++) {
        drivers.push_back({i == mine || AsBool(model.Value(std::string(kDrivers[i]))), saved[i]});
    }
    std::string label = "First port";
    if (const auto first = PickMidiPorts(ports, drivers)[mine]) {
        label += " (" + lists.midi_ports[*first].name + ")";
    }
    return label;
}

// the monitor whose sizes the window size row lists: the chosen one, or the
// one the window is on for the default
const Monitor* SizesMonitor(const SettingsModel& model, const DeviceLists& lists) {
    if (lists.monitors.empty()) return nullptr;
    const int chosen = static_cast<int>(AsInt(model.Value("monitor")).value_or(0));
    if (chosen >= 1 && static_cast<size_t>(chosen) <= lists.monitors.size()) {
        return &lists.monitors[static_cast<size_t>(chosen - 1)];
    }
    const Monitor* monitor = nullptr;
    for (const Monitor& m : lists.monitors) {
        if (m.has_window || (!monitor && m.primary)) monitor = &m;
    }
    return monitor ? monitor : &lists.monitors.front();
}

std::vector<ChoiceItem> SettingChoices(const SettingsModel& model, const Setting& s,
                                       const DeviceLists& lists) {
    const std::string value = model.Value(s.cvar);
    const std::string fallback = model.EffectiveDefault(s.cvar);
    const ValueType type = TypeOf(model, s.cvar);
    std::vector<ChoiceItem> out;
    auto add = [&](std::string label, std::string v) {
        ChoiceItem item{.label = std::move(label), .value = std::move(v)};
        item.current = SameValue(type, value, item.value);
        item.is_default = SameValue(type, fallback, item.value);
        out.push_back(std::move(item));
    };
    // a value none of the choices is: itself, last
    auto add_typed = [&](std::string label) {
        if (value.empty() || std::ranges::any_of(out, &ChoiceItem::current)) return;
        out.push_back({.label = std::move(label), .value = value, .current = true});
    };

    switch (s.widget) {
    case Widget::kCheckbox:
        add("Off", "false");
        add("On", "true");
        break;
    case Widget::kCombo:
    case Widget::kComboText:
        for (const Choice& c : s.choices) {
            if (model.Offered(c) || SameValue(type, value, c.value)) {
                add(std::string(c.label), std::string(c.value));
            }
        }
        add_typed(value);
        break;
    case Widget::kMonitor:
        if (lists.monitors.empty()) {
            for (const Choice& c : s.choices) add(std::string(c.label), std::string(c.value));
        } else {
            add("Default", "0");
            for (size_t i = 0; i < lists.monitors.size(); i++) {
                const Monitor& m = lists.monitors[i];
                std::string label = m.name.empty() ? "Monitor " + std::to_string(i + 1) : m.name;
                if (m.primary) label += " (primary)";
                add(std::move(label), std::to_string(i + 1));
            }
        }
        add_typed("Monitor " + value + " (not connected)");
        break;
    case Widget::kResolution: {
        const auto size = SizeOf(value);
        // by size, however the value is written (1080p or 1920x1080)
        auto add_size = [&](int w, int h, std::string label, std::string v) {
            const bool listed = std::ranges::any_of(out, [&](const ChoiceItem& item) {
                const auto other = SizeOf(item.value);
                return other && other->first == w && other->second == h;
            });
            if (listed) return;
            ChoiceItem item{.label = std::move(label), .value = std::move(v)};
            item.current = size && size->first == w && size->second == h;
            out.push_back(std::move(item));
        };
        out.push_back({.label = "Default", .value = "", .current = value.empty(),
                       .is_default = true});
        if (const Monitor* monitor = SizesMonitor(model, lists)) {
            for (const DisplayMode& mode : monitor->modes) {
                const bool desktop = mode.width == monitor->current.width &&
                                     mode.height == monitor->current.height;
                add_size(mode.width, mode.height,
                         SizeLabel(mode.width, mode.height, desktop ? "desktop" : ""),
                         std::to_string(mode.width) + "x" + std::to_string(mode.height));
            }
        }
        for (const Choice& c : s.choices) {
            if (const auto preset = SizeOf(c.value)) {
                add_size(preset->first, preset->second, SizeLabel(preset->first, preset->second),
                         std::string(c.value));
            }
        }
        if (size) add_size(size->first, size->second, SizeLabel(size->first, size->second), value);
        add_typed(value);
        break;
    }
    case Widget::kMidiPort: {
        add(FirstPortLabel(model, s, lists), "");
        std::vector<std::string> names;
        for (const MidiPort& p : lists.midi_ports) names.push_back(p.name);
        const auto saved = value.empty() ? std::nullopt : FindSavedDevice(names, value);
        for (size_t i = 0; i < names.size(); i++) {
            ChoiceItem item{.label = names[i], .value = names[i]};
            item.current = saved == i;
            out.push_back(std::move(item));
        }
        add_typed(value + " (not connected)");
        break;
    }
    case Widget::kLeftOut: {
        // picking one leaves it out or brings it back: the list with it
        // toggled. None is current, as any number can be left out.
        for (const DeviceLists::Controller& c : lists.controllers) {
            std::string label = c.name + " - ";
            if (c.deck_aside) {
                // the Deck setting's, which picking it here doesn't change
                out.push_back({.label = label + "Ignored (Deck controls)", .value = value});
                continue;
            }
            label += c.left_out ? "Ignored" : PlayerLabel(c.player);
            out.push_back({.label = std::move(label), .value = input::ToggleLeftOut(value, c.key)});
        }
        // those left out that aren't connected, to bring back
        for (const std::string& key : input::LeftOutKeys(value)) {
            const bool connected = std::ranges::any_of(lists.controllers, [&](const DeviceLists::Controller& c) {
                return input::IsLeftOut(key, c.key);
            });
            if (connected) continue;
            out.push_back({.label = std::string(input::LeftOutName(key)) + " (not connected) - Ignored",
                           .value = input::ToggleLeftOut(value, key)});
        }
        if (out.empty()) out.push_back({.label = "No controllers found", .value = value});
        break;
    }
    case Widget::kComboPair: {
        const int current = model.PairIndex(s);
        const int usual = model.DefaultPairIndex(s);
        for (size_t i = 0; i < s.choices.size(); i++) {
            const Choice& c = s.choices[i];
            if (!model.Offered(c) && int(i) != current) continue;
            out.push_back({.label = std::string(c.label), .value = std::string(c.value),
                           .current = int(i) == current,
                           .is_default = int(i) == usual});
        }
        // a mix of band3.toml's none of them is: kept until another's picked
        if (current < 0) {
            out.push_back({.label = std::string(kCustomLabel), .value = model.PairValue(s),
                           .current = true});
        }
        break;
    }
    case Widget::kWindowMode: {
        const WindowMode mode = model.GetWindowMode();
        for (const auto& [m, label] : {std::pair{WindowMode::kWindowed, "Windowed"},
                                       std::pair{WindowMode::kBorderless, "Borderless"},
                                       std::pair{WindowMode::kExclusive, "Exclusive"}}) {
            out.push_back({.label = label, .value = WindowModeValue(m), .current = m == mode});
        }
        break;
    }
    default: break;
    }
    return out;
}

std::string SettingValue(const SettingsModel& model, const Setting& s, const DeviceLists& lists) {
    const std::string value = model.Value(s.cvar);
    const std::string unit = s.unit.empty() ? std::string() : " " + std::string(s.unit);
    auto chosen = [&]() -> std::optional<std::string> {
        for (const ChoiceItem& c : SettingChoices(model, s, lists)) {
            if (c.current) return c.label;
        }
        return std::nullopt;
    };
    switch (s.widget) {
    case Widget::kCheckbox: return AsBool(value) ? "On" : "Off";
    case Widget::kCombo:
    case Widget::kComboText:
    case Widget::kMonitor:
    case Widget::kResolution:
    case Widget::kMidiPort:
    case Widget::kComboPair:
    case Widget::kWindowMode: return chosen().value_or(value);
    case Widget::kIntStepper:
    case Widget::kIntSlider: {
        const int index = model.ChoiceIndex(s);
        if (index >= 0) return std::string(s.choices[static_cast<size_t>(index)].label);
        return value + unit;
    }
    case Widget::kMidiNote: {
        const int note = static_cast<int>(AsInt(value).value_or(0));
        return std::to_string(note) + " (" + input::midi_keys::NoteName(note) + ")";
    }
    case Widget::kFloatSlider: {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.2f", AsFloat(value).value_or(0));
        // "1.25x" reads as a speed; other units stand apart
        return std::string(buffer) + (s.unit == "x" ? std::string("x") : unit);
    }
    case Widget::kFloatInput: return Number(AsFloat(value).value_or(0)) + unit;
    case Widget::kPercentSlider:
        return std::to_string(std::lround(AsFloat(value).value_or(0) * 100)) + "%";
    case Widget::kText: return value.empty() ? "Not set" : value;
    // the key's name as the SDK writes it, which is how it reads to a player
    case Widget::kKey: return value.empty() ? "None" : value;
    // the chords, spaced out: "Semicolon, Space"
    case Widget::kKeyList: {
        const std::string chords = KeyListLabel(value);
        return chords.empty() ? "None" : chords;
    }
    case Widget::kLeftOut: {
        std::string names;
        for (const std::string& key : input::LeftOutKeys(value)) {
            names += (names.empty() ? "" : ", ") + std::string(input::LeftOutName(key));
        }
        for (const DeviceLists::Controller& c : lists.controllers) {
            if (c.deck_aside) names += (names.empty() ? "" : ", ") + c.name;
        }
        return names.empty() ? "None" : names;
    }
    case Widget::kPassword: return value.empty() ? "Not set" : "Set";
    case Widget::kLastfmAccount: {
        if (value.empty()) return "Not signed in";
        const std::string user = model.Value(s.companion);
        return user.empty() ? "Signed in" : "Signed in as " + user;
    }
    case Widget::kPath: {
        if (!value.empty()) return value;
        // the folder the default is, where it's known
        const std::string folder = model.EffectiveDefault(s.cvar);
        return folder.empty() ? "Default" : folder;
    }
    case Widget::kFolderList: {
        const auto folders = paths::SplitList(value);
        if (folders.empty()) return "None";
        if (folders.size() == 1) return folders.front();
        return std::to_string(folders.size()) + " folders";
    }
    case Widget::kMicSlots:
    case Widget::kJoypadLag:
    case Widget::kNone: break;
    }
    return value;
}

bool Matches(const SettingsModel& model, const Row& row, std::string_view section,
             const std::string& query) {
    std::string text = row.label + "\n" + std::string(section);
    if (row.setting) {
        // the plain description; the registry's, technical and long, only
        // for a row without one (Advanced's)
        const std::string_view about = row.setting->about.empty()
                                           ? model.Description(row.setting->cvar)
                                           : row.setting->about;
        text += "\n" + std::string(row.setting->label) + "\n" + std::string(about);
        for (const std::string_view cvar : CvarsOf(*row.setting)) text += "\n" + std::string(cvar);
        // "FXAA" finds Anti-aliasing
        if (row.setting->widget == Widget::kComboPair) {
            for (const Choice& c : row.setting->choices) text += "\n" + std::string(c.label);
        }
    } else if (row.kind == RowKind::kControl && row.control == Control::kPage) {
        if (const SettingsPage* page = FindSettingsPage(Category(row.index))) {
            text += "\n" + std::string(page->about);
        }
    } else if (row.kind == RowKind::kControl && row.control == Control::kSpeakers) {
        // the game's own name for it too, which band3 takes out of its menu
        text += "\nSurround sound\n5.1\nStereo\nDolby Digital";
    }
    return Lower(text).find(query) != std::string::npos;
}

// whether a page has anything to show, so whether its row does
bool PageShown(const SettingsModel& model, const SettingsPage& page, const RowOptions& options) {
    if (page.page == Category::kLightsTest) return true;
    if (page.page == Category::kSdk) return options.sdk_settings;
    return std::ranges::any_of(model.Table(), [&](const Setting& s) {
        return PageOf(s) == page.page && model.Visible(s);
    });
}

}

std::vector<Section> CategoryRows(const SettingsModel& model, Category category,
                                  const RowOptions& options) {
    const PageFeatures features = FeaturesFor(options.where);
    std::vector<Section> out;
    for (const std::string_view name : SectionsOf(model.Table(), category)) {
        Section section{.name = std::string(name), .note = model.SectionNote(category, name)};
        for (const Setting& s : model.Table()) {
            if (PageOf(s) != category || SectionOf(s) != name || !model.Visible(s)) continue;
            if (s.widget == Widget::kMicSlots) {
                for (int i = 0; i < audio::usb_mic::kSingers; i++) {
                    section.rows.push_back({.kind = RowKind::kMicSlot, .setting = &s, .index = i,
                                            .label = "Mic " + std::to_string(i + 1)});
                }
            } else if (s.widget == Widget::kJoypadLag) {
                const auto types = LagEditorTypes();
                for (size_t i = 0; i < types.size(); i++) {
                    section.rows.push_back({.kind = RowKind::kLagType, .setting = &s,
                                            .index = static_cast<int>(i),
                                            .label = std::string(types[i].label)});
                }
            } else {
                section.rows.push_back({.kind = RowKind::kSetting, .setting = &s,
                                        .label = model.Label(s)});
            }
        }

        if (category == Category::kGame && name == "Folders") {
            const auto songs = std::ranges::find_if(section.rows, [](const Row& row) {
                return row.setting && row.setting->cvar == "content_folders";
            });
            if (songs != section.rows.end()) {
                section.rows.insert(songs + 1, ControlRow(Control::kSongsFolder, "Add DLC and songs"));
            }
            section.rows.push_back(ControlRow(Control::kSettingsFile, "Settings file"));
        }
        // under the cap, which it sets
        if (category == Category::kDisplay && name == "Smoothness") {
            const auto cap = std::ranges::find_if(section.rows, [](const Row& r) {
                return r.setting && r.setting->cvar == "frame_cap";
            });
            section.rows.insert(cap == section.rows.end() ? cap : cap + 1,
                                ControlRow(Control::kLowestDelay, "Set lowest delay"));
        }
        // what the sound plays on, after what's set for it
        if (category == Category::kAudio && name == "Output") {
            section.rows.push_back(ControlRow(Control::kSpeakers, "Speakers"));
        }
        if (category == Category::kControllers && name == "Instruments" && features.device_tester) {
            section.rows.push_back(ControlRow(Control::kTestControllers, "Test controllers"));
        }
        // under the token, while it shows
        if (category == Category::kOtherApps && name == "Scrobbling") {
            const auto token = std::ranges::find_if(section.rows, [](const Row& r) {
                return r.setting && r.setting->cvar == "listenbrainz_token";
            });
            if (token != section.rows.end()) {
                section.rows.insert(token + 1, ControlRow(Control::kListenBrainzCheck, "Check token"));
            }
        }
        // under the Rooms server, while it shows
        if (category == Category::kOnline && name == "Online play") {
            const auto server = std::ranges::find_if(section.rows, [](const Row& r) {
                return r.setting && r.setting->cvar == "liveless_rooms_server";
            });
            if (server != section.rows.end()) {
                section.rows.insert(server + 1, ControlRow(Control::kRoomsCheck, "Test Rooms connection"));
            }
        }
        // under the GoCentral server, while it shows
        if (category == Category::kOnline && name == "GoCentral") {
            const auto server = std::ranges::find_if(section.rows, [](const Row& r) {
                return r.setting && r.setting->cvar == "gocentral_address";
            });
            if (server != section.rows.end()) {
                section.rows.insert(server + 1, ControlRow(Control::kGoCentralCheck, "Test GoCentral connection"));
            }
        }
        // under Discord song requests, while it's on
        if (category == Category::kOtherApps && name == "Discord" &&
            AsBool(model.Value("requests_enabled"))) {
            const auto on = std::ranges::find_if(section.rows, [](const Row& r) {
                return r.setting && r.setting->cvar == "requests_enabled";
            });
            if (on != section.rows.end()) {
                section.rows.insert(on + 1, ControlRow(Control::kRequestsBot, "Request bot"));
            }
        }
        // under the switch, the screen of what it hides
        if (category == Category::kGame && name == "Party mode") {
            const auto on = std::ranges::find_if(section.rows, [](const Row& r) {
                return r.setting && r.setting->cvar == "party_mode";
            });
            section.rows.insert(on == section.rows.end() ? on : on + 1,
                                ControlRow(Control::kPartyItems, "Party mode items"));
        }
        if (category == Category::kGame && name == "Profile") {
            // the profiles first, then New profile
            if (options.profiles_shown) {
                std::vector<Row> rows;
                for (size_t i = 0; i < options.profiles.size(); i++) {
                    Row row = ControlRow(Control::kProfile, options.profiles[i]);
                    row.index = int(i);
                    rows.push_back(std::move(row));
                }
                rows.push_back(ControlRow(Control::kNewProfile, "New profile"));
                section.rows.insert(section.rows.begin(), rows.begin(), rows.end());
            }
            section.rows.push_back(ControlRow(Control::kCharactersList, "Characters screen"));
            if (options.save_import) {
                section.rows.push_back(ControlRow(Control::kImportSave, "Import Xbox 360 save"));
                if (options.save_backups) {
                    section.rows.push_back(ControlRow(Control::kRestoreSave, "Restore a backup"));
                }
            }
        }
        // under Check for updates; never in game, where band3 can't restart
        // into the launcher's hub mid-song
        if (category == Category::kGame && name == "Startup" && options.where == Where::kLauncher &&
            !options.go_back.empty()) {
            const auto check = std::ranges::find_if(section.rows, [](const Row& r) {
                return r.setting && r.setting->cvar == "update_check";
            });
            section.rows.insert(check == section.rows.end() ? check : check + 1,
                                ControlRow(Control::kGoBack, "Go back to " + options.go_back));
        }
        // never in game, whose player may have come from Steam
        if (category == Category::kGame && name == "Startup" && options.where == Where::kLauncher &&
            !options.add_to_steam.empty()) {
            section.rows.push_back(ControlRow(Control::kAddToSteam, "Add to Steam"));
        }
        if (category == Category::kVideos && name == "Playback") {
            section.rows.insert(section.rows.begin(),
                                ControlRow(Control::kVideosList, "Music Videos screen"));
        }
        // rows locked for this run say so under the band, not only once picked
        if (!section.note) {
            std::string locked;
            Lock why = Lock::kNone;
            for (const Row& r : section.rows) {
                if (!r.setting || r.kind == RowKind::kControl || !model.IsLocked(r.setting->cvar)) continue;
                if (why == Lock::kNone) why = model.LockOf(r.setting->cvar);
                if (r.kind != RowKind::kSetting || locked.find(r.label) != std::string::npos) continue;
                locked += (locked.empty() ? "" : ", ") + r.label;
            }
            if (!locked.empty()) section.note = std::string(LockReason(why)) + " for this run: " + locked + ".";
        }
        if (!section.rows.empty() || section.note) out.push_back(std::move(section));
    }

    if (category == Category::kImport) {
        Section copies;
        copies.name = "Xbox 360 copies";
        if (!options.content_import) {
            copies.note = "Set a user data folder in Game settings before importing content.";
            out.push_back(std::move(copies));
            return out;
        }
        if (options.import_shadowed_count > 0) {
            copies.note =
                options.import_shadowed_count == 1
                    ? "An older file in your game folder or assets\\imports overrides 1 imported "
                      "file. Move it to a backup so band3 uses your import."
                    : "Older files in your game folder or assets\\imports override " +
                          std::to_string(options.import_shadowed_count) +
                          " imported files. Move them to a backup so band3 uses your imports.";
        } else if (options.import_groups.empty()) {
            copies.note =
                "Pick a Games on Demand folder, an .iso disc image, or an extracted Xbox 360 copy of "
                "Rock Band 1 or 2, Guitar Hero II through Warriors of Rock, or Band Hero. Drives are "
                "never searched automatically.";
        }
        copies.rows.push_back(ControlRow(Control::kImportAddCopy, "Add a copy..."));
        if (options.import_all) {
            copies.rows.push_back(ControlRow(Control::kImportAll, "Import all"));
        }
        if (options.import_shadowed_count > 0) {
            copies.rows.push_back(ControlRow(Control::kImportShadowed, "Resolve file conflicts"));
        }
        out.push_back(std::move(copies));

        for (size_t g = 0; g < options.import_groups.size(); ++g) {
            const ImportRowGroup& grp = options.import_groups[g];
            Section sec;
            sec.name = grp.header;
            if (!grp.status.empty()) sec.note = grp.status;
            for (size_t t = 0; t < grp.type_labels.size(); ++t) {
                Row r = ControlRow(Control::kImportGameType, grp.type_labels[t]);
                r.index = (int(g) << 8) | int(t);
                sec.rows.push_back(std::move(r));
            }
            Row act = ControlRow(Control::kImportGameAction,
                                 grp.action_label.empty() ? "Import" : grp.action_label);
            act.index = int(g);
            sec.rows.push_back(std::move(act));
            out.push_back(std::move(sec));
        }
        if (options.clonehero_status) {
            Section songs;
            songs.name = "Clone Hero and YARG songs";
            if (!options.clonehero_status->empty()) songs.note = *options.clonehero_status;
            songs.rows.push_back(ControlRow(Control::kCloneHeroSongs, "Songs"));
            songs.rows.push_back(ControlRow(Control::kCloneHeroPause, "Pause converting"));
            songs.rows.push_back(ControlRow(Control::kCloneHeroRebuild, "Rebuild all"));
            out.push_back(std::move(songs));
        }
        return out;
    }

    if (category == Category::kLightsTest) {
        out.push_back(Section{.name = "Test lights",
                              .note = model.SectionNote(category, "Test lights"),
                              .rows = {ControlRow(Control::kLightsDevice, "Kit to test"),
                                       ControlRow(Control::kLightsCheck, "Color check"),
                                       ControlRow(Control::kLightsHold, "Hold each color"),
                                       ControlRow(Control::kFog, "Fog"),
                                       ControlRow(Control::kStrobe, "Strobe"),
                                       ControlRow(Control::kLightsColour, "LED color"),
                                       ControlRow(Control::kLeds, "Which LED"),
                                       ControlRow(Control::kPattern, "Pattern"),
                                       ControlRow(Control::kChase, "Chase"),
                                       ControlRow(Control::kLightsOff, "All off")}});
    }
    if (category == Category::kSongMix && !out.empty()) {
        out.back().rows.push_back(ControlRow(Control::kResetMix, "Reset mix"));
    }
    // the ways to the category's pages, last in their sections
    for (const SettingsPage& page : SettingsPages()) {
        if (page.parent != category || !PageShown(model, page, options)) continue;
        Row row = ControlRow(Control::kPage, std::string(page.label));
        row.index = int(page.page);
        const auto section = std::ranges::find(out, page.section, &Section::name);
        if (section != out.end()) {
            section->rows.push_back(std::move(row));
        } else {
            out.push_back(Section{.name = std::string(page.section), .rows = {std::move(row)}});
        }
    }
    // rexglue v0.11 has the emulated GPU's own settings (gpu.xenos) only while
    // its driver draws the game, chosen at startup, so without them the page
    // says when they're listed, where they'd be
    const auto emulated_listed = [&out] {
        return std::ranges::any_of(out, [](const Section& s) { return s.name.starts_with(kEmulatedGpuSection); });
    };
    if (category == Category::kSdk && !emulated_listed()) {
        const std::string note =
            "Emulated GPU settings appear here in game when Renderer is Emulated or Both (applies "
            "on next start).";
        const auto gpu = std::ranges::find(out, kGpuSection, &Section::name);
        if (gpu != out.end()) {
            gpu->note = gpu->note ? *gpu->note + " " + note : note;
        } else {
            const auto after =
                std::ranges::find_if(out, [](const Section& s) { return SectionBefore(kGpuSection, s.name); });
            out.insert(after, Section{.name = std::string(kGpuSection), .note = note});
        }
    }
    return out;
}

int CategoryListCount(Category open) {
    return int(Categories().size()) + (FindSettingsPage(open) ? 1 : 0);
}

Category CategoryOnShow(Category open) {
    const SettingsPage* page = FindSettingsPage(open);
    return page && page->Warns() ? page->parent : open;
}

int CategoryListIndex(Category open) {
    const auto all = Categories();
    const auto at = std::ranges::find(all, ParentOf(open));
    if (at == all.end()) return 0;
    return int(at - all.begin()) + (FindSettingsPage(open) ? 1 : 0);
}

Category CategoryListEntry(Category open, int index) {
    const auto all = Categories();
    if (FindSettingsPage(open)) {
        const int page = CategoryListIndex(open);
        if (index == page) return open;
        if (index > page) index--;
    }
    return all[size_t(std::clamp(index, 0, int(all.size()) - 1))];
}

int RowIndexOf(const std::vector<Section>& sections, Control control) {
    int index = 0;
    for (const Section& section : sections) {
        for (const Row& row : section.rows) {
            if (row.kind == RowKind::kControl && row.control == control) return index;
            index++;
        }
    }
    return -1;
}

int PageRowIndex(const std::vector<Section>& sections, Category page) {
    int index = 0;
    for (const Section& section : sections) {
        for (const Row& row : section.rows) {
            if (row.kind == RowKind::kControl && row.control == Control::kPage &&
                row.index == int(page)) {
                return index;
            }
            index++;
        }
    }
    return -1;
}

namespace {

// a bind's chords: a key bind's key alone, a controller key's list
std::vector<KeyChord> BindChords(const SettingsModel& model, const Setting& setting) {
    std::vector<KeyChord> out;
    const std::string value = model.Value(setting.cvar);
    if (setting.widget == Widget::kKey) {
        if (!value.empty()) out.push_back(KeyChord{.key = value});
    } else if (setting.widget == Widget::kKeyList) {
        for (const std::string& chord : SplitKeyList(value)) out.push_back(ParseKeyChord(chord));
    }
    return out;
}

// whether pressing `mine` (of a `mine_kind` bind) presses `theirs` (of a
// `their_kind` one) too: a key bind (rex::ui::ProcessKeyEvent) fires on its key
// whatever's held, so on every chord of that key; two controller keys' chords
// only when they're the same chord. Only keys the SDK knows.
bool Shares(Widget mine_kind, const KeyChord& mine, Widget their_kind, const KeyChord& theirs) {
    const uint16_t code = SdkKeyCode(mine.key);
    if (code == 0 || code != SdkKeyCode(theirs.key)) return false;
    return mine_kind == Widget::kKey || their_kind == Widget::kKey || mine.mods == theirs.mods;
}

}

std::vector<SharedKey> SameKeyBinds(const SettingsModel& model, const Setting& setting) {
    std::vector<SharedKey> out;
    const std::vector<KeyChord> mine = BindChords(model, setting);
    for (const KeyChord& chord : mine) {
        const std::string text = setting.widget == Widget::kKey ? chord.key : FormatKeyChord(chord);
        // a chord the list has twice is told of once
        if (std::ranges::find(out, text, &SharedKey::key) != out.end()) continue;
        for (const Setting& other : model.Table()) {
            if ((other.widget != Widget::kKey && other.widget != Widget::kKeyList) || other.cvar == setting.cvar ||
                !model.Visible(other)) {
                continue;
            }
            for (const KeyChord& theirs : BindChords(model, other)) {
                if (Shares(setting.widget, chord, other.widget, theirs)) {
                    out.push_back(SharedKey{.key = text, .setting = &other});
                    break;
                }
            }
        }
    }
    return out;
}

std::vector<Section> SearchRows(const SettingsModel& model, std::string_view query,
                                const RowOptions& options) {
    std::string wanted = Lower(query);
    while (!wanted.empty() && wanted.back() == ' ') wanted.pop_back();
    while (!wanted.empty() && wanted.front() == ' ') wanted.erase(wanted.begin());
    std::vector<Section> out;
    if (wanted.empty()) return out;
    std::vector<Category> searched;
    for (const Category category : Categories()) {
        searched.push_back(category);
        for (const SettingsPage& page : SettingsPages()) {
            if (page.parent == category && !page.Warns()) searched.push_back(page.page);
        }
    }
    for (const Category category : searched) {
        const Category parent = ParentOf(category);
        Section found{.name = std::string(CategoryName(category))};
        if (parent != category) found.name = std::string(CategoryName(parent)) + " > " + found.name;
        for (Section& section : CategoryRows(model, category, options)) {
            for (Row& row : section.rows) {
                if (Matches(model, row, section.name, wanted)) found.rows.push_back(std::move(row));
            }
        }
        if (!found.rows.empty()) out.push_back(std::move(found));
    }
    return out;
}

std::string ValueText(const SettingsModel& model, const Row& row, const DeviceLists& lists) {
    switch (row.kind) {
    case RowKind::kSetting: return row.setting ? SettingValue(model, *row.setting, lists) : "";
    case RowKind::kMicSlot: {
        const std::vector<std::string> slots = MicSlots(model, *row.setting);
        const std::string& slot = slots[static_cast<size_t>(row.index)];
        // with every slot empty, the first records the system's default
        // microphone; once another is named, an empty slot is unused
        const bool all_empty = std::ranges::all_of(slots, &std::string::empty);
        if (slot.empty()) return row.index == 0 && all_empty ? "System default" : "None";
        if (const auto found = FindSavedDevice(lists.mics, slot)) return lists.mics[*found];
        return slot + " (not connected)";
    }
    case RowKind::kLagType: {
        const LagType& type = LagEditorTypes()[static_cast<size_t>(row.index)];
        const auto lag = LagFor(model.Value(row.setting->cvar), type.type);
        return lag ? Number(*lag) + " ms" : "Default";
    }
    case RowKind::kControl: break;
    }
    return {};
}

std::vector<ChoiceItem> Choices(const SettingsModel& model, const Row& row,
                                const DeviceLists& lists) {
    switch (row.kind) {
    case RowKind::kSetting: return row.setting ? SettingChoices(model, *row.setting, lists)
                                               : std::vector<ChoiceItem>{};
    case RowKind::kMicSlot: {
        const std::vector<std::string> slots = MicSlots(model, *row.setting);
        const std::string& slot = slots[static_cast<size_t>(row.index)];
        const bool all_empty = std::ranges::all_of(slots, &std::string::empty);
        std::vector<ChoiceItem> out;
        out.push_back({.label = row.index == 0 && all_empty ? "System default" : "None",
                       .value = "", .current = slot.empty(), .is_default = true});
        const auto saved = slot.empty() ? std::nullopt : FindSavedDevice(lists.mics, slot);
        for (size_t i = 0; i < lists.mics.size(); i++) {
            out.push_back({.label = lists.mics[i], .value = MicSlotValue(lists.mics[i]),
                           .current = saved == i});
        }
        if (!slot.empty() && !saved) {
            out.push_back({.label = slot + " (not connected)", .value = slot, .current = true});
        }
        return out;
    }
    case RowKind::kLagType:
    case RowKind::kControl: break;
    }
    return {};
}

std::optional<std::string> Stepped(const SettingsModel& model, const Row& row, int delta,
                                   const DeviceLists& lists) {
    if (row.kind == RowKind::kControl || !row.setting || delta == 0) return std::nullopt;
    if (row.kind == RowKind::kLagType) {
        const LagType& type = LagEditorTypes()[static_cast<size_t>(row.index)];
        const auto lag = LagFor(model.Value(row.setting->cvar), type.type);
        // the game's own comes before 0
        if (!lag) return delta > 0 ? std::optional<std::string>("0") : std::nullopt;
        const double next = std::round(*lag) + delta;
        if (next < 0) return std::string();
        if (next > 1000) return std::nullopt;
        return Number(next);
    }

    // a list of toggles, not of values to step through
    if (row.setting->widget == Widget::kLeftOut) return std::nullopt;
    const std::vector<ChoiceItem> choices = Choices(model, row, lists);
    if (!choices.empty()) {
        const auto current = std::ranges::find_if(choices, &ChoiceItem::current);
        if (current == choices.end()) return choices.front().value;
        const auto index = (current - choices.begin()) + delta;
        if (index < 0 || index >= static_cast<std::ptrdiff_t>(choices.size())) return std::nullopt;
        return choices[static_cast<size_t>(index)].value;
    }

    const Setting& s = *row.setting;
    const std::string value = model.Value(s.cvar);
    const Range range = s.range.value_or(Range{});
    const bool bounded = range.max > range.min;
    switch (s.widget) {
    case Widget::kIntStepper:
    case Widget::kIntSlider:
    case Widget::kMidiNote: {
        const int64_t step = std::max<int64_t>(1, static_cast<int64_t>(range.step));
        const int64_t v = AsInt(value).value_or(static_cast<int64_t>(range.min));
        const int64_t next = v + delta * step;
        if (bounded && (next < range.min || next > range.max)) return std::nullopt;
        return std::to_string(next);
    }
    case Widget::kFloatSlider:
    case Widget::kPercentSlider:
    case Widget::kFloatInput: {
        const double step = range.step > 0 ? range.step : 0.1;
        const double v = AsFloat(value).value_or(range.min);
        // on the range's steps, so 1.0 goes to 1.05 rather than 1.0499999
        const double next = std::round((v + delta * step) / step) * step;
        if (bounded && (next < range.min - step / 2 || next > range.max + step / 2)) {
            return std::nullopt;
        }
        return Number(bounded ? std::clamp(next, range.min, range.max) : next);
    }
    default: break;
    }
    return std::nullopt;
}

bool ApplyValue(SettingsModel& model, const Row& row, std::string_view value) {
    if (!row.setting) return false;
    const Setting& s = *row.setting;
    switch (row.kind) {
    case RowKind::kMicSlot: {
        std::vector<std::string> slots = MicSlots(model, s);
        slots[static_cast<size_t>(row.index)] = std::string(value);
        return model.Set(s.cvar, JoinMicSlots(slots));
    }
    case RowKind::kLagType: {
        const LagType& type = LagEditorTypes()[static_cast<size_t>(row.index)];
        const auto ms = AsFloat(value);
        return model.Set(s.cvar, WithLag(model.Value(s.cvar), type.type,
                                         ms ? std::optional<float>(static_cast<float>(*ms))
                                            : std::nullopt));
    }
    case RowKind::kSetting:
        if (s.widget == Widget::kWindowMode) {
            if (value == "exclusive") return model.SetWindowMode(WindowMode::kExclusive);
            if (value == "borderless") return model.SetWindowMode(WindowMode::kBorderless);
            return model.SetWindowMode(WindowMode::kWindowed);
        }
        if (s.widget == Widget::kComboPair) return model.SetPair(s, value);
        return model.Set(s.cvar, value);
    case RowKind::kControl: break;
    }
    return false;
}

bool RowChanged(const SettingsModel& model, const Row& row) {
    if (row.kind == RowKind::kControl) {
        return row.control == Control::kPage && model.ChangedIn(Category(row.index)) > 0;
    }
    if (!row.setting) return false;
    switch (row.kind) {
    case RowKind::kSetting: return model.IsChanged(row.setting->cvar);
    case RowKind::kMicSlot:
        return !MicSlots(model, *row.setting)[static_cast<size_t>(row.index)].empty();
    case RowKind::kLagType:
        return LagFor(model.Value(row.setting->cvar),
                      LagEditorTypes()[static_cast<size_t>(row.index)].type)
            .has_value();
    case RowKind::kControl: break;
    }
    return false;
}

bool ResetRow(SettingsModel& model, const Row& row) {
    if (!row.setting) return false;
    if (row.kind == RowKind::kSetting) return model.Reset(row.setting->cvar);
    return ApplyValue(model, row, "");
}

bool ResetMix(SettingsModel& model) {
    bool changed = false;
    for (const Setting& s : model.Table()) {
        if (s.category != Category::kSongMix || !model.IsChanged(s.cvar) || model.IsLocked(s.cvar)) continue;
        changed |= model.Reset(s.cvar);
    }
    return changed;
}

bool OpensList(const Row& row) {
    if (row.kind == RowKind::kMicSlot) return true;
    if (row.kind != RowKind::kSetting || !row.setting) return false;
    switch (row.setting->widget) {
    case Widget::kMonitor:
    case Widget::kResolution:
    case Widget::kMidiPort:
    case Widget::kComboText:
    case Widget::kFolderList:
    case Widget::kLeftOut: return true;
    case Widget::kCombo:
    case Widget::kComboPair: return row.setting->choices.size() > 6;
    default: return false;
    }
}

bool TypesText(const Row& row) {
    if (row.kind != RowKind::kSetting || !row.setting) return false;
    switch (row.setting->widget) {
    case Widget::kText:
    case Widget::kPassword:
    case Widget::kIntStepper:
    case Widget::kFloatInput: return true;
    default: return false;
    }
}

}
