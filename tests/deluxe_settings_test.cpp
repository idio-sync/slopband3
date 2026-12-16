// Checks which of Rock Band 3 Deluxe's settings entries band3 takes out, Set
// Speeds' row tests, and what's carried over into band3's settings
// (src/Game/deluxe_settings.cpp).

#include <ostream>  // doctest prints std::string_view with it
#include <doctest/doctest.h>
#include <algorithm>
#include <string>
#include <vector>
#include "src/Game/deluxe_settings.h"

using namespace band3::deluxe_settings;

namespace {

Node Cmd(std::vector<Node> nodes) { return Node::Array(std::move(nodes)); }
Node S(std::string s) { return Node::Sym(std::move(s)); }

const Hidden& Page(std::string_view page) {
    const auto hidden = HiddenEntries();
    const auto it = std::ranges::find(hidden, page, &Hidden::page);
    REQUIRE(it != hidden.end());
    return *it;
}

// {$current_list selected_data}: a variable (kOther), then the symbol
Node SelectedData() { return Cmd({Node{}, S("selected_data")}); }

}  // namespace

TEST_CASE("Venue FPS and the FPS counter come out of Graphics, nothing else") {
    // as Deluxe's dxState_Graphics view reads (r1772)
    const Node view = Node::Array({
        S("view"),
        Cmd({S("if_else"), Node{}, S("os_venue_lights_on"), S("os_venue_lights_off")}),
        Cmd({S("if_else"), Node{}, S("os_venuefps_on"), S("os_venuefps_off")}),
        Cmd({S("if_else"), Node{}, S("os_fps_counter_on"), S("os_fps_counter_off")}),
        Cmd({S("if_else"), Node{}, S("os_camera_shake_on"), S("os_camera_shake_off")}),
        S("os_postprocessing"),
    });
    CHECK(Removals(view, Page("dxState_Graphics").symbols) == std::vector<size_t>{3, 2});
}

TEST_CASE("Controller Input Offsets and the intro come out of Advanced's pages") {
    const Node advanced = Node::Array({S("view"), S("os_menu_options"), S("os_functional_options"),
                                       S("os_pedantic_settings"), S("os_controller_input_offsets"),
                                       Cmd({S("if_else"), Node{}, S("os_debug"), Node::Int(0)})});
    CHECK(Removals(advanced, Page("dxState_Advanced").symbols) == std::vector<size_t>{4});

    const Node functional = Node::Array({
        S("view"),
        Cmd({S("if_else"), Node{}, S("os_prompt_save_on"), S("os_prompt_save_off")}),
        Cmd({S("switch"), Node{}, Cmd({S("deluxe"), S("os_intro_deluxe")}),
             Cmd({S("vanilla"), S("os_intro_vanilla")}), Cmd({S("disabled"), S("os_intro_disabled")})}),
        Cmd({S("if_else"), Node{}, S("os_splash_on"), S("os_splash_off")}),
    });
    CHECK(Removals(functional, Page("dxState_FunctionalOptions").symbols) == std::vector<size_t>{2});

    // r1774 on: the intro's entries are os_current_intro_movie_*
    const Node functional_r1799 = Node::Array({
        S("view"),
        Cmd({S("if_else"), Node{}, S("os_prompt_save_on"), S("os_prompt_save_off")}),
        Cmd({S("if_else"), Node{}, S("os_save_auto_vocals_on"), S("os_save_auto_vocals_off")}),
        Cmd({S("if_else"), Node{}, S("os_additional_parts_on"), S("os_additional_parts_off")}),
        Cmd({S("switch"), Node{}, Cmd({S("deluxe"), S("os_current_intro_movie_deluxe")}),
             Cmd({S("vanilla"), S("os_current_intro_movie_vanilla")}),
             Cmd({S("disabled"), S("os_current_intro_movie_disabled")})}),
        Cmd({S("if_else"), Node{}, S("os_splash_screen_on"), S("os_splash_screen_off")}),
    });
    CHECK(Removals(functional_r1799, Page("dxState_FunctionalOptions").symbols) == std::vector<size_t>{4});
}

TEST_CASE("a page without the entries keeps everything") {
    const Node view = Node::Array({S("view"), S("os_a"), S("os_b")});
    CHECK(Removals(view, Page("dxState_Graphics").symbols).empty());
    CHECK(Removals(Node::Int(3), Page("dxState_Graphics").symbols).empty());
}

