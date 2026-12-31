// Checks the settings' categories and their pages (src/Launcher/launcher_settings.h):
// every setting the launcher and the in-game settings show has its place, in
// the order and sections the redesign laid out, under a label no other row
// of its category shares; the rows generated from the registry land in them
// too; and what the Settings screen asks of the model per category.

#include <doctest/doctest.h>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "src/Launcher/generated_rows.h"
#include "src/Launcher/launcher_settings.h"

using namespace band3::launcher;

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

// every cvar of the real table registered, as a string at "" (renderer at
// `renderer`); the emulated GPU's own settings too, as in a run with it
struct RealTable {
    Environment env;
    MapStore store;
    std::optional<SettingsModel> model;

    explicit RealTable(const char* renderer = "native", bool in_game = false) {
        env.windows = true;
        env.in_game = in_game;
        for (const Setting& s : SettingTable()) {
            CvarFacts f;
            f.exists = true;
            env.cvars[std::string(s.cvar)] = f;
        }
        store.values["renderer"] = renderer;
        model.emplace(SettingTable(), env, store);
    }
};

std::vector<std::string_view> Sections(Category category) {
    return SectionsOf(SettingTable(), category);
}

using Names = std::vector<std::string_view>;

}

TEST_CASE("there are twelve categories, in order") {
    const std::span<const Category> all = Categories();
    REQUIRE(all.size() == 12);
    std::vector<std::string_view> names;
    for (const Category c : all) names.push_back(CategoryName(c));
    CHECK(names == Names{"Game", "Gameplay", "Display", "Graphics", "Audio", "Controllers",
                         "Music Videos", "Lights", "Online", "Other Apps", "Content Import",
                         "Advanced"});
}

TEST_CASE("each category says in a line what it's for") {
    for (const Category c : Categories()) {
        const std::string_view about = CategoryAbout(c);
        CHECK_MESSAGE(!about.empty(), CategoryName(c));
        // one line in the panel, roughly: a sentence, not a paragraph
        CHECK_MESSAGE(about.size() < 110, CategoryName(c));
        CHECK_MESSAGE(about.back() == '.', CategoryName(c));
    }
}

TEST_CASE("a page is a category of its own behind a row of another's") {
    std::set<Category> pages;
    for (const SettingsPage& page : SettingsPages()) {
        INFO(page.label);
        CHECK(pages.insert(page.page).second);
        // not in the list, and its parent is
        CHECK(std::ranges::find(Categories(), page.page) == Categories().end());
        CHECK(std::ranges::find(Categories(), page.parent) != Categories().end());
        CHECK(FindSettingsPage(page.page) == &page);
        CHECK(ParentOf(page.page) == page.parent);
        CHECK_FALSE(CategoryName(page.page).empty());
        CHECK_FALSE(CategoryAbout(page.page).empty());
        CHECK_FALSE(page.about.empty());
        if (!page.shows.empty()) CHECK(FindSetting(SettingTable(), page.shows));
        // only the raw settings' are behind a warning
        CHECK(page.Warns() == (page.page == Category::kDeveloper || page.page == Category::kSdk));
        CHECK(page.Warns() == !page.warning_title.empty());
    }
    for (const Category c : Categories()) {
        CHECK_FALSE(FindSettingsPage(c));
        CHECK(ParentOf(c) == c);
    }
}

TEST_CASE("each category's sections are the redesign's, in order") {
    CHECK(Sections(Category::kGame) ==
          Names{"Game files", "Folders", "Profile", "Startup", "General", "Movies", "Party mode"});
    CHECK(Sections(Category::kGameplay) ==
          Names{"Speed and timing", "Unlocks", "Venue", "Band", "Song list and charts"});
    CHECK(Sections(Category::kDisplay) == Names{"Screen", "Smoothness"});
    CHECK(Sections(Category::kGraphics) == Names{"Renderer", "Quality", "Effects", "Performance"});
    CHECK(Sections(Category::kAudio) == Names{"Output", "Sounds", "Microphones"});
    CHECK(Sections(Category::kControllers) ==
          Names{"Instruments", "Menus", "Touch screen", "Gamepad as a guitar", "Keyboard", "MIDI"});
    CHECK(Sections(Category::kVideos) == Names{"Playback", "Visualizers", "Finding videos"});
    CHECK(Sections(Category::kLights) == Names{"Stage Kits", "RB3E events", "Wi-Fi hotspot"});
    CHECK(Sections(Category::kOnline) == Names{"Online play", "Connect by address", "GoCentral"});
    CHECK(Sections(Category::kOtherApps) ==
          Names{"Web song browser", "Discord", "Scrobbling", "Home Assistant"});
    // the rows few need, by the category each is of
    CHECK(Sections(Category::kAdvanced) == Names{"Game", "Display", "Graphics", "Audio", "Controllers",
                                                 "Music Videos", "Other Apps"});
    CHECK(Sections(Category::kVr) == Names{"VR headset"});
    CHECK(Sections(Category::kCrt) == Names{"MiSTer", "Picture"});
    CHECK(Sections(Category::kSongMix) == Names{"Instruments", "Vocals and backing"});
    CHECK(Sections(Category::kGamepadButtons) == Names{"Frets", "Strum and whammy"});
    CHECK(Sections(Category::kKeyboardKeys) == Names{"Playing", "Other buttons"});
}

