// Checks the Settings screen's rows (src/Launcher/ui/settings_rows.h): what
// each category lists, with the rows that act rather than set and the
// settings that open into several rows; the value each shows; the choices
// its list has; what left and right change it to; and search.

#include <doctest/doctest.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "src/Launcher/generated_rows.h"
#include "src/Launcher/ui/settings_rows.h"

using namespace band3::launcher;
using namespace band3::launcher::ui;

namespace {

class MapStore : public CvarStore {
public:
    std::map<std::string, std::string, std::less<>> values;
    std::string Get(std::string_view name) const override {
        const auto it = values.find(name);
        return it == values.end() ? std::string() : it->second;
    }
    bool Set(std::string_view name, std::string_view value) override {
        values[std::string(name)] = std::string(value);
        return true;
    }
};

CvarFacts Facts(ValueType type, std::string registry_default) {
    CvarFacts f;
    f.exists = true;
    f.type = type;
    f.registry_default = std::move(registry_default);
    return f;
}

// the real table, every cvar registered as text at "" unless set below
struct Screen {
    Environment env;
    MapStore store;
    std::optional<SettingsModel> model;
    DeviceLists lists;

    Screen() {
        env.windows = true;
        for (const Setting& s : SettingTable()) env.cvars[std::string(s.cvar)] = Facts(ValueType::kString, "");
        Type("renderer", ValueType::kString, "native");
        for (const char* b : {"autosave", "fast_start", "usb_mics", "midi_drums", "midi_keys", "midi_guitar",
                              "fullscreen", "fullscreen_exclusive", "native_present_pacing",
                              "debug_overlay", "http_enabled", "liveless", "stagekit_usb", "vr",
                              "crt_output", "mnk_mode", "native_fxaa", "force_band_detail",
                              "force_crowd_detail", "force_reflection_detail"}) {
            Type(b, ValueType::kBool, "false");
        }
        Type("autosave", ValueType::kBool, "true");
        Type("audio_maxqframes", ValueType::kInt, "8");
        Type("background_fps", ValueType::kInt, "0");
        Type("rnd_sync", ValueType::kInt, "1");
        Type("native_view_msaa", ValueType::kInt, "2");
        Type("native_max_height", ValueType::kInt, "0");
        Type("native_supersampling", ValueType::kInt, "100");
        Type("controller_type", ValueType::kInt, "-1");
        Type("monitor", ValueType::kInt, "0");
        Type("midi_keys_base_note", ValueType::kInt, "48");
        Type("song_speed", ValueType::kFloat, "1.000000");
        Type("left_stick_deadzone_percentage", ValueType::kFloat, "0.150000");
        Type("disable_hair_shader", ValueType::kBool, "false");
        Build();
    }

    void Type(const char* cvar, ValueType type, std::string value) {
        env.cvars[cvar] = Facts(type, value);
        store.values[cvar] = std::move(value);
    }
    void Build() { model.emplace(SettingTable(), env, store); }

    std::vector<Section> Rows(Category c, Where where = Where::kLauncher, bool sdk = false) {
        return CategoryRows(*model, c, RowOptions{.where = where, .sdk_settings = sdk});
    }
    Row Of(std::string_view cvar) {
        const Setting* s = FindSetting(SettingTable(), cvar);
        REQUIRE(s);
        return Row{.kind = RowKind::kSetting, .setting = s, .label = std::string(s->label)};
    }
    std::string Value(std::string_view cvar) { return ValueText(*model, Of(cvar), lists); }
};

std::vector<std::string> Labels(const Section& s) {
    std::vector<std::string> out;
    for (const Row& r : s.rows) out.push_back(r.label);
    return out;
}

const Section* Named(const std::vector<Section>& sections, std::string_view name) {
    for (const Section& s : sections) {
        if (s.name == name) return &s;
    }
    return nullptr;
}

}

TEST_CASE("a category lists its sections' visible rows, under their labels") {
    Screen s;
    const auto game = s.Rows(Category::kGame);
    REQUIRE(game.size() == 7);
    // the party queue, and party mode with the screen of what it hides under it
    CHECK(game[6].name == "Party");
    CHECK(Labels(game[6]) == std::vector<std::string>{"Party queue", "Party mode", "Party mode items"});
    CHECK(game[6].rows.back().control == Control::kPartyItems);
    CHECK(game[0].name == "Game files");
    CHECK(Labels(game[0]) == std::vector<std::string>{"Game copy", "Game version"});
    CHECK(game[1].name == "Folders");
    CHECK(Labels(game[1]) ==
          std::vector<std::string>{"Song folders", "Add DLC and songs", "User data folder", "Settings file"});
    CHECK(game[1].rows[1].control == Control::kSongsFolder);
    CHECK(game[1].rows.back().kind == RowKind::kControl);
    CHECK(game[1].rows.back().control == Control::kSettingsFile);
    // MIDI's port rows show once the kit is on
    const auto midi = s.Rows(Category::kControllers);
    REQUIRE(Named(midi, "MIDI"));
    CHECK(Labels(*Named(midi, "MIDI")) ==
          std::vector<std::string>{"MIDI drum kit", "MIDI keyboard", "MIDI guitar (experimental)"});
    s.store.values["midi_drums"] = "true";
    const auto with_kit = s.Rows(Category::kControllers);
    CHECK(Labels(*Named(with_kit, "MIDI")).size() == 8);
}

TEST_CASE("the save import's rows sit under Profile, Restore once there's a backup") {
    Screen s;
    auto rows = [&](RowOptions options) {
        const auto game = CategoryRows(*s.model, Category::kGame, options);
        const Section* profile = Named(game, "Profile");
        REQUIRE(profile);
        return Labels(*profile);
    };
    auto has = [](const std::vector<std::string>& labels, std::string_view label) {
        return std::ranges::find(labels, label) != labels.end();
    };
    // without a user data folder to import to, neither
    auto labels = rows({});
    CHECK_FALSE(has(labels, "Import Xbox 360 save"));
    CHECK_FALSE(has(labels, "Restore a backup"));
    labels = rows({.save_import = true});
    REQUIRE(has(labels, "Import Xbox 360 save"));
    CHECK_FALSE(has(labels, "Restore a backup"));
    labels = rows({.where = Where::kInGame, .save_import = true, .save_backups = true});
    REQUIRE(labels.size() >= 3);
    CHECK(labels[labels.size() - 3] == "Characters screen");
    CHECK(labels[labels.size() - 2] == "Import Xbox 360 save");
    CHECK(labels.back() == "Restore a backup");
}

TEST_CASE("Go back sits under Check for updates in the launcher only, while there's a build to go back to") {
    Screen s;
    auto startup = [&](RowOptions options) {
        const auto game = CategoryRows(*s.model, Category::kGame, options);
        const Section* section = Named(game, "Startup");
        REQUIRE(section);
        return section->rows;
    };
    auto go_back = [](const std::vector<Row>& rows) {
        return std::ranges::find_if(rows, [](const Row& r) {
            return r.kind == RowKind::kControl && r.control == Control::kGoBack;
        });
    };
    auto rows = startup({});
    CHECK(go_back(rows) == rows.end());
    rows = startup({.go_back = "abc1234"});
    const auto row = go_back(rows);
    REQUIRE(row != rows.end());
    CHECK(row->label == "Go back to abc1234");
    REQUIRE(row != rows.begin());
    REQUIRE((row - 1)->setting);
    CHECK((row - 1)->setting->cvar == "update_check");
    // never in game
    rows = startup({.where = Where::kInGame, .go_back = "abc1234"});
    CHECK(go_back(rows) == rows.end());
}

