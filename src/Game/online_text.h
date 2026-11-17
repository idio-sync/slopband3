#pragma once
#include <string_view>

// Online play's text without Xbox LIVE: band3 goes online through Liveless or
// Rooms, so the overshell's Play on Xbox LIVE and the rest say "online"
// instead. The wording is mostly Harmonix's own, from the PS3 and Wii text in
// the same locale (ui/locale/eng/locale_keep.dta), which never said Xbox
// LIVE. src/Hooks/modifiers.cpp's Locale::Localize hook gives these in place
// of the game's text, in every language.
//
// Rock Band 3 Deluxe picks between three tokens for the overshell's entries
// and the matchmaking labels by $dx_connected_server (the game's own, go_ for
// GoCentral or Liveless, live_ for Xbox LIVE; _ark/ui/overshell/
// overshell_dir.dta and _ark/dx/ui/dx_ui_macros.dta, as of r1708), and
// they don't all do the same thing when picked, so band3 leaves its pick
// alone and names all three the same.
//
// Left as they are: the overshell's Invite Xbox LIVE Party (never drawn), and
// the text for what band3 has no part of: the Music Store, Xbox LIVE
// leaderboards, Rock Central's messages, gamer profile sign-in and privileges,
// and name checks for uploads.

namespace band3::online_text {

struct Replacement {
    std::string_view token;
    const char* text;
};

inline constexpr Replacement kReplacements[] = {
    // the overshell
    {"overshell_register_online", "Play Online"},
    {"go_overshell_register_online", "Play Online"},
    {"live_overshell_register_online", "Play Online"},
    {"overshell_online_options", "Online Options"},
    {"go_overshell_online_options", "Online Options"},
    {"live_overshell_online_options", "Online Options"},
    {"overshell_registering_online", "Registering Online"},

    // finding players: Quickplay's and Tour's band setup, and the main menu
    // while matchmaking
    {"band_chooser_find", "Find Online Players"},
    {"band_chooser_join", "Find Online Players"},
    {"go_band_chooser_find", "Find Online Players"},
    {"live_band_chooser_find", "Find Online Players"},
    {"main_menu_finding", "Finding online players..."},
    {"go_main_menu_finding", "Finding online players..."},
    {"live_main_menu_finding", "Finding online players..."},
    {"main_menu_waiting", "Waiting for online players..."},
    {"waiting_for_remote_players", "Waiting for online players..."},
    {"go_waiting_for_remote_players", "Waiting for online players..."},
    {"live_waiting_for_remote_players", "Waiting for online players..."},
    {"tour_choose_band_online_status_1", "Meet up with online players!"},
    {"tour_choose_band_online_status_2", "%s players online"},
    {"bandinfo_members_online", "%s / %s online"},
    {"qp_online", "Online Quickplay"},
    {"modifier_online_feature", "Online Play"},
    {"online_enabled", "Online enabled"},
    {"matchmaker_live_enabled", "ONLINE ENABLED"},
    {"how_to_chat", "Pull to chat (in online games only)"},
    {"fmp_tip",
     "Tip: If you want to play with a specific person on your friends list, press START to bring "
     "up your menu, select \"Play Online,\" then \"Online Options,\" then \"Invite Friends.\""},
    {"invite_body",
     "Press START to open the menu, choose \"Play Online,\" then \"Online Options,\" then \"Check "
     "Invites\" to connect to friends."},

    // what an online session rules out
    {"overshell_register_online_denial_auto_vocals",
     "Sorry, you can't play online while All Instruments Mode is enabled"},
    {"error_find_players_with_auto_vocals",
     "Sorry, you can't find online players while All Instruments Mode is on."},
    {"overshell_auto_vocals_confirm",
     "\"All Instruments Mode\" allows all five instrument types to be playing at once!\n\n"
     "Enabling this will turn on Karaoke (no controller) vocals, disable online play, and "
     "require you to power off the vocalist's controller. Are you sure?"},
    {"overshell_calibration_denial_remote_players",
     "Sorry, you can't calibrate while you're playing in an online session."},
    {"overshell_char_creator_denial_remote_players",
     "Sorry, you can't create a new character while you're playing in an online session."},
    {"overshell_audition_denial_remote_players",
     "Sorry, you can't audition while you're playing in an online session."},
    {"overshell_credits_denial_remote_players",
     "Sorry, you can't view the credits while playing online."},
    {"no_trainers_when_online", "You cannot access Training while connected to an online player."},
    {"cannot_launch_when_online",
     "Sorry, this feature isn't available while connected to any online players."},
    {"accomplishments_no_launch_when_online",
     "Sorry! You can't launch a specific goal while in an online session. Try kicking the online "
     "players in your session and try again."},
    {"accomplishment_no_launch_when_online",
     "You are unable to launch into this goal while connected to an online player."},
    {"delete_song_no_online", "Songs can't be deleted while in an online game."},
    {"ugc_demo_online_warning", "Demos can't be played in an online game."},
    {"error_cannot_accept_invite",
     "You cannot accept invites because a game modifier is disabling online play."},
    {"error_cheating",
     "Sorry, you have a game modifier activated that disables online play. You cannot access any "
     "online features until the game modifier is disabled."},

    // leaving
    {"overshell_confirm_disconnect", "Do you want to cancel this online session?"},
    {"overshell_confirm_remove_user",
     "Are you sure you want to stop playing online? You will lose any unsaved progress."},
    {"error_abandoned", "Your online band session has ended."},
};

// band3's text for a locale token, in place of the game's, or null
inline const char* Text(std::string_view token) {
    for (const auto& replacement : kReplacements) {
        if (replacement.token == token) return replacement.text;
    }
    return nullptr;
}

}  // namespace band3::online_text
