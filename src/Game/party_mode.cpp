#include "party_mode.h"
#include <algorithm>

namespace band3::party {

namespace {

constexpr Item kItems[] = {
    {"career", "Career", "Main menu",
     "Career's button on the main menu, and with it Tour, Road Challenges and Goals.", true},
    {"training", "Training", "Main menu",
     "Training's button on the main menu: the trainers, practice, Pro song lessons and drum "
     "freestyle.",
     true},
    {"play_a_show", "Play a Show", "Main menu",
     "Rock Band 3 Deluxe's Play a Show, the main menu's bottom button there.", true, true},
    {"music_store", "Music Store", "Main menu",
     "The Music Store, the main menu's bottom button on the game as it shipped. band3 has no "
     "store behind it.",
     true},
    {"options", "Options", "Overshell",
     "The game's Options in each player's Start menu, on the menus and in a song's pause: "
     "audio and video settings, calibration, modifiers, credits, and Rock Band 3 Deluxe's "
     "settings. Rock Band 3 has no Options button on its main menu.",
     true},
    {"quit", "Quit", "Main menu", "The main menu's Quit button, which closes the game.", true},
    {"head_to_head", "Head to Head", "Play Now",
     "band3's Head to Head entry in Play Now's choices, while the Head to Head setting is on."},
    {"pc_menu", "PC Menu", "Overshell",
     "band3's PC Menu in each player's Start menu, and the controller chord (both stick clicks) "
     "that opens the pause menu or the Instrument Lab. Escape on the keyboard still opens the "
     "pause menu.",
     true},
    {"lan_play", "LAN Play", "Overshell", "band3's LAN Play in each player's Start menu.", true},
    {"power_off", "Turn Off Controller", "Overshell",
     "band3's Turn Off Controller in each player's Start menu, for Xbox 360 wireless "
     "controllers."},
    {"quit_song", "Quit song", "Song pause",
     "Quit in a song's pause menu, which ends the song (or setlist) and goes back to the menus, "
     "and End Game, which holds Skip Song and Quit where songs can be skipped."},
    {"restart_song", "Restart song", "Song pause", "Restart in a song's pause menu."},
    {"deluxe_settings", "Deluxe Settings", "Overshell",
     "Rock Band 3 Deluxe's own settings, in the game's Options (Start menu). Options hides them "
     "too.",
     false, true},
};

constexpr std::string_view kPlayNow = "mb_playnow.btn";
constexpr std::string_view kMusicStore = "mb_musicstore.btn";

std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

size_t ItemOrder(std::string_view id) {
    for (size_t i = 0; i < std::size(kItems); i++) {
        if (kItems[i].id == id) return i;
    }
    return std::size(kItems);
}

}  // namespace

std::span<const Item> Items() { return kItems; }

const Item* FindItem(std::string_view id) {
    for (const Item& item : kItems) {
        if (item.id == id) return &item;
    }
    return nullptr;
}

std::string DefaultList() {
    std::string out;
    for (const Item& item : kItems) {
        if (!item.by_default) continue;
        if (!out.empty()) out += ';';
        out += item.id;
    }
    return out;
}

std::vector<std::string> SplitList(std::string_view list) {
    std::vector<std::string> out;
    while (true) {
        const size_t end = list.find(';');
        const std::string_view id = Trim(list.substr(0, end));
        if (!id.empty() && std::ranges::find(out, id) == out.end()) out.emplace_back(id);
        if (end == std::string_view::npos) break;
        list.remove_prefix(end + 1);
    }
    return out;
}

std::string JoinList(std::vector<std::string> ids) {
    // the known ones in the page's order; the others after them, as they were
    std::ranges::stable_sort(ids, {}, [](const std::string& id) { return ItemOrder(id); });
    std::string out;
    std::vector<std::string> seen;
    for (const std::string& id : ids) {
        if (id.empty() || std::ranges::find(seen, id) != seen.end()) continue;
        seen.push_back(id);
        if (!out.empty()) out += ';';
        out += id;
    }
    return out;
}

bool InList(std::string_view list, std::string_view id) {
    const std::vector<std::string> ids = SplitList(list);
    return std::ranges::find(ids, id) != ids.end();
}

std::string ToggleItem(std::string_view list, std::string_view id) {
    std::vector<std::string> ids = SplitList(list);
    const auto found = std::ranges::find(ids, id);
    if (found != ids.end()) {
        ids.erase(found);
    } else if (!Trim(id).empty()) {
        ids.emplace_back(Trim(id));
    }
    return JoinList(std::move(ids));
}

Hidden::Hidden(bool party_mode, std::string_view list) {
    if (party_mode) ids_ = SplitList(list);
}

bool Hidden::operator()(std::string_view id) const {
    return !id.empty() && std::ranges::find(ids_, id) != ids_.end();
}

std::string_view MainButtonItem(std::string_view button, bool deluxe) {
    if (button == "mb_career.btn") return "career";
    if (button == "mb_trainers.btn") return "training";
    if (button == kMusicStore) return deluxe ? "play_a_show" : "music_store";
    if (button == "mb_exit.btn") return "quit";
    return {};
}

std::vector<std::string_view> HiddenMainButtons(const Hidden& hidden, bool deluxe) {
    std::vector<std::string_view> out;
    for (const std::string_view button : kMainButtons) {
        if (hidden(MainButtonItem(button, deluxe))) out.push_back(button);
    }
    return out;
}

std::optional<std::string_view> FocusAway(std::string_view focused,
                                          std::span<const std::string_view> hidden_buttons) {
    if (std::ranges::find(hidden_buttons, focused) == hidden_buttons.end()) return std::nullopt;
    const auto at = std::ranges::find(kMainButtons, focused);
    if (at == std::end(kMainButtons)) return std::nullopt;
    const auto shown = [&](std::string_view b) {
        return std::ranges::find(hidden_buttons, b) == hidden_buttons.end();
    };
    for (auto it = at + 1; it != std::end(kMainButtons); ++it) {
        if (shown(*it)) return *it;
    }
    for (auto it = at; it != std::begin(kMainButtons);) {
        --it;
        if (shown(*it)) return *it;
    }
    return kPlayNow;
}

std::vector<std::string_view> NavOrder(std::span<const std::string_view> hidden_buttons) {
    std::vector<std::string_view> out;
    for (const std::string_view button : kMainButtons) {
        if (button == kPlayNow || std::ranges::find(hidden_buttons, button) == hidden_buttons.end()) {
            out.push_back(button);
        }
    }
    return out;
}

std::string MainMenuScript(std::span<const std::string_view> hidden_buttons) {
    std::string out = "{do";
    for (const std::string_view button : kMainButtons) {
        // the buttons an item names, whichever game
        if (MainButtonItem(button, false).empty() && MainButtonItem(button, true).empty()) continue;
        const std::string b(button);
        const std::string var = "$band3_party_" + std::string(button.substr(0, button.find('.')));
        const bool quit = button == "mb_exit.btn";
        if (const auto focus = FocusAway(button, hidden_buttons)) {
            out += " {if {exists " + b + "} {if {== {$this focus_name} " + b + "} {$this set_focus " +
                   std::string(*focus) + "}} {$this disable " + b + "} {" + b + " set_showing 0}";
            if (quit) out += " {if {exists mb_exit.grp} {mb_exit.grp set_showing 0}}";
            out += " {set " + var + " 1}}";
        } else {
            out += " {if {&& " + var + " {== {$this get_state} 1}} {set " + var + " 0} {if {exists " + b +
                   "} {$this enable " + b + "} {" + b + " set_showing 1}}";
            if (quit) out += " {if {exists mb_exit.grp} {mb_exit.grp set_showing 1}}";
            out += "}";
        }
    }
    // close the gaps: each shown button's group rises a row for each hidden
    // button above it, from the group's height as first seen (Play Now, the
    // top one, never moves). The group, not the button: the menu's transition
    // animations key the buttons' own positions, and put them back on every
    // change of menu level.
    int above = 0;
    for (const std::string_view button : kMainButtons) {
        const bool hidden = std::ranges::find(hidden_buttons, button) != hidden_buttons.end();
        if (button != kPlayNow) {
            const std::string name(button.substr(0, button.find('.')));
            const std::string g = name + ".grp";
            const std::string z = "$band3_party_z_" + name;
            const std::string seen = "$band3_party_zseen_" + name;
            out += " {if {exists " + g + "} {if {! " + seen + "} {set " + z + " {" + g +
                   " get_local_pos_index 2}} {set " + seen + " 1}}";
            if (!hidden) {
                out += " {" + g + " set_local_pos_index 2 {+ " + z + " " + std::to_string(above * kMainRowHeight) +
                       "}}";
            }
            out += "}";
        }
        if (hidden) above++;
    }
    return out + "}";
}

std::string_view EntryItem(std::string_view list, std::string_view entry) {
    if (list == "options.lst") {
        if (entry == "overshell_game_options") return "options";
        if (entry == kPcMenuEntry) return "pc_menu";
        if (entry == kLanPlayEntry) return "lan_play";
        if (entry == kPowerOffEntry) return "power_off";
        if (entry == "overshell_restart") return "restart_song";
        // the song's quit tokens (config/modes.dta's pause_menu_quit_token:
        // overshell_quit, overshell_quit_campaign, _tour, _freestyle), the
        // trainers' (pause_quit, as the main menu's set_return_info names it),
        // and End Game, the one that holds Quit where songs can be skipped
        if (entry.starts_with("overshell_quit") || entry == "pause_quit" || entry == "overshell_end_game") {
            return "quit_song";
        }
        return {};
    }
    if (list == "game_options.lst") {
        if (entry == "overshell_rb3esettings") return "deluxe_settings";
        return {};
    }
    return {};
}

std::vector<size_t> EntriesToRemove(std::string_view list, std::span<const std::string_view> entries,
                                    const Hidden& hidden) {
    std::vector<size_t> out;
    if (!hidden.Any()) return out;
    for (size_t i = entries.size(); i-- > 0;) {
        if (hidden(EntryItem(list, entries[i]))) out.push_back(i);
    }
    return out;
}

bool ChordAllowed(const Hidden& hidden) { return !hidden("pc_menu"); }

}  // namespace band3::party