TEST_CASE("Add to Steam ends Startup in the launcher only, while there's a Steam to add band3 to") {
    Screen s;
    auto last = [&](RowOptions options) {
        const auto game = CategoryRows(*s.model, Category::kGame, options);
        const Section* section = Named(game, "Startup");
        REQUIRE(section);
        REQUIRE_FALSE(section->rows.empty());
        return section->rows.back();
    };
    CHECK(last({}).label != "Add to Steam");
    const Row row = last({.add_to_steam = "Add"});
    CHECK(row.label == "Add to Steam");
    CHECK(row.kind == RowKind::kControl);
    CHECK(row.control == Control::kAddToSteam);
    CHECK(last({.where = Where::kInGame, .add_to_steam = "Add"}).label != "Add to Steam");
    // and it's found by search
    const auto found = SearchRows(*s.model, "add to steam", {.add_to_steam = "Add"});
    REQUIRE(found.size() == 1);
    CHECK(found[0].rows.size() == 1);
}

TEST_CASE("the profiles come first under Profile, a row each, then New profile") {
    Screen s;
    const auto game = [&](RowOptions options) { return CategoryRows(*s.model, Category::kGame, options); };
    const auto plain = game({});
    const Section* profile = Named(plain, "Profile");
    REQUIRE(profile);
    for (const Row& r : profile->rows) CHECK(r.control != Control::kProfile);
    // no Profile name row: the profiles have their names
    const std::vector<std::string> labels = Labels(*profile);
    CHECK(std::ranges::find(labels, "Profile name") == labels.end());
    const auto sections = game({.profiles_shown = true, .profiles = {"Jake", "Sam"}});
    profile = Named(sections, "Profile");
    REQUIRE(profile);
    REQUIRE(profile->rows.size() >= 3);
    CHECK(profile->rows[0].control == Control::kProfile);
    CHECK(profile->rows[0].label == "Jake");
    CHECK(profile->rows[0].index == 0);
    CHECK(profile->rows[1].label == "Sam");
    CHECK(profile->rows[1].index == 1);
    CHECK(profile->rows[2].control == Control::kNewProfile);
}

TEST_CASE("Set lowest delay sits under the cap it sets") {
    Screen s;
    const auto display = s.Rows(Category::kDisplay);
    const Section* smooth = Named(display, "Smoothness");
    REQUIRE(smooth);
    CHECK(Labels(*smooth) == std::vector<std::string>{"Frame rate cap", "Set lowest delay",
                                                      "FPS counter"});
    // the calibration note goes with them
    CHECK(smooth->note);
}

TEST_CASE("the mics and the per-type delays open into a row each") {
    Screen s;
    s.store.values["usb_mics"] = "true";
    const auto audio = s.Rows(Category::kAudio);
    const Section* mics = Named(audio, "Microphones");
    REQUIRE(mics);
    // PC microphones itself is Advanced's
    CHECK(Labels(*mics) == std::vector<std::string>{"Mic 1", "Mic 2", "Mic 3", "Faster mic playback"});
    CHECK(mics->rows[0].kind == RowKind::kMicSlot);
    CHECK(mics->rows[2].index == 2);

    const auto delays = s.Rows(Category::kDelays);
    REQUIRE(delays.size() == 1);
    const Section* delay = &delays[0];
    REQUIRE(delay->rows.size() == LagEditorTypes().size());
    CHECK(delay->rows[0].kind == RowKind::kLagType);
    CHECK(delay->rows[0].label == "Guitar");
}

TEST_CASE("Audio says which speakers the game plays on, and search finds it") {
    Screen s;
    s.Type("game_volume", ValueType::kInt, "100");
    s.Build();
    const auto audio = s.Rows(Category::kAudio);
    const int at = RowIndexOf(audio, Control::kSpeakers);
    REQUIRE(at > 0);
    const Section* output = Named(audio, "Output");
    REQUIRE(output);
    CHECK(output->rows[size_t(at)].label == "Speakers");
    for (const char* query : {"surround", "dolby", "speakers"}) {
        const auto found = SearchRows(*s.model, query, RowOptions{});
        CHECK(std::ranges::any_of(found, [](const Section& section) {
            return std::ranges::any_of(section.rows, [](const Row& r) {
                return r.kind == RowKind::kControl && r.control == Control::kSpeakers;
            });
        }));
    }
}

TEST_CASE("Song mix has a bar for each part, and a row that puts them all back") {
    Screen s;
    for (const Setting& part : SettingTable()) {
        if (part.category == Category::kSongMix) s.Type(part.cvar.data(), ValueType::kInt, "100");
    }
    s.Build();
    CHECK(PageRowIndex(s.Rows(Category::kAudio), Category::kSongMix) >= 0);
    const auto rows = s.Rows(Category::kSongMix);
    REQUIRE(rows.size() == 2);
    CHECK(Labels(rows[0]) == std::vector<std::string>{"Drums", "Bass", "Guitar", "Keys"});
    CHECK(Labels(rows[1]) == std::vector<std::string>{"Vocals", "Backing", "Reset mix"});
    CHECK(rows[1].rows.back().control == Control::kResetMix);
    for (const Section& section : rows) {
        for (const Row& r : section.rows) {
            if (r.kind != RowKind::kSetting) continue;
            CHECK(r.setting->level_bar);
            CHECK(r.setting->range);
        }
    }

    // nothing to put back yet
    CHECK_FALSE(ResetMix(*s.model));
    const Row& drums = rows[0].rows[0];
    REQUIRE(ApplyValue(*s.model, drums, "100"));
    CHECK(Stepped(*s.model, drums, -1, s.lists) == "95");
    CHECK_FALSE(Stepped(*s.model, drums, 1, s.lists));
    REQUIRE(ApplyValue(*s.model, drums, "40"));
    REQUIRE(ApplyValue(*s.model, rows[1].rows[0], "0"));
    CHECK(RowChanged(*s.model, drums));
    CHECK(ResetMix(*s.model));
    CHECK_FALSE(RowChanged(*s.model, drums));
    CHECK_FALSE(RowChanged(*s.model, rows[1].rows[0]));
}

TEST_CASE("rows that act show where they apply") {
    Screen s;
    // the tester reads the devices itself: the launcher's only
    auto has = [](const std::vector<Section>& sections, Control c) {
        for (const Section& section : sections) {
            for (const Row& r : section.rows) {
                if (r.kind == RowKind::kControl && r.control == c) return true;
            }
        }
        return false;
    };
    CHECK(has(s.Rows(Category::kControllers), Control::kTestControllers));
    CHECK_FALSE(has(s.Rows(Category::kControllers, Where::kInGame), Control::kTestControllers));
    CHECK(has(s.Rows(Category::kVideos), Control::kVideosList));
    const auto lights_rows = s.Rows(Category::kLightsTest);
    const Section* lights = Named(lights_rows, "Test lights");
    REQUIRE(lights);
    CHECK(lights->rows.size() >= 6);
    // where the host can open the SDK's page, the launcher too
    CHECK(PageRowIndex(s.Rows(Category::kAdvanced), Category::kSdk) == -1);
    CHECK(PageRowIndex(s.Rows(Category::kAdvanced, Where::kInGame, true), Category::kSdk) >= 0);
    CHECK(PageRowIndex(s.Rows(Category::kAdvanced, Where::kLauncher, true), Category::kSdk) >= 0);
}

