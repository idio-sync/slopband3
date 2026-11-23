// Checks party mode's pure part (src/Game/party_mode.cpp): the hide list,
// what's hidden with it on and off, the main menu's buttons and the order
// up and down take past them, where the focus goes, the overshell entries it
// takes out, and the gamepad chord.

#include <doctest/doctest.h>
#include <algorithm>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>
#include "src/Game/party_mode.h"

using namespace band3::party;

namespace {

using Names = std::vector<std::string_view>;

// the entries, without the ones at the indices, as the hook removes them
Names Without(Names entries, const std::vector<size_t>& indices) {
    for (const size_t i : indices) entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i));
    return entries;
}

}  // namespace

TEST_CASE("The default list is the by-default items") {
    CHECK(DefaultList() == kDefaultList);
    CHECK(DefaultList() == "career;training;play_a_show;music_store;options;quit;pc_menu;lan_play");
    for (const std::string& id : SplitList(kDefaultList)) CHECK(FindItem(id) != nullptr);
    // the Deluxe-only side door found while checking names is off by default
    REQUIRE(FindItem("deluxe_settings"));
    CHECK(FindItem("deluxe_settings")->deluxe_only);
    CHECK_FALSE(FindItem("deluxe_settings")->by_default);
    CHECK_FALSE(InList(kDefaultList, "head_to_head"));
    CHECK_FALSE(InList(kDefaultList, "quit_song"));
}

TEST_CASE("Every item has its id once, a label and a place the page knows") {
    std::vector<std::string_view> ids;
    for (const Item& item : Items()) {
        CHECK_FALSE(item.label.empty());
        CHECK_FALSE(item.about.empty());
        CHECK((item.where == "Main menu" || item.where == "Play Now" || item.where == "Overshell" ||
               item.where == "Song pause"));
        CHECK(std::find(ids.begin(), ids.end(), item.id) == ids.end());
        ids.push_back(item.id);
    }
}

TEST_CASE("The list is split and joined as hidden_characters' is") {
    CHECK(SplitList("") == std::vector<std::string>{});
    CHECK(SplitList(" career ; ;quit;career") == std::vector<std::string>{"career", "quit"});
    // joined in the page's order, unknown ids kept after the known ones
    CHECK(JoinList({"quit", "someday", "career"}) == "career;quit;someday");
    CHECK(JoinList({}) == "");
    CHECK(ToggleItem("career;quit", "quit") == "career");
    CHECK(ToggleItem("quit", "career") == "career;quit");
    CHECK(ToggleItem("", "pc_menu") == "pc_menu");
    CHECK(InList("career; quit", "quit"));
    CHECK_FALSE(InList("career;quit", "qui"));
}

TEST_CASE("Nothing is hidden with party mode off, whatever the list") {
    const Hidden off(false, kDefaultList);
    CHECK_FALSE(off.Any());
    CHECK_FALSE(off("career"));
    CHECK(HiddenMainButtons(off, false).empty());
    CHECK(HiddenMainButtons(off, true).empty());
    CHECK(ChordAllowed(off));
    const Names entries = {"overshell_return", "overshell_game_options", "overshell_band3_pc_menu",
                           "overshell_leave"};
    CHECK(EntriesToRemove("options.lst", entries, off).empty());

    const Hidden on(true, kDefaultList);
    CHECK(on("career"));
    CHECK_FALSE(on("head_to_head"));
    CHECK_FALSE(on(""));
    CHECK_FALSE(ChordAllowed(on));
    CHECK(ChordAllowed(Hidden(true, "career;quit")));
}