TEST_CASE("an advanced row shows on Advanced under its own category's name, not in the category") {
    const Setting* autosave = FindSetting(SettingTable(), "autosave");
    REQUIRE(autosave);
    CHECK(autosave->advanced);
    CHECK(autosave->category == Category::kGame);
    CHECK(PageOf(*autosave) == Category::kAdvanced);
    CHECK(SectionOf(*autosave) == "Game");
    const Setting* lang = FindSetting(SettingTable(), "lang");
    REQUIRE(lang);
    CHECK(PageOf(*lang) == Category::kGame);
    CHECK(SectionOf(*lang) == "General");
    // the flag is the only way there: a row's own category is where it would
    // be without it
    for (const Setting& s : SettingTable()) {
        INFO(s.cvar);
        CHECK(s.category != Category::kAdvanced);
        CHECK(s.category != Category::kDeveloper);
        CHECK(s.category != Category::kSdk);
    }
}

TEST_CASE("the settings once generated into More settings have places of their own") {
    const std::map<std::string_view, std::pair<Category, std::string_view>> places = {
        {"mouse_menus", {Category::kControllers, "Menus"}},
        {"touch_controls", {Category::kControllers, "Touch screen"}},
        {"touch_layout", {Category::kControllers, "Touch screen"}},
        {"keyboard_search", {Category::kControllers, "Menus"}},
        {"menu_shortcut", {Category::kControllers, "Menus"}},
        {"midi_drums_notes", {Category::kControllers, "MIDI"}},
        {"midi_drums_pulse_ms", {Category::kControllers, "MIDI"}},
        {"liveless_port_mapping", {Category::kOnline, "Online play"}},
        {"liveless_rooms", {Category::kOnline, "Online play"}},
        {"liveless_rooms_server", {Category::kOnline, "Online play"}},
        {"http_address", {Category::kOtherApps, "Web song browser"}},
        {"http_allow_cors", {Category::kOtherApps, "Web song browser"}},
        {"http_allow_scripts", {Category::kOtherApps, "Web song browser"}},
    };
    for (const auto& [cvar, place] : places) {
        INFO(cvar);
        const Setting* s = FindSetting(SettingTable(), cvar);
        REQUIRE(s);
        CHECK(s->category == place.first);
        CHECK(s->section == place.second);
    }
}

TEST_CASE("settings sit in the categories the redesign gave them") {
    const std::map<std::string_view, Category> places = {
        {"show_launcher", Category::kGame},
        {"launcher_style", Category::kDisplay},
        {"launcher_window", Category::kGame},
        {"score_history", Category::kGame},
        {"song_speed", Category::kGameplay},
        {"forced_venue", Category::kGameplay},
        {"monitor", Category::kDisplay},
        {"frame_cap", Category::kDisplay},
        {"debug_overlay", Category::kDisplay},
        {"steam_deck_defaults", Category::kDisplay},
        {"renderer", Category::kGraphics},
        {"vsync", Category::kDisplay},
        {"midi_drums", Category::kControllers},
        {"midi_keys_base_note", Category::kControllers},
        {"midi_guitar_tuning", Category::kControllers},
        {"mouse_cursor", Category::kControllers},
        {"vr", Category::kVr},
        {"crt_output", Category::kCrt},
        {"mix_drums", Category::kSongMix},
        {"gamepad_green", Category::kGamepadButtons},
        {"keybind_a", Category::kKeyboardKeys},
        {"joypad_lag", Category::kDelays},
        {"intro_movie", Category::kGame},
        {"credits_movie", Category::kGame},
        {"discord_join", Category::kOtherApps},
        {"requests_enabled", Category::kOtherApps},
        {"music_video_fit", Category::kVideos},
        {"stagekit_usb", Category::kLights},
        {"gocentral", Category::kOnline},
        {"http_enabled", Category::kOtherApps},
        {"lastfm_enabled", Category::kOtherApps},
        {"rb3e_mode", Category::kOtherApps},
        {"ha_mqtt_host", Category::kOtherApps},
        {"discord_enabled", Category::kOtherApps},
    };
    for (const auto& [cvar, category] : places) {
        INFO(cvar);
        const Setting* s = FindSetting(SettingTable(), cvar);
        REQUIRE(s);
        CHECK(s->category == category);
    }
}