TEST_CASE("Song speed comes out of Set Speeds, and its tests for row 2 are found") {
    // dxState_SetSpeeds' view: Track speeds, Song speed, Acceleration mode
    const Node view = Node::Array({
        S("view"),
        Cmd({S("if_else"), Node{}, S("os_blnk"), S("os_track_speeds")}),
        Cmd({S("if_else"), Node{}, S("os_blnk"),
             Cmd({S("sprintf"), Cmd({S("localize"), S("os_song_speed")}), Node{}})}),
        Cmd({S("if_else"), Node{}, S("os_blnk"), S("os_acceleration_mode")}),
    });
    CHECK(Removals(view, Page(kSpeedsPage).symbols) == std::vector<size_t>{2});

    // its button handlers: Confirm's {== sel 2}, an arrow's {!= sel 2}, and a
    // test of something else's 2 that stays
    const Node direc = Cmd({S("if"), Cmd({S("&&"), Cmd({S("!="), SelectedData(), Node::Int(0)}),
                                          Cmd({S("!="), SelectedData(), Node::Int(2)})})});
    const Node button = Node::Array({
        S("button"),
        Cmd({Node::Int(1),
             Cmd({S("if_else"), Node{},
                  Cmd({S("=="), SelectedData(), Node::Int(0)}),
                  Cmd({S("if_else"), Cmd({S("=="), SelectedData(), Node::Int(2)}), S("accel"), S("edit")})})}),
        Cmd({Node::Int(2), direc}),
        Cmd({S("=="), Node{}, Node::Int(2)}),
    });
    const auto tests = SpeedRowTests(button);
    CHECK(tests == std::vector<std::vector<size_t>>{{1, 1, 3, 1, 2}, {2, 1, 1, 2, 2}});
}

TEST_CASE("what the player changed in Deluxe is carried into band3's settings") {
    const LagText lag{
        .lag_for = [](std::string_view text, uint32_t type) -> std::optional<float> {
            const std::string key = std::to_string(type) + "=";
            const size_t at = std::string(text).find(key);
            if (at == std::string::npos) return std::nullopt;
            return std::stof(std::string(text.substr(at + key.size())));
        },
        .with_lag =
            [](std::string_view text, uint32_t type, float ms) {
                std::string out(text);
                if (!out.empty()) out += ",";
                return out + std::to_string(type) + "=" + std::to_string(static_cast<int>(ms));
            },
    };
    const Band3Values defaults{.background_fps = 0, .debug_overlay = false, .intro_movie = "game"};

    SUBCASE("Deluxe as it starts: nothing") {
        const DeluxeValues deluxe{.venue_fps = 30, .fps_counter = false, .intro = "deluxe"};
        CHECK(Carry(deluxe, defaults, lag).empty());
    }
    SUBCASE("everything changed") {
        const DeluxeValues deluxe{
            .venue_fps = 60, .fps_counter = true, .intro = "vanilla", .lags = {{5, 20.0f}, {8, 30.0f}}};
        const auto changes = Carry(deluxe, defaults, lag);
        REQUIRE(changes.size() == 4);
        CHECK(changes[0].cvar == "background_fps");
        CHECK(changes[0].value == "60");
        CHECK(changes[1].cvar == "debug_overlay");
        CHECK(changes[2].cvar == "intro_movie");
        CHECK(changes[2].value == "rb3");
        CHECK(changes[3].cvar == "joypad_lag");
        CHECK(changes[3].value == "5=20,8=30");
    }
    SUBCASE("band3's own, where set, stay") {
        const Band3Values set{.background_fps = 45, .debug_overlay = true, .intro_movie = "rb2",
                              .joypad_lag = "5=12"};
        const DeluxeValues deluxe{
            .venue_fps = 60, .fps_counter = true, .intro = "disabled", .lags = {{5, 20.0f}, {8, 30.0f}}};
        const auto changes = Carry(deluxe, set, lag);
        REQUIRE(changes.size() == 1);
        CHECK(changes[0].cvar == "joypad_lag");
        CHECK(changes[0].value == "5=12,8=30");
    }
    SUBCASE("Deluxe's intro off is band3's none") {
        const DeluxeValues deluxe{.intro = "disabled"};
        const auto changes = Carry(deluxe, defaults, lag);
        REQUIRE(changes.size() == 1);
        CHECK(changes[0].value == "none");
    }
}

TEST_CASE("band3's intro is Deluxe's intro setting") {
    CHECK(IntroFor("game") == "deluxe");
    CHECK(IntroFor("rb2") == "deluxe");
    CHECK(IntroFor("random") == "deluxe");
    CHECK(IntroFor("rb3") == "vanilla");
    CHECK(IntroFor("none") == "disabled");
    const std::string script = DeluxeScript("none");
    CHECK(script.find("{set $dx_current_intro_movie disabled}") != std::string::npos);
    CHECK(script.find("{set $emulatefps 30}") != std::string::npos);
    CHECK(script.find("dx_fps_counter set_visible 0") != std::string::npos);
    // balanced, as RunScript reads one command
    CHECK(std::ranges::count(script, '{') == std::ranges::count(script, '}'));
}