TEST_CASE("a page's row is in its section while the page has something to show") {
    Screen s;
    const auto labels = [&](Category c, std::string_view section) {
        const auto rows = s.Rows(c);
        const Section* found = Named(rows, section);
        return found ? Labels(*found) : std::vector<std::string>{};
    };
    using List = std::vector<std::string>;
    CHECK(labels(Category::kDisplay, "Other screens") ==
          List{"VR headset (experimental)", "CRT TV (MiSTer)"});
    CHECK(s.Rows(Category::kDisplay).back().name == "Other screens");
    // both are the native renderer's
    s.store.values["renderer"] = "emulated";
    CHECK(labels(Category::kDisplay, "Other screens").empty());
    s.store.values["renderer"] = "native";
    // the buttons while gamepads play guitar, the keys while the keyboard plays
    CHECK(PageRowIndex(s.Rows(Category::kControllers), Category::kGamepadButtons) == -1);
    s.store.values["controller_type"] = "7";
    CHECK(labels(Category::kControllers, "Gamepad as a guitar").back() == "Gamepad buttons");
    CHECK(labels(Category::kControllers, "Keyboard") == List{"Play with keyboard"});
    s.store.values["mnk_mode"] = "true";
    CHECK(labels(Category::kControllers, "Keyboard") == List{"Play with keyboard", "Keyboard keys"});
    CHECK(labels(Category::kControllers, "Instruments").back() == "Controller delay");
    CHECK(labels(Category::kLights, "Stage Kits").back() == "Test lights");
    // the index is the row's among all the rows
    const auto controllers = s.Rows(Category::kControllers);
    const int at = PageRowIndex(controllers, Category::kDelays);
    REQUIRE(at >= 0);
    CHECK(controllers[0].rows[size_t(at)].index == int(Category::kDelays));

    // changed while something on it is
    const Row crt = [&] {
        for (const Section& section : s.Rows(Category::kDisplay)) {
            for (const Row& row : section.rows) {
                if (row.kind == RowKind::kControl && row.control == Control::kPage &&
                    row.index == int(Category::kCrt)) {
                    return row;
                }
            }
        }
        return Row{};
    }();
    REQUIRE(crt.control == Control::kPage);
    CHECK_FALSE(RowChanged(*s.model, crt));
    s.store.values["crt_output"] = "true";
    CHECK(RowChanged(*s.model, crt));
}

TEST_CASE("Advanced has the rarely needed rows by category, none of them in its own") {
    Screen s;
    const auto advanced = s.Rows(Category::kAdvanced);
    const Section* game = Named(advanced, "Game");
    REQUIRE(game);
    CHECK(Labels(*game) == std::vector<std::string>{"Allow writes to game folder", "Autosave"});
    const Section* display = Named(advanced, "Display");
    REQUIRE(display);
    CHECK(Labels(*display) == std::vector<std::string>{"Smooth frame pacing", "Game frame sync"});
    // the notes of the category's own sections aren't Advanced's
    CHECK_FALSE(display->note);
    for (const Section& section : s.Rows(Category::kGame)) {
        for (const Row& row : section.rows) CHECK(row.label != "Autosave");
    }
}

TEST_CASE("Render resolution is one row over the cap and the supersampling, any other mix Custom") {
    Screen s;
    const Row row = s.Of("native_max_height");
    CHECK(OpensList(row));
    CHECK(s.Value("native_max_height") == "Window size");
    CHECK(ApplyValue(*s.model, row, "720|100"));
    CHECK(s.Value("native_max_height") == "720p");
    CHECK(ApplyValue(*s.model, row, "0|200"));
    CHECK(s.store.values["native_max_height"] == "0");
    CHECK(s.store.values["native_supersampling"] == "200");
    CHECK(s.Value("native_max_height") == "2x window");
    CHECK(RowChanged(*s.model, row));
    // both set in band3.toml: kept as they are, last in the list
    s.store.values["native_max_height"] = "900";
    CHECK(s.Value("native_max_height") == "Custom");
    const auto choices = Choices(*s.model, row, s.lists);
    CHECK(choices.front().is_default);
    CHECK(choices.back().label == "Custom");
    CHECK(choices.back().current);
    CHECK(ApplyValue(*s.model, row, choices.back().value));
    CHECK(s.store.values["native_max_height"] == "900");
    CHECK(s.store.values["native_supersampling"] == "200");
    // left goes to the list's last, right nowhere
    CHECK(Stepped(*s.model, row, -1, s.lists) == "0|200");
    CHECK_FALSE(Stepped(*s.model, row, 1, s.lists));
    // Reset takes both back
    CHECK(ResetRow(*s.model, row));
    CHECK(s.Value("native_max_height") == "Window size");
    CHECK_FALSE(RowChanged(*s.model, row));
}

TEST_CASE("Band and crowd detail is one row over its three settings") {
    Screen s;
    const Row row = s.Of("force_band_detail");
    CHECK(s.Value("force_band_detail") == "Console");
    CHECK(ApplyValue(*s.model, row, "true|true|true"));
    for (const char* cvar : {"force_band_detail", "force_crowd_detail", "force_reflection_detail"}) {
        CHECK(s.store.values[cvar] == "true");
    }
    CHECK(s.Value("force_band_detail") == "High");
    s.store.values["force_band_detail"] = "false";
    s.store.values["force_crowd_detail"] = "false";
    // the last one alone still counts as a change, and as Custom
    CHECK(s.Value("force_band_detail") == "Custom");
    CHECK(RowChanged(*s.model, row));
    CHECK(ResetRow(*s.model, row));
    CHECK(s.store.values["force_reflection_detail"] == "false");
}

TEST_CASE("each kind of row shows its value as the screen words it") {
    Screen s;
    CHECK(s.Value("autosave") == "On");
    CHECK(s.Value("fast_start") == "Off");
    CHECK(s.Value("native_view_msaa") == "Console (2x)");
    CHECK(s.Value("disable_hair_shader") == "On");
    CHECK(s.Value("audio_maxqframes") == "8 blocks");
    CHECK(s.Value("background_fps") == "Venue default");
    CHECK(s.Value("song_speed") == "1.00x");
    CHECK(s.Value("left_stick_deadzone_percentage") == "15%");
    CHECK(s.Value("midi_keys_base_note") == "48 (C3)");
    CHECK(s.Value("fullscreen") == "Windowed");
    s.store.values["fullscreen"] = "true";
    CHECK(s.Value("fullscreen") == "Borderless");
    // empty text, folders at their default, a password
    CHECK(s.Value("music_video_ytdlp_path") == "Not set");
    CHECK(s.Value("user_data_root") == "Default");
    // a folder left at its default shows the folder that is
    s.env.cvars["user_data_root"].path_default = std::filesystem::path("C:/band3/user");
    s.Build();
    CHECK(s.Value("user_data_root") == "C:/band3/user");
    s.store.values["ha_mqtt_password"] = "hunter2";
    CHECK(s.Value("ha_mqtt_password") == "Set");
    // a typed value the list doesn't have is shown as it is
    s.store.values["forced_venue"] = "arena_04";
    CHECK(s.Value("forced_venue") == "arena_04");
    s.store.values["content_folders"] = "songs|D:/more";
    CHECK(s.Value("content_folders") == "2 folders");
}