TEST_CASE("no two rows a category shows share a label, whichever renderer runs") {
    for (const char* renderer : {"native", "emulated", "both"}) {
        RealTable t(renderer);
        // what turns rows on, on
        for (const char* on : {"midi_drums", "midi_keys", "midi_guitar", "usb_mics", "http_enabled",
                               "events_enabled", "gocentral", "liveless", "liveless_rooms",
                               "lastfm_enabled", "listenbrainz_enabled", "vr", "crt_output",
                               "music_videos", "visualizers", "discord_enabled", "requests_enabled",
                               "mnk_mode", "ha_commands"}) {
            t.store.values[on] = "true";
        }
        t.store.values["ha_mqtt_host"] = "broker";
        t.store.values["frame_cap"] = "off";
        t.store.values["controller_type"] = "7";
        std::vector<Category> all(Categories().begin(), Categories().end());
        for (const SettingsPage& page : SettingsPages()) all.push_back(page.page);
        for (const Category c : all) {
            std::set<std::string> labels;
            for (const Setting& s : SettingTable()) {
                if (PageOf(s) != c || !t.model->Visible(s)) continue;
                INFO(renderer, " ", s.cvar);
                CHECK(labels.insert(t.model->Label(s)).second);
            }
        }
    }
}

TEST_CASE("with both renderers, a setting each has twice says which renderer's it is") {
    RealTable both("both");
    const Setting* native = FindSetting(SettingTable(), "native_view_msaa");
    const Setting* emulated = FindSetting(SettingTable(), "swap_post_effect");
    REQUIRE(native);
    REQUIRE(emulated);
    CHECK(native->label == emulated->label);
    CHECK(both.model->Label(*native) == std::string(native->label) + " (native)");
    CHECK(both.model->Label(*emulated) == std::string(emulated->label) + " (emulated)");
    // with one renderer, its own label alone
    RealTable alone("native");
    CHECK(alone.model->Label(*native) == native->label);
    // a row the other renderer has no twin of keeps its label under both
    const Setting* scale = FindSetting(SettingTable(), "resolution_scale");
    REQUIRE(scale);
    CHECK(both.model->Label(*scale) == scale->label);
}

TEST_CASE("the Steam Deck's row shows only on a Deck") {
    const Setting* deck = FindSetting(SettingTable(), "steam_deck_defaults");
    REQUIRE(deck);
    CHECK(deck->deck_only);
    RealTable desktop;
    CHECK_FALSE(desktop.model->Visible(*deck));
    RealTable on_deck;
    on_deck.env.steam_deck = true;
    on_deck.model.emplace(SettingTable(), on_deck.env, on_deck.store);
    CHECK(on_deck.model->Visible(*deck));
}

TEST_CASE("the GPU clock shows only on a Deck running the Linux build") {
    const Setting* clock = FindSetting(SettingTable(), "gpu_clock");
    REQUIRE(clock);
    for (const bool deck : {false, true}) {
        for (const bool windows : {false, true}) {
            RealTable t;
            t.env.steam_deck = deck;
            t.env.windows = windows;
            t.model.emplace(SettingTable(), t.env, t.store);
            CHECK(t.model->Visible(*clock) == (deck && !windows));
        }
    }
}

TEST_CASE("a row whose controlling row is hidden is hidden too") {
    // the Rooms server shows with Rooms on, and Rooms only with online play on
    RealTable t;
    t.store.values["liveless"] = "false";
    t.store.values["liveless_rooms"] = "true";
    const Setting* server = FindSetting(SettingTable(), "liveless_rooms_server");
    REQUIRE(server);
    CHECK(server->shown_when.cvar == "liveless_rooms");
    CHECK_FALSE(t.model->Visible(*server));
    t.store.values["liveless"] = "true";
    CHECK(t.model->Visible(*server));
}

