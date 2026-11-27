// Checks the main menu button animation script generator
// (src/Game/main_hub_anim.cpp): balanced DTA syntax, every main_hub PropAnim
// covered, no position tracks (so party mode's group Z-offsets stay intact),
// and idempotency guards.

#include <doctest/doctest.h>
#include "src/Game/main_hub_anim.h"
#include <array>
#include <string>
#include <string_view>

namespace {

constexpr std::array<std::string_view, 15> kAllAnims = {
    "01_main_button_reveal.anim",
    "01_main_to_playnow.anim",
    "01_playnow_to_main.anim",
    "01_main_to_career.anim",
    "01_career_to_main.anim",
    "01_main_to_training.anim",
    "01_training_to_main.anim",
    "01_main_to_customize.anim",
    "01_customize_to_main.anim",
    "01_main_to_store.anim",
    "01_store_to_main.anim",
    "01_playnow_to_quickplay.anim",
    "01_quickplay_to_playnow.anim",
    "01_playnow_to_tour.anim",
    "01_tour_to_playnow.anim",
};

void CheckBalancedDta(std::string_view script) {
    int braces = 0;
    int parens = 0;
    for (char c : script) {
        if (c == '{') ++braces;
        else if (c == '}') --braces;
        else if (c == '(') ++parens;
        else if (c == ')') --parens;
        CHECK(braces >= 0);
        CHECK(parens >= 0);
    }
    CHECK(braces == 0);
    CHECK(parens == 0);
}

}  // namespace

TEST_CASE("ExitButtonScript covers every main hub transition and never keys position") {
    const std::string s = band3::main_hub_anim::ExitButtonScript();
    CheckBalancedDta(s);
    CHECK(s.find("{! {01_main_button_reveal.anim has_keys mb_exit.btn (alpha)}}") != std::string::npos);
    CHECK(s.find("(position)") == std::string::npos);

    for (std::string_view anim : kAllAnims) {
        CHECK(s.find(anim) != std::string::npos);
    }

    // Reveal and return-to-main anims swing in (alpha + rotation starting at -90 deg).
    CHECK(s.find("{01_main_button_reveal.anim add_keys mb_exit.btn (rotation) 4}") != std::string::npos);
    CHECK(s.find("{01_main_button_reveal.anim set_key_val mb_exit.btn (rotation) 24 (-0.7071 0 0 0.7071)}") !=
          std::string::npos);
    CHECK(s.find("{01_playnow_to_main.anim add_keys mb_exit.btn (rotation) 4}") != std::string::npos);
    CHECK(s.find("{01_store_to_main.anim set_key_val mb_exit.btn (rotation) 19 (-0.7071 0 0 0.7071)}") !=
          std::string::npos);

    // Leaving-main anims fade out over frames 0..5.
    CHECK(s.find("{01_main_to_playnow.anim set_key_val mb_exit.btn (alpha) 0 1}") != std::string::npos);
    CHECK(s.find("{01_main_to_playnow.anim set_key_val mb_exit.btn (alpha) 5 0}") != std::string::npos);
    CHECK(s.find("{01_main_to_store.anim set_key_val mb_exit.btn (alpha) 5 0}") != std::string::npos);

    // Play Now sub-transitions hold alpha at 0.
    CHECK(s.find("{01_playnow_to_quickplay.anim set_key_val mb_exit.btn (alpha) 0 0}") != std::string::npos);
}

TEST_CASE("HeadToHeadScript covers every main hub transition and never keys position") {
    const std::string s = band3::main_hub_anim::HeadToHeadScript();
    CheckBalancedDta(s);
    CHECK(s.find("{! {01_main_to_playnow.anim has_keys pn_h2h.btn (alpha)}}") != std::string::npos);
    CHECK(s.find("(position)") == std::string::npos);

    for (std::string_view anim : kAllAnims) {
        CHECK(s.find(anim) != std::string::npos);
    }

    // Enter and return-to-Play-Now anims swing in after pn_tour.btn.
    CHECK(s.find("{01_main_to_playnow.anim add_keys pn_h2h.btn (rotation) 4}") != std::string::npos);
    CHECK(s.find("{01_main_to_playnow.anim set_key_val pn_h2h.btn (rotation) 11 (-0.7071 0 0 0.7071)}") !=
          std::string::npos);
    CHECK(s.find("{01_quickplay_to_playnow.anim set_key_val pn_h2h.btn (rotation) 11 (-0.7071 0 0 0.7071)}") !=
          std::string::npos);
    CHECK(s.find("{01_tour_to_playnow.anim set_key_val pn_h2h.btn (rotation) 6 (-0.7071 0 0 0.7071)}") !=
          std::string::npos);

    // Leaving Play Now fades out over frames 0..5.
    CHECK(s.find("{01_playnow_to_main.anim set_key_val pn_h2h.btn (alpha) 0 1}") != std::string::npos);
    CHECK(s.find("{01_playnow_to_main.anim set_key_val pn_h2h.btn (alpha) 5 0}") != std::string::npos);
    CHECK(s.find("{01_playnow_to_quickplay.anim set_key_val pn_h2h.btn (alpha) 5 0}") != std::string::npos);
    CHECK(s.find("{01_playnow_to_tour.anim set_key_val pn_h2h.btn (alpha) 5 0}") != std::string::npos);

    // Top menu reveal holds alpha at 0.
    CHECK(s.find("{01_main_button_reveal.anim set_key_val pn_h2h.btn (alpha) 0 0}") != std::string::npos);
}