TEST_CASE("The main menu's bottom button is the store or Play a Show, by game") {
    CHECK(MainButtonItem("mb_musicstore.btn", false) == "music_store");
    CHECK(MainButtonItem("mb_musicstore.btn", true) == "play_a_show");
    CHECK(MainButtonItem("mb_career.btn", true) == "career");
    CHECK(MainButtonItem("mb_trainers.btn", false) == "training");
    CHECK(MainButtonItem("mb_exit.btn", false) == "quit");
    // never hidden: what a guest needs, and Customize
    CHECK(MainButtonItem("mb_playnow.btn", false).empty());
    CHECK(MainButtonItem("mb_shop.btn", true).empty());

    const Hidden store_only(true, "music_store");
    CHECK(HiddenMainButtons(store_only, false) == Names{"mb_musicstore.btn"});
    // on Deluxe the button is Play a Show, which this list doesn't hide
    CHECK(HiddenMainButtons(store_only, true).empty());
    CHECK(HiddenMainButtons(Hidden(true, "play_a_show"), true) == Names{"mb_musicstore.btn"});
    CHECK(HiddenMainButtons(Hidden(true, kDefaultList), false) ==
          Names{"mb_career.btn", "mb_trainers.btn", "mb_musicstore.btn", "mb_exit.btn"});
}

TEST_CASE("Up and down skip hidden buttons, and the focus never stays on one") {
    const Names hidden = {"mb_career.btn", "mb_trainers.btn", "mb_musicstore.btn", "mb_exit.btn"};
    CHECK(NavOrder(hidden) == Names{"mb_playnow.btn", "mb_shop.btn"});
    CHECK(NavOrder({}) == Names{std::begin(kMainButtons), std::end(kMainButtons)});
    CHECK(NavOrder(Names{"mb_career.btn"}) ==
          Names{"mb_playnow.btn", "mb_trainers.btn", "mb_shop.btn", "mb_musicstore.btn", "mb_exit.btn"});

    // down to the next shown one, else up
    CHECK(FocusAway("mb_career.btn", hidden) == "mb_shop.btn");
    CHECK(FocusAway("mb_trainers.btn", hidden) == "mb_shop.btn");
    CHECK(FocusAway("mb_musicstore.btn", hidden) == "mb_shop.btn");
    CHECK(FocusAway("mb_exit.btn", hidden) == "mb_shop.btn");
    CHECK(FocusAway("mb_exit.btn", Names{"mb_exit.btn"}) == "mb_musicstore.btn");
    // a shown button keeps it
    CHECK_FALSE(FocusAway("mb_shop.btn", hidden).has_value());
    CHECK_FALSE(FocusAway("mb_playnow.btn", hidden).has_value());
    CHECK_FALSE(FocusAway("pn_quickplay.btn", hidden).has_value());
    // wherever the focus goes, it's shown
    for (const std::string_view b : hidden) {
        const auto to = FocusAway(b, hidden);
        REQUIRE(to.has_value());
        CHECK(std::find(hidden.begin(), hidden.end(), *to) == hidden.end());
    }
}

TEST_CASE("The main menu's script hides, and shows again only what it hid") {
    const Names hidden = {"mb_career.btn", "mb_exit.btn"};
    const std::string script = MainMenuScript(hidden);
    CHECK(script.starts_with("{do"));
    CHECK(script.find("{$this disable mb_career.btn} {mb_career.btn set_showing 0}") != std::string::npos);
    CHECK(script.find("{if {== {$this focus_name} mb_career.btn} {$this set_focus mb_trainers.btn}}") !=
          std::string::npos);
    CHECK(script.find("{mb_exit.grp set_showing 0}") != std::string::npos);
    CHECK(script.find("{set $band3_party_mb_career 1}") != std::string::npos);
    // the others come back if party mode hid them, on the top menu
    CHECK(script.find("{if {&& $band3_party_mb_trainers {== {$this get_state} 1}} {set $band3_party_mb_trainers "
                      "0} {if {exists mb_trainers.btn} {$this enable mb_trainers.btn} {mb_trainers.btn "
                      "set_showing 1}}}") != std::string::npos);
    // Play Now is never touched; Customize is never hidden or disabled
    CHECK(script.find("mb_playnow.btn") == std::string::npos);
    CHECK(script.find("disable mb_shop.btn") == std::string::npos);
    CHECK(script.find("mb_shop.btn set_showing") == std::string::npos);
    // the gaps close: a shown button's group rises a row per hidden button
    // above it, from its first-seen z; a hidden one only has its z remembered
    CHECK(script.find("{set $band3_party_z_mb_shop {mb_shop.grp get_local_pos_index 2}}") != std::string::npos);
    CHECK(script.find("{mb_trainers.grp set_local_pos_index 2 {+ $band3_party_z_mb_trainers 29}}") !=
          std::string::npos);
    CHECK(script.find("{mb_shop.grp set_local_pos_index 2 {+ $band3_party_z_mb_shop 29}}") != std::string::npos);
    CHECK(script.find("{mb_musicstore.grp set_local_pos_index 2 {+ $band3_party_z_mb_musicstore 29}}") !=
          std::string::npos);
    CHECK(script.find("mb_career.grp set_local_pos_index") == std::string::npos);
    CHECK(script.find("mb_exit.grp set_local_pos_index") == std::string::npos);
    // the buttons themselves never move (their animations would put them back)
    CHECK(script.find(".btn set_local_pos_index") == std::string::npos);
    CHECK(script.find("mb_playnow.grp") == std::string::npos);
    // nothing hidden: every button goes back to where it was
    const std::string none = MainMenuScript({});
    CHECK(none.find("{mb_exit.grp set_local_pos_index 2 {+ $band3_party_z_mb_exit 0}}") != std::string::npos);
    // the default list leaves Customize a row under Play Now
    const Names defaults = {"mb_career.btn", "mb_trainers.btn", "mb_musicstore.btn", "mb_exit.btn"};
    CHECK(MainMenuScript(defaults).find("{mb_shop.grp set_local_pos_index 2 {+ $band3_party_z_mb_shop 58}}") !=
          std::string::npos);
    // braces balance
    int depth = 0;
    for (const char c : script) {
        depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        CHECK(depth >= 0);
    }
    CHECK(depth == 0);
}