TEST_CASE("in game, the folders are changed from the launcher only") {
    for (const char* cvar : {"game_data_root", "game_version", "content_folders", "user_data_root"}) {
        INFO(cvar);
        const Setting* s = FindSetting(SettingTable(), cvar);
        REQUIRE(s);
        CHECK(s->launcher_only);
        RealTable launcher;
        CHECK_FALSE(launcher.model->ReadOnly(cvar));
        RealTable in_game("native", true);
        CHECK(in_game.model->ReadOnly(cvar));
        CHECK_FALSE(in_game.model->Set(cvar, "elsewhere"));
    }
    // the videos folder is read as each song plays: it can change in game
    RealTable in_game("native", true);
    CHECK_FALSE(in_game.model->ReadOnly("music_videos_folder"));
}

TEST_CASE("a category counts its shown settings that differ from their defaults, its pages' too") {
    RealTable t;
    for (const char* cvar : {"score_history", "fast_start", "autosave", "crt_output"}) {
        t.env.cvars[cvar].type = ValueType::kBool;
        t.env.cvars[cvar].registry_default = "false";
        t.store.values[cvar] = "false";
    }
    t.model.emplace(SettingTable(), t.env, t.store);
    const int before = t.model->ChangedIn(Category::kGame);
    CHECK(t.model->Set("fast_start", "true"));
    CHECK(t.model->ChangedIn(Category::kGame) == before + 1);
    CHECK(t.model->Set("score_history", "true"));
    CHECK(t.model->ChangedIn(Category::kGame) == before + 2);
    CHECK(t.model->ChangedIn(Category::kGameplay) == 0);
    CHECK(t.model->Reset("fast_start"));
    CHECK(t.model->ChangedIn(Category::kGame) == before + 1);
    // an advanced one is Advanced's, where its row is
    const int advanced = t.model->ChangedIn(Category::kAdvanced);
    CHECK(t.model->Set("autosave", "true"));
    CHECK(t.model->ChangedIn(Category::kGame) == before + 1);
    CHECK(t.model->ChangedIn(Category::kAdvanced) == advanced + 1);
    // a page's count in its parent's too
    const int display = t.model->ChangedIn(Category::kDisplay);
    CHECK(t.model->Set("crt_output", "true"));
    CHECK(t.model->ChangedIn(Category::kCrt) == 1);
    CHECK(t.model->ChangedIn(Category::kDisplay) == display + 1);
}

TEST_CASE("a row that does nothing yet waits for what it needs") {
    const std::map<std::string_view, std::pair<std::string_view, std::string_view>> waits = {
        {"native_fsr", {"native_max_height", "720"}},
        {"native_soft_shadows", {"native_view_shadow_scale", "2"}},
        {"music_video_venue_chance", {"music_videos", "true"}},
        {"music_video_as_is", {"music_videos", "true"}},
        {"visualizer_style", {"visualizers", "true"}},
        {"discord_join", {"discord_enabled", "true"}},
    };
    for (const auto& [cvar, needs] : waits) {
        INFO(cvar);
        RealTable t;
        t.store.values["native_max_height"] = "0";
        t.store.values["native_view_shadow_scale"] = "1";
        const Setting* s = FindSetting(SettingTable(), cvar);
        REQUIRE(s);
        CHECK_FALSE(t.model->Visible(*s));
        t.store.values[std::string(needs.first)] = std::string(needs.second);
        CHECK(t.model->Visible(*s));
    }
    // quitting from Home Assistant needs its control, which needs a broker
    RealTable t;
    const Setting* quit = FindSetting(SettingTable(), "ha_commands_quit");
    REQUIRE(quit);
    t.store.values["ha_commands"] = "true";
    CHECK_FALSE(t.model->Visible(*quit));
    t.store.values["ha_mqtt_host"] = "broker";
    CHECK(t.model->Visible(*quit));
    t.store.values["ha_commands"] = "false";
    CHECK_FALSE(t.model->Visible(*quit));
    // full-rate playback shows while either videos or visualizers is on
    const Setting* full_rate = FindSetting(SettingTable(), "music_video_full_rate");
    REQUIRE(full_rate);
    t.store.values["music_videos"] = "false";
    t.store.values["visualizers"] = "false";
    CHECK_FALSE(t.model->Visible(*full_rate));
    t.store.values["visualizers"] = "true";
    CHECK(t.model->Visible(*full_rate));
    t.store.values["visualizers"] = "false";
    t.store.values["music_videos"] = "true";
    CHECK(t.model->Visible(*full_rate));
}