TEST_CASE("online play: Test connection sits under the Rooms server, while it shows") {
    Screen s;
    s.store.values["liveless"] = "true";
    const auto without = s.Rows(Category::kOnline);
    const Section* online = Named(without, "Online play");
    REQUIRE(online);
    CHECK(std::ranges::none_of(online->rows, [](const Row& r) {
        return r.kind == RowKind::kControl && r.control == Control::kRoomsCheck;
    }));
    s.store.values["liveless_rooms"] = "true";
    const auto rows = s.Rows(Category::kOnline);
    online = Named(rows, "Online play");
    REQUIRE(online);
    const auto server = std::ranges::find_if(online->rows, [](const Row& r) {
        return r.setting && r.setting->cvar == "liveless_rooms_server";
    });
    REQUIRE(server != online->rows.end());
    REQUIRE(server + 1 != online->rows.end());
    CHECK((server + 1)->kind == RowKind::kControl);
    CHECK((server + 1)->control == Control::kRoomsCheck);
    CHECK((server + 1)->label == "Test Rooms connection");
}

TEST_CASE("GoCentral: Test GoCentral connection sits under its server, while it shows") {
    Screen s;
    const auto off = s.Rows(Category::kOnline);
    const auto has_check = [](const Section* section) {
        return section && std::ranges::any_of(section->rows, [](const Row& r) {
            return r.kind == RowKind::kControl && r.control == Control::kGoCentralCheck;
        });
    };
    CHECK_FALSE(has_check(Named(off, "GoCentral")));
    s.store.values["gocentral"] = "true";
    const auto rows = s.Rows(Category::kOnline);
    const Section* gocentral = Named(rows, "GoCentral");
    REQUIRE(gocentral);
    const auto server = std::ranges::find_if(gocentral->rows, [](const Row& r) {
        return r.setting && r.setting->cvar == "gocentral_address";
    });
    REQUIRE(server != gocentral->rows.end());
    REQUIRE(server + 1 != gocentral->rows.end());
    CHECK((server + 1)->kind == RowKind::kControl);
    CHECK((server + 1)->control == Control::kGoCentralCheck);
    CHECK((server + 1)->label == "Test GoCentral connection");
}

TEST_CASE("scrobbling: the Last.fm account says whose it is, and Check token sits under the token") {
    Screen s;
    s.store.values["lastfm_enabled"] = "true";
    s.store.values["listenbrainz_enabled"] = "true";
    const auto apps = s.Rows(Category::kOtherApps);
    const Section* scrobbling = Named(apps, "Scrobbling");
    REQUIRE(scrobbling);
    // the user is the account row's companion, not a row of its own
    CHECK(Labels(*scrobbling) == std::vector<std::string>{"Last.fm", "Last.fm account", "ListenBrainz",
                                                          "ListenBrainz token", "Check token"});
    CHECK(scrobbling->rows.back().control == Control::kListenBrainzCheck);

    CHECK(s.Value("lastfm_session") == "Not signed in");
    s.store.values["lastfm_session"] = "sk-secret";
    CHECK(s.Value("lastfm_session") == "Signed in");
    s.store.values["lastfm_user"] = "someone";
    CHECK(s.Value("lastfm_session") == "Signed in as someone");
    // the session is a secret, as a password is
    CHECK(s.model->Secret("lastfm_session"));

    // with ListenBrainz off, its token and the check go
    s.store.values["listenbrainz_enabled"] = "false";
    const auto off = s.Rows(Category::kOtherApps);
    CHECK(Labels(*Named(off, "Scrobbling")) ==
          std::vector<std::string>{"Last.fm", "Last.fm account", "ListenBrainz"});
}

TEST_CASE("a mic slot and a controller type's delay show theirs") {
    Screen s;
    s.lists.mics = {"Rock Band USB Mic", "Headset"};
    const Setting* mics = FindSetting(SettingTable(), "usb_mic_devices");
    const Row slot0{.kind = RowKind::kMicSlot, .setting = mics, .index = 0, .label = "Mic 1"};
    const Row slot1{.kind = RowKind::kMicSlot, .setting = mics, .index = 1, .label = "Mic 2"};
    CHECK(ValueText(*s.model, slot0, s.lists) == "System default");
    CHECK(ValueText(*s.model, slot1, s.lists) == "None");
    CHECK(ApplyValue(*s.model, slot1, "Headset"));
    CHECK(s.store.values["usb_mic_devices"] == ",Headset");
    CHECK(ValueText(*s.model, slot0, s.lists) == "None");
    CHECK(ValueText(*s.model, slot1, s.lists) == "Headset");
    s.store.values["usb_mic_devices"] = "Gone";
    CHECK(ValueText(*s.model, slot0, s.lists) == "Gone (not connected)");

    const Setting* lag = FindSetting(SettingTable(), "joypad_lag");
    const Row guitar{.kind = RowKind::kLagType, .setting = lag, .index = 0, .label = "Guitar"};
    CHECK(ValueText(*s.model, guitar, s.lists) == "Default");
    CHECK_FALSE(RowChanged(*s.model, guitar));
    const auto first = Stepped(*s.model, guitar, 1, s.lists);
    REQUIRE(first);
    CHECK(ApplyValue(*s.model, guitar, *first));
    CHECK(ValueText(*s.model, guitar, s.lists) == "0 ms");
    CHECK(ApplyValue(*s.model, guitar, *Stepped(*s.model, guitar, 1, s.lists)));
    CHECK(ValueText(*s.model, guitar, s.lists) == "1 ms");
    CHECK(RowChanged(*s.model, guitar));
    CHECK(ResetRow(*s.model, guitar));
    CHECK(ValueText(*s.model, guitar, s.lists) == "Default");
}

TEST_CASE("left and right change a value, and stop at its ends") {
    Screen s;
    const Row msaa = s.Of("native_view_msaa");
    CHECK(Stepped(*s.model, msaa, 1, s.lists) == "2|true");
    CHECK(Stepped(*s.model, msaa, -1, s.lists) == "1|true");
    s.store.values["native_view_msaa"] = "4";
    s.store.values["native_fxaa"] = "true";
    CHECK_FALSE(Stepped(*s.model, msaa, 1, s.lists));
    CHECK(Stepped(*s.model, s.Of("fast_start"), 1, s.lists) == "true");
    CHECK_FALSE(Stepped(*s.model, s.Of("fast_start"), -1, s.lists));
    CHECK(Stepped(*s.model, s.Of("audio_maxqframes"), -1, s.lists) == "7");
    s.store.values["audio_maxqframes"] = "4";
    CHECK_FALSE(Stepped(*s.model, s.Of("audio_maxqframes"), -1, s.lists));
    CHECK(Stepped(*s.model, s.Of("song_speed"), 1, s.lists) == "1.05");
    CHECK(Stepped(*s.model, s.Of("left_stick_deadzone_percentage"), -1, s.lists) == "0.14");
    CHECK(Stepped(*s.model, s.Of("background_fps"), 1, s.lists) == "5");
    // text has no steps: A types it
    CHECK_FALSE(Stepped(*s.model, s.Of("music_video_ytdlp_path"), 1, s.lists));
    // the window's mode goes through both its settings
    const Row mode = s.Of("fullscreen");
    const auto next = Stepped(*s.model, mode, 1, s.lists);
    REQUIRE(next);
    CHECK(ApplyValue(*s.model, mode, *next));
    CHECK(s.store.values["fullscreen"] == "true");
    CHECK(s.store.values["fullscreen_exclusive"] == "false");
}