TEST_CASE("The overshell's entries come out of the lists they're in") {
    const Hidden all(true, "options;pc_menu;lan_play;power_off;quit_song;restart_song;deluxe_settings");
    // a menu's options, with band3's entries in
    const Names menu = {"overshell_return",       "overshell_register_online", "overshell_band3_lan_play",
                        "overshell_change_character", "overshell_game_options",   "overshell_band3_pc_menu",
                        "overshell_leave",        "band3_power_off_controller"};
    CHECK(Without(menu, EntriesToRemove("options.lst", menu, all)) ==
          Names{"overshell_return", "overshell_register_online", "overshell_change_character", "overshell_leave"});
    // last first, so each removal leaves the next index right
    const std::vector<size_t> indices = EntriesToRemove("options.lst", menu, all);
    CHECK(std::is_sorted(indices.rbegin(), indices.rend()));

    // a song's pause: Quit (each mode's token) and Restart; Leave stays
    for (const std::string_view quit :
         {"overshell_quit", "overshell_quit_campaign", "overshell_quit_tour", "overshell_quit_freestyle"}) {
        const Names pause = {"overshell_return", "overshell_restart", "overshell_game_options", quit, "overshell_leave"};
        CHECK(Without(pause, EntriesToRemove("options.lst", pause, all)) ==
              Names{"overshell_return", "overshell_leave"});
    }
    const Names skip = {"overshell_return", "overshell_end_game", "overshell_leave"};
    CHECK(Without(skip, EntriesToRemove("options.lst", skip, Hidden(true, "quit_song"))) ==
          Names{"overshell_return", "overshell_leave"});
    // only what the list names
    const Names pause = {"overshell_return", "overshell_restart", "overshell_quit", "overshell_leave"};
    CHECK(Without(pause, EntriesToRemove("options.lst", pause, Hidden(true, "restart_song"))) ==
          Names{"overshell_return", "overshell_quit", "overshell_leave"});

    // Deluxe's settings, in the Options it opens
    const Names game_options = {"mod_auto_vocals", "overshell_av_settings", "overshell_extras", "overshell_modifiers",
                                "overshell_rb3esettings"};
    CHECK(Without(game_options, EntriesToRemove("game_options.lst", game_options, all)) ==
          Names{"mod_auto_vocals", "overshell_av_settings", "overshell_extras", "overshell_modifiers"});
    // the same names in another list are left alone
    CHECK(EntriesToRemove("options_av_settings.lst", Names{"overshell_calibration"}, all).empty());
    CHECK(EntriesToRemove("game_options.lst", Names{"overshell_game_options"}, all).empty());
    CHECK(EntriesToRemove("cancel_song.lst", Names{"overshell_leave"}, all).empty());
}