TEST_CASE("a row for Rock Band 1 and 2 content hides without any, unless it's changed") {
    for (const char* cvar : {"venue_era", "ingame_sounds", "credits_movie"}) {
        INFO(cvar);
        RealTable t;
        const Setting* s = FindSetting(SettingTable(), cvar);
        REQUIRE(s);
        CHECK(s->imported != Imported::kNone);
        CHECK_FALSE(t.model->Visible(*s));
        t.store.values[cvar] = "rb2";
        CHECK(t.model->Visible(*s));
    }
    // and its section's note goes with it
    RealTable t;
    CHECK_FALSE(t.model->SectionNote(Category::kAudio, "Sounds"));
    t.store.values["ingame_sounds"] = "classic";
    CHECK(t.model->SectionNote(Category::kAudio, "Sounds"));
    // Venue stays silent about missing imports unless an imported venue is picked
    CHECK_FALSE(t.model->SectionNote(Category::kGameplay, "Venue"));
    t.store.values["forced_venue"] = "arena";
    CHECK_FALSE(t.model->SectionNote(Category::kGameplay, "Venue"));
    t.store.values["forced_venue"] = "rb1";
    CHECK(t.model->SectionNote(Category::kGameplay, "Venue"));
    // the intro has choices with Deluxe without imports: its section says
    // what's missing once one of the missing ones is picked
    CHECK(t.model->Visible(*FindSetting(SettingTable(), "intro_movie")));
    CHECK_FALSE(t.model->SectionNote(Category::kGame, "Movies"));
    t.store.values["intro_movie"] = "none";
    CHECK_FALSE(t.model->SectionNote(Category::kGame, "Movies"));
    t.store.values["intro_movie"] = "rb1";
    CHECK(t.model->SectionNote(Category::kGame, "Movies"));
    // without Deluxe and without imported movies, intro_movie hides unless changed
    RealTable plain;
    plain.env.deluxe = false;
    plain.model.emplace(SettingTable(), plain.env, plain.store);
    CHECK_FALSE(plain.model->Visible(*FindSetting(SettingTable(), "intro_movie")));
    plain.store.values["intro_movie"] = "rb1";
    CHECK(plain.model->Visible(*FindSetting(SettingTable(), "intro_movie")));
}

TEST_CASE("the generated rows go into the categories, band3's internal ones into Developer settings") {
    CHECK(PlaceFor("Band3/Advanced/Native renderer")->category == Category::kDeveloper);
    CHECK(PlaceFor("Band3/Advanced/Native renderer")->section == "Native renderer");
    CHECK(PlaceFor("Band3/Controllers/MIDI drums")->category == Category::kControllers);
    CHECK(PlaceFor("Band3/Controllers/MIDI keyboard")->category == Category::kControllers);
    CHECK(PlaceFor("Band3/Controllers/MIDI guitar")->category == Category::kControllers);
    CHECK(PlaceFor("Band3/Controllers")->category == Category::kControllers);
    CHECK(PlaceFor("Band3/Videos")->category == Category::kVideos);
    CHECK(PlaceFor("Band3/Graphics")->category == Category::kGraphics);
    // the retired settings show nowhere
    CHECK_FALSE(PlaceFor("Band3/Advanced/Retired"));
}

TEST_CASE("the launcher shows the generated rows too") {
    CHECK(FeaturesFor(Where::kLauncher).generated_rows);
    CHECK(FeaturesFor(Where::kInGame).generated_rows);
}

TEST_CASE("every row the table draws says what it does in plain words") {
    for (const Setting& s : SettingTable()) {
        if (s.widget == Widget::kNone) continue;
        INFO(s.cvar);
        CHECK_FALSE(s.about.empty());
    }
}

TEST_CASE("the startup box is never a change to reset or one waiting for a restart") {
    // after a save that unticked it, show_launcher's cvar is false and its default true
    const Setting* show = FindSetting(SettingTable(), "show_launcher");
    REQUIRE(show);
    RealTable t("native", true);
    t.env.cvars["show_launcher"].type = ValueType::kBool;
    t.env.cvars["show_launcher"].registry_default = "true";
    t.env.cvars["show_launcher"].lifecycle = Lifecycle::kRequiresRestart;
    t.env.cvars["show_launcher"].started_with = "true";
    t.store.values["show_launcher"] = "false";
    t.model.emplace(SettingTable(), t.env, t.store);
    CHECK_FALSE(t.model->IsChanged("show_launcher"));
    CHECK_FALSE(t.model->WaitsForNextStart("show_launcher"));
    CHECK(t.model->ChangedIn(Category::kGame) == 0);
}