TEST_CASE("a list's choices mark the current one and the default") {
    Screen s;
    s.store.values["native_view_msaa"] = "4";
    const auto choices = Choices(*s.model, s.Of("native_view_msaa"), s.lists);
    REQUIRE(choices.size() == 6);
    CHECK(choices[4].current);
    CHECK(choices[2].is_default);
    CHECK_FALSE(choices[0].current);
    // a value typed in that the list doesn't have is a choice of its own, current
    s.store.values["forced_venue"] = "arena_04";
    const auto venues = Choices(*s.model, s.Of("forced_venue"), s.lists);
    REQUIRE_FALSE(venues.empty());
    CHECK(venues.back().current);
    CHECK(venues.back().label == "arena_04");
    // imported venue choices are hidden until imported, unless already chosen
    CHECK(std::ranges::none_of(venues, [](const ChoiceItem& c) { return c.value == "rb1"; }));
    s.store.values["forced_venue"] = "rb1";
    const auto picked_rb1 = Choices(*s.model, s.Of("forced_venue"), s.lists);
    CHECK(std::ranges::any_of(picked_rb1, [](const ChoiceItem& c) {
        return c.value == "rb1" && c.current;
    }));
    // monitors by name once they're listed
    s.lists.monitors.push_back({.name = "DELL U2720Q", .primary = true});
    s.lists.monitors.push_back({.name = "LG OLED"});
    const auto monitors = Choices(*s.model, s.Of("monitor"), s.lists);
    REQUIRE(monitors.size() == 3);
    CHECK(monitors[0].label == "Default");
    CHECK(monitors[1].label == "DELL U2720Q (primary)");
    CHECK(monitors[2].value == "2");
}

TEST_CASE("window sizes: the monitor's, then the presets, each not 16:9 with its shape") {
    Screen s;
    auto labels = [&] {
        std::vector<std::string> out;
        for (const ChoiceItem& c : Choices(*s.model, s.Of("resolution"), s.lists)) out.push_back(c.label);
        return out;
    };
    auto has = [](const std::vector<std::string>& list, std::string_view label) {
        return std::ranges::find(list, label) != list.end();
    };
    // no monitors listed: the presets, 4:3 ones among them
    auto presets = labels();
    CHECK(presets.front() == "Default");
    CHECK(has(presets, "1920 x 1080"));
    CHECK(has(presets, "1440 x 1080 (4:3)"));
    CHECK(has(presets, "960 x 720 (4:3)"));
    // a monitor's sizes come first, a preset it has listed once
    Monitor m{.name = "CRT", .primary = true, .current = {1600, 1200, 60}};
    m.modes = {{1920, 1200, 60}, {1600, 1200, 60}, {1440, 1080, 60}, {1280, 1024, 60},
               {2560, 1080, 60}};
    s.lists.monitors.push_back(m);
    const auto listed = labels();
    REQUIRE(listed.size() > 5);
    CHECK(listed[1] == "1920 x 1200 (16:10)");
    CHECK(listed[2] == "1600 x 1200 (4:3, desktop)");
    CHECK(listed[3] == "1440 x 1080 (4:3)");
    CHECK(listed[4] == "1280 x 1024 (5:4)");
    CHECK(listed[5] == "2560 x 1080 (21:9)");
    CHECK(std::ranges::count(listed, std::string("1440 x 1080 (4:3)")) == 1);
    // the one saved is current, written as a size or as the SDK's preset
    s.store.values["resolution"] = "480p";
    const auto choices = Choices(*s.model, s.Of("resolution"), s.lists);
    const auto current = std::ranges::find_if(choices, [](const ChoiceItem& c) { return c.current; });
    REQUIRE(current != choices.end());
    CHECK(current->label == "640 x 480 (4:3)");
}

TEST_CASE("search finds rows in every category by label and description") {
    Screen s;
    const auto found = SearchRows(*s.model, "anti-ALIAS", RowOptions{});
    REQUIRE(found.size() == 1);
    CHECK(found[0].name == "Graphics");
    CHECK(found[0].rows[0].label == "Anti-aliasing");
    // the description too
    const auto crackle = SearchRows(*s.model, "crackles", RowOptions{});
    REQUIRE(crackle.size() == 1);
    CHECK(crackle[0].rows[0].label == "Audio buffer");
    // a merged row by the names of all it sets
    const auto merged = SearchRows(*s.model, "native_supersampling", RowOptions{});
    REQUIRE(merged.size() == 1);
    CHECK(merged[0].rows[0].label == "Render resolution");
    // a page's rows too, under where they are
    const auto page = SearchRows(*s.model, "Groovy_MiSTer core for", RowOptions{});
    REQUIRE(page.size() == 1);
    CHECK(page[0].name == "Display > CRT TV");
    CHECK(page[0].rows[0].label == "Play on CRT TV");
    CHECK(SearchRows(*s.model, "", RowOptions{}).empty());
    CHECK(SearchRows(*s.model, "zzzz nothing", RowOptions{}).empty());
}

TEST_CASE("the SDK's settings have their own page, which Advanced's last row leads to") {
    RegistryCvar logging{.name = "native_new_switch", .category = "Band3/Advanced/Logging", .type = ValueType::kBool,
                         .description = "A new switch"};
    RegistryCvar gpu{.name = "gpu_debug", .category = "gpu", .type = ValueType::kBool,
                     .description = "Turn on the GPU's debug layer"};
    RegistryCvar bind{.name = "bind_pause_menu", .category = "Keybinds", .type = ValueType::kString,
                      .description = "Open band3's pause menu"};
    const std::vector<RegistryCvar> registry = {logging, gpu, bind};
    const GeneratedRows generated(registry, SettingTable());
    const std::vector<Setting> table = JoinTables(SettingTable(), generated.Rows());

    Environment env;
    env.windows = true;
    MapStore store;
    for (const Setting& s : table) env.cvars[std::string(s.cvar)] = Facts(ValueType::kString, "");
    env.cvars["native_new_switch"] = Facts(ValueType::kBool, "false");
    env.cvars["native_new_switch"].description = logging.description;
    env.cvars["gpu_debug"] = Facts(ValueType::kBool, "false");
    env.cvars["gpu_debug"].description = gpu.description;
    env.cvars["bind_pause_menu"] = Facts(ValueType::kString, "Escape");
    env.cvars["bind_pause_menu"].description = bind.description;
    store.values = {{"native_new_switch", "false"}, {"gpu_debug", "false"}, {"bind_pause_menu", "Escape"}};
    const SettingsModel model(table, env, store);

    // a section per registry category, the binds as Keys
    const auto page = CategoryRows(model, Category::kSdk, RowOptions{});
    REQUIRE(page.size() == 2);
    CHECK(page[0].name == "gpu");
    CHECK(Labels(page[0]) == std::vector<std::string>{"gpu_debug"});
    CHECK(page[1].name == "Keys");
    REQUIRE(page[1].rows.size() == 1);
    const Row& key = page[1].rows[0];
    CHECK(key.setting->widget == Widget::kKey);
    DeviceLists lists;
    CHECK(ValueText(model, key, lists) == "Escape");
    CHECK(Choices(model, key, lists).empty());
    CHECK_FALSE(Stepped(model, key, 1, lists));
    CHECK_FALSE(OpensList(key));
    CHECK_FALSE(TypesText(key));
    store.values["bind_pause_menu"] = "";
    CHECK(ValueText(model, key, lists) == "None");

    // not in the list of categories, nor in search, by name or description
    CHECK(std::ranges::find(Categories(), Category::kSdk) == Categories().end());
    CHECK(SearchRows(model, "gpu_debug", RowOptions{}).empty());
    CHECK(SearchRows(model, "debug layer", RowOptions{}).empty());
    CHECK(SearchRows(model, "bind_pause", RowOptions{.sdk_settings = true}).empty());
    // nor are band3's internal ones, on their own page behind a warning
    CHECK(SearchRows(model, "native_new_switch", RowOptions{}).empty());
    const auto developer = CategoryRows(model, Category::kDeveloper, RowOptions{});
    REQUIRE(developer.size() == 1);
    CHECK(developer[0].name == "Logging");

    // Advanced ends with the way there, in the launcher and in game
    for (const Where where : {Where::kLauncher, Where::kInGame}) {
        const auto advanced = CategoryRows(model, Category::kAdvanced, RowOptions{.where = where, .sdk_settings = true});
        // the table's advanced rows by category, then the ways to the two pages
        REQUIRE(advanced.size() >= 2);
        CHECK(advanced.front().name == "Game");
        CHECK(advanced.back().name == "More");
        CHECK(Labels(advanced.back()) == std::vector<std::string>{"Developer settings", "SDK settings"});
        for (const Row& row : advanced.back().rows) {
            CHECK(row.kind == RowKind::kControl);
            CHECK(row.control == Control::kPage);
        }
        // and B from the page goes back to that row
        int before = 0;
        for (size_t i = 0; i + 1 < advanced.size(); i++) before += int(advanced[i].rows.size());
        CHECK(PageRowIndex(advanced, Category::kDeveloper) == before);
        CHECK(PageRowIndex(advanced, Category::kSdk) == before + 1);
    }
    CHECK(PageRowIndex(page, Category::kSdk) == -1);

    // without the emulated GPU's own settings (rexglue v0.11 has them only
    // while its driver draws), the page's gpu section says when they're
    // listed, on the launcher and in game alike
    for (const Where where : {Where::kLauncher, Where::kInGame}) {
        const auto rows = CategoryRows(model, Category::kSdk, RowOptions{.where = where});
        REQUIRE(rows.size() == 2);
        REQUIRE(rows[0].note);
        CHECK(rows[0].note->find("Emulated GPU") != std::string::npos);
        CHECK(rows[0].note->find("Renderer") != std::string::npos);
    }
}

TEST_CASE("with the emulated GPU's own settings listed, the gpu section has no note") {
    RegistryCvar gpu{.name = "gpu.vulkan_device", .category = "gpu", .type = ValueType::kInt};
    RegistryCvar xenos{.name = "gpu.xenos.readback", .category = "gpu.xenos", .type = ValueType::kBool};
    const std::vector<RegistryCvar> registry = {gpu, xenos};
    const GeneratedRows generated(registry, SettingTable());
    const std::vector<Setting> table = JoinTables(SettingTable(), generated.Rows());
    Environment env;
    MapStore store;
    for (const Setting& s : table) env.cvars[std::string(s.cvar)] = Facts(ValueType::kString, "");
    env.cvars["gpu.vulkan_device"] = Facts(ValueType::kInt, "0");
    env.cvars["gpu.xenos.readback"] = Facts(ValueType::kBool, "false");
    const SettingsModel model(table, env, store);

    const auto page = CategoryRows(model, Category::kSdk, RowOptions{.where = Where::kLauncher});
    REQUIRE(page.size() == 2);
    CHECK(page[0].name == "gpu");
    CHECK_FALSE(page[0].note);
    CHECK(page[1].name == "gpu.xenos");
}

TEST_CASE("a page without the SDK's gpu settings gets a gpu section saying when the emulated GPU's are listed") {
    RegistryCvar apu{.name = "apu_debug", .category = "apu", .type = ValueType::kBool, .description = "APU"};
    RegistryCvar kernel{.name = "kernel_debug", .category = "kernel", .type = ValueType::kBool,
                        .description = "Kernel"};
    const std::vector<RegistryCvar> registry = {apu, kernel};
    const GeneratedRows generated(registry, SettingTable());
    const std::vector<Setting> table = JoinTables(SettingTable(), generated.Rows());
    Environment env;
    MapStore store;
    for (const Setting& s : table) env.cvars[std::string(s.cvar)] = Facts(ValueType::kString, "");
    env.cvars["apu_debug"] = Facts(ValueType::kBool, "false");
    env.cvars["kernel_debug"] = Facts(ValueType::kBool, "false");
    const SettingsModel model(table, env, store);

    for (const Where where : {Where::kLauncher, Where::kInGame}) {
        const auto page = CategoryRows(model, Category::kSdk, RowOptions{.where = where});
        REQUIRE(page.size() == 3);
        // where it'd be by name, with no rows: a note alone
        CHECK(page[0].name == "apu");
        CHECK(page[1].name == kGpuSection);
        CHECK(page[1].rows.empty());
        REQUIRE(page[1].note);
        CHECK(page[1].note->find("Emulated GPU") != std::string::npos);
        CHECK(page[2].name == "kernel");
    }
}

TEST_CASE("the category list has a page under its parent only while it's open") {
    const int n = int(Categories().size());
    REQUIRE(Categories().back() == Category::kAdvanced);
    for (const Category open : Categories()) {
        CHECK(CategoryListCount(open) == n);
        for (int i = 0; i < n; i++) CHECK(CategoryListEntry(open, i) == Categories()[size_t(i)]);
        CHECK(Categories()[size_t(CategoryListIndex(open))] == open);
    }
    for (const SettingsPage& page : SettingsPages()) {
        INFO(page.label);
        CHECK(CategoryListCount(page.page) == n + 1);
        const int at = CategoryListIndex(page.page);
        CHECK(CategoryListEntry(page.page, at) == page.page);
        // up from it is its parent; the others keep their order around it
        CHECK(CategoryListEntry(page.page, at - 1) == page.parent);
        std::vector<Category> others;
        for (int i = 0; i <= n; i++) {
            if (i != at) others.push_back(CategoryListEntry(page.page, i));
        }
        CHECK(std::ranges::equal(others, Categories()));
        // shown again (after Play or Rooms), one behind a warning is its
        // parent: only the warning leads there
        CHECK(CategoryOnShow(page.page) == (page.Warns() ? page.parent : page.page));
    }
    for (const Category c : Categories()) CHECK(CategoryOnShow(c) == c);
}

TEST_CASE("Content Import shows Add a copy, per-game sections, and Import all") {
    Environment env;
    MapStore store;
    const SettingsModel model(SettingTable(), env, store);

    // Without user_data_root (content_import = false): note only
    const auto unavailable = CategoryRows(model, Category::kImport, RowOptions{.content_import = false});
    REQUIRE(unavailable.size() == 1);
    CHECK(unavailable[0].rows.empty());
    CHECK(unavailable[0].note.has_value());

    // Empty copy list: Add a copy row + intro note
    const auto empty = CategoryRows(model, Category::kImport, RowOptions{.content_import = true});
    REQUIRE(empty.size() == 1);
    REQUIRE(empty[0].rows.size() == 1);
    CHECK(empty[0].rows[0].control == Control::kImportAddCopy);

    // Two copies + Import all
    RowOptions opts;
    opts.content_import = true;
    opts.import_all = true;
    opts.import_groups = {
        {.header = "Rock Band 2 — D:\\RB2.iso",
         .status = "Not imported yet.",
         .type_labels = {"Songs"},
         .action_label = "Import"},
        {.header = "Rock Band — E:\\RB1.iso",
         .status = "Imported 2026-11-24 · 58 songs · up to date.",
         .type_labels = {"Songs"},
         .action_label = "Rebuild / Remove"},
    };
    const auto filled = CategoryRows(model, Category::kImport, opts);
    REQUIRE(filled.size() == 3);
    REQUIRE(filled[0].rows.size() == 2);
    CHECK(filled[0].rows[0].control == Control::kImportAddCopy);
    CHECK(filled[0].rows[1].control == Control::kImportAll);
    CHECK(filled[1].name == "Rock Band 2 — D:\\RB2.iso");
    REQUIRE(filled[1].rows.size() == 2);
    CHECK(filled[1].rows[0].control == Control::kImportGameType);
    CHECK(filled[1].rows[0].index == ((0 << 8) | 0));
    CHECK(filled[1].rows[1].control == Control::kImportGameAction);
    CHECK(filled[1].rows[1].index == 0);
    CHECK(filled[2].rows[0].index == ((1 << 8) | 0));
    CHECK(filled[2].rows[1].index == 1);

    // Clone Hero and YARG songs: last, its status the section's note
    opts.clonehero_status = "3 found, 2 converted, 1 left out.";
    const auto with_ch = CategoryRows(model, Category::kImport, opts);
    REQUIRE(with_ch.size() == 4);
    CHECK(with_ch[3].name == "Clone Hero and YARG songs");
    CHECK(with_ch[3].note == "3 found, 2 converted, 1 left out.");
    REQUIRE(with_ch[3].rows.size() == 3);
    CHECK(with_ch[3].rows[0].control == Control::kCloneHeroSongs);
    CHECK(with_ch[3].rows[1].control == Control::kCloneHeroPause);
    CHECK(with_ch[3].rows[2].control == Control::kCloneHeroRebuild);
}

TEST_CASE("a key bind says which other binds have its key, by the key, not its name") {
    RegistryCvar pause{.name = "bind_pause_menu", .category = "Keybinds", .type = ValueType::kString};
    RegistryCvar lab{.name = "bind_instrument_lab", .category = "Keybinds", .type = ValueType::kString};
    RegistryCvar rooms{.name = "bind_liveless_rooms", .category = "Keybinds", .type = ValueType::kString};
    RegistryCvar text{.name = "gpu_name", .category = "GPU", .type = ValueType::kString};
    const std::vector<RegistryCvar> registry = {pause, lab, rooms, text};
    const GeneratedRows generated(registry, SettingTable());
    const std::vector<Setting> table = JoinTables(SettingTable(), generated.Rows());
    Environment env;
    MapStore store;
    for (const Setting& s : table) env.cvars[std::string(s.cvar)] = Facts(ValueType::kString, "");
    store.values = {{"bind_pause_menu", "Escape"},
                    {"bind_instrument_lab", "F6"},
                    {"bind_liveless_rooms", "F10"},
                    {"gpu_name", "F6"}};
    const SettingsModel model(table, env, store);
    const Setting& lab_row = *model.Find("bind_instrument_lab");
    const Setting& rooms_row = *model.Find("bind_liveless_rooms");

    CHECK(SameKeyBinds(model, lab_row).empty());
    // a text setting that reads like a key isn't a bind
    store.values["bind_liveless_rooms"] = "F6";
    REQUIRE(SameKeyBinds(model, lab_row).size() == 1);
    CHECK(SameKeyBinds(model, lab_row)[0].setting->cvar == "bind_liveless_rooms");
    CHECK(SameKeyBinds(model, lab_row)[0].key == "F6");
    CHECK(SameKeyBinds(model, rooms_row)[0].setting->cvar == "bind_instrument_lab");
    // Return and the keypad's Enter are one key
    store.values["bind_pause_menu"] = "Return";
    store.values["bind_liveless_rooms"] = "NumpadEnter";
    REQUIRE(SameKeyBinds(model, rooms_row).size() == 1);
    CHECK(SameKeyBinds(model, rooms_row)[0].setting->cvar == "bind_pause_menu");
    // none, or a name the SDK doesn't know, shares nothing
    store.values["bind_liveless_rooms"] = "";
    store.values["bind_pause_menu"] = "";
    CHECK(SameKeyBinds(model, rooms_row).empty());
    store.values["bind_liveless_rooms"] = "Nonsense";
    store.values["bind_pause_menu"] = "Nonsense";
    CHECK(SameKeyBinds(model, rooms_row).empty());
}

TEST_CASE("controller keys are lists of chords that say which binds share each") {
    RegistryCvar pause{.name = "bind_pause_menu", .category = "Input/Keybinds/System", .type = ValueType::kString};
    RegistryCvar lab{.name = "bind_instrument_lab", .category = "Input/Keybinds/System", .type = ValueType::kString};
    RegistryCvar a{.name = "keybind_a", .category = "Input/Keybinds/Controller", .type = ValueType::kString};
    RegistryCvar up{.name = "keybind_dpad_up", .category = "Input/Keybinds/Controller", .type = ValueType::kString};
    RegistryCvar rup{.name = "keybind_rstick_up", .category = "Input/Keybinds/Controller", .type = ValueType::kString};
    const std::vector<RegistryCvar> registry = {pause, lab, a, up, rup};
    const GeneratedRows generated(registry, SettingTable());
    const std::vector<Setting> table = JoinTables(SettingTable(), generated.Rows());
    Environment env;
    MapStore store;
    for (const Setting& s : table) env.cvars[std::string(s.cvar)] = Facts(ValueType::kString, "");
    store.values = {{"bind_pause_menu", "Escape"},
                    {"bind_instrument_lab", "F6"},
                    {"mnk_mode", "true"},
                    {"keybind_a", "Semicolon,Space"},
                    {"keybind_dpad_up", "Shift+Up"},
                    {"keybind_rstick_up", "Up"}};
    const SettingsModel model(table, env, store);
    const Setting& a_row = *model.Find("keybind_a");
    const Setting& up_row = *model.Find("keybind_dpad_up");
    const Setting& rup_row = *model.Find("keybind_rstick_up");
    const Setting& lab_row = *model.Find("bind_instrument_lab");

    // band3's binds are the SDK page's; the controller's are the Keyboard keys
    // page's, and only while the keyboard plays
    const auto sdk = CategoryRows(model, Category::kSdk, RowOptions{.where = Where::kInGame});
    // (the gpu section before it, by name whatever the case, is the note that
    // the emulated GPU's settings aren't listed)
    REQUIRE(sdk.size() == 2);
    CHECK(sdk[0].name == kGpuSection);
    CHECK(sdk[0].rows.empty());
    CHECK(sdk[1].name == "Keys");
    const auto keyboard = [&] {
        return CategoryRows(model, Category::kKeyboardKeys, RowOptions{.where = Where::kInGame});
    };
    store.values["mnk_mode"] = "false";
    CHECK(keyboard().empty());
    store.values["mnk_mode"] = "true";
    const std::vector<Section> page = keyboard();
    REQUIRE(page.size() == 2);
    CHECK(page[0].rows.size() + page[1].rows.size() == 25);
    // spaced out, and A waits for a chord (no list, no typing)
    const Row& key = page[0].rows[0];
    REQUIRE(key.setting->cvar == "keybind_a");
    CHECK(key.setting->widget == Widget::kKeyList);
    DeviceLists lists;
    CHECK(ValueText(model, key, lists) == "Semicolon, Space");
    CHECK_FALSE(OpensList(key));
    CHECK_FALSE(TypesText(key));
    CHECK(Choices(model, key, lists).empty());

    // Up and Shift+Up are two chords: nothing shared
    CHECK(SameKeyBinds(model, up_row).empty());
    CHECK(SameKeyBinds(model, rup_row).empty());
    CHECK(SameKeyBinds(model, a_row).empty());
    // the same chord, however written, is
    store.values["keybind_a"] = "Semicolon,Space,Up";
    REQUIRE(SameKeyBinds(model, a_row).size() == 1);
    CHECK(SameKeyBinds(model, a_row)[0].key == "Up");
    CHECK(SameKeyBinds(model, a_row)[0].setting->cvar == "keybind_rstick_up");
    store.values["keybind_dpad_up"] = "Shift+Up, Up";
    const auto shared = SameKeyBinds(model, a_row);
    REQUIRE(shared.size() == 2);
    CHECK(shared[0].key == "Up");
    CHECK(shared[1].key == "Up");
    CHECK(shared[0].setting->cvar == "keybind_dpad_up");
    CHECK(shared[1].setting->cvar == "keybind_rstick_up");
    // a key bind fires on its key whatever's held, so it shares every chord of it
    store.values["keybind_a"] = "Shift+F6,Space";
    REQUIRE(SameKeyBinds(model, a_row).size() == 1);
    CHECK(SameKeyBinds(model, a_row)[0].key == "Shift+F6");
    CHECK(SameKeyBinds(model, a_row)[0].setting->cvar == "bind_instrument_lab");
    REQUIRE(SameKeyBinds(model, lab_row).size() == 1);
    CHECK(SameKeyBinds(model, lab_row)[0].key == "F6");
    CHECK(SameKeyBinds(model, lab_row)[0].setting->cvar == "keybind_a");
    // in the order of the row's own chords
    store.values["keybind_a"] = "Escape,Shift+F6";
    const auto both = SameKeyBinds(model, a_row);
    REQUIRE(both.size() == 2);
    CHECK(both[0].key == "Escape");
    CHECK(both[0].setting->cvar == "bind_pause_menu");
    CHECK(both[1].key == "Shift+F6");
    // an empty list, or unknown keys, share nothing
    store.values["keybind_a"] = "";
    CHECK(SameKeyBinds(model, a_row).empty());
    CHECK(ValueText(model, key, lists) == "None");
    store.values["keybind_a"] = "Banana,shift+F6";
    store.values["keybind_rstick_up"] = "Banana";
    CHECK(SameKeyBinds(model, a_row).empty());
}

TEST_CASE("long lists open beside their row; short ones step") {
    Screen s;
    CHECK(OpensList(s.Of("monitor")));
    CHECK(OpensList(s.Of("resolution")));
    CHECK(OpensList(s.Of("midi_drums_device")));
    CHECK(OpensList(s.Of("frame_cap")));
    CHECK_FALSE(OpensList(s.Of("native_view_msaa")));
    CHECK_FALSE(OpensList(s.Of("autosave")));
}

TEST_CASE("the lights' tries carry their note") {
    Screen s;
    const auto sections = s.Rows(Category::kLightsTest);
    const auto it = std::ranges::find(sections, std::string("Test lights"), &Section::name);
    REQUIRE(it != sections.end());
    CHECK(it->note);
}
TEST_CASE("a section says which of its rows are locked, and why") {
    Screen s;
    {
        const auto sections = s.Rows(Category::kGame);
        const auto folders = std::ranges::find(sections, std::string("Folders"), &Section::name);
        REQUIRE(folders != sections.end());
        CHECK_FALSE(folders->note);
    }
    s.env.cvars["user_data_root"].lock = Lock::kCommandLine;
    s.Build();
    const auto sections = s.Rows(Category::kGame);
    const auto folders = std::ranges::find(sections, std::string("Folders"), &Section::name);
    REQUIRE(folders != sections.end());
    REQUIRE(folders->note);
    CHECK(folders->note->find("command line") != std::string::npos);
    CHECK(folders->note->find("User data folder") != std::string::npos);
}
TEST_CASE("the controllers left out: a list of the connected ones, each picked to toggle it") {
    Screen s;
    s.lists.controllers = {
        {.name = "Steam Deck", .key = "Steam Deck|11", .player = 0, .deck_aside = true},
        {.name = "Xbox Series X Controller", .key = "Xbox Series X Controller|22", .player = 1},
        {.name = "Guitar", .key = "Guitar|33", .player = 0, .left_out = true},
    };
    s.store.values["left_out_controllers"] = "Guitar|33;Drums|44";
    const Row row = s.Of("left_out_controllers");
    CHECK(OpensList(row));
    CHECK_FALSE(TypesText(row));
    CHECK_FALSE(Stepped(*s.model, row, 1, s.lists));
    CHECK(s.Value("left_out_controllers") == "Guitar, Drums, Steam Deck");

    const auto choices = Choices(*s.model, row, s.lists);
    REQUIRE(choices.size() == 4);
    // the Deck setting's: picking it changes nothing here
    CHECK(choices[0].label == "Steam Deck - Ignored (Deck controls)");
    CHECK(choices[0].value == "Guitar|33;Drums|44");
    CHECK(choices[1].label == "Xbox Series X Controller - Player 1");
    CHECK(choices[1].value == "Guitar|33;Drums|44;Xbox Series X Controller|22");
    CHECK(choices[2].label == "Guitar - Ignored");
    CHECK(choices[2].value == "Drums|44");
    // one left out that isn't connected, to bring back
    CHECK(choices[3].label == "Drums (not connected) - Ignored");
    CHECK(choices[3].value == "Guitar|33");
    CHECK(std::ranges::none_of(choices, &ChoiceItem::current));

    CHECK(ApplyValue(*s.model, row, choices[1].value));
    CHECK(s.store.values["left_out_controllers"] == "Guitar|33;Drums|44;Xbox Series X Controller|22");
}

TEST_CASE("each MIDI driver's first port passes over the ports those starting before it take") {
    Screen s;
    s.lists.midi_ports = {{.name = "TD-17", .port = "TD-17 0"},
                          {.name = "Keystation", .port = "Keystation 1"},
                          {.name = "TriplePlay", .port = "TriplePlay 2"}};
    s.store.values["midi_drums"] = "true";
    s.store.values["midi_keys"] = "true";
    s.store.values["midi_guitar"] = "true";
    auto first = [&](std::string_view cvar) {
        return Choices(*s.model, s.Of(cvar), s.lists).front().label;
    };
    CHECK(first("midi_drums_device") == "First port (TD-17)");
    CHECK(first("midi_keys_device") == "First port (Keystation)");
    CHECK(first("midi_guitar_device") == "First port (TriplePlay)");
    // a keyboard that's off takes none
    s.store.values["midi_keys"] = "false";
    CHECK(first("midi_guitar_device") == "First port (Keystation)");
    // a kit that named the keyboard's port leaves the first one free
    s.store.values["midi_drums_device"] = "Keystation";
    CHECK(first("midi_guitar_device") == "First port (TD-17)");
    // the pedal reads the guitar's port unless it's given one
    CHECK(first("midi_guitar_overdrive_device") == "Same as guitar");
}

TEST_CASE("with no controllers and none left out, the list says so") {
    Screen s;
    CHECK(s.Value("left_out_controllers") == "None");
    const auto choices = Choices(*s.model, s.Of("left_out_controllers"), s.lists);
    REQUIRE(choices.size() == 1);
    CHECK(choices[0].label == "No controllers found");
}
