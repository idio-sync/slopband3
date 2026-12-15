#pragma once
#include <string_view>

// The game's text, reworded where it speaks of the Xbox 360 band3 isn't:
// online play says "online" rather than Xbox LIVE (band3 goes online through
// Liveless or Rooms), band3's profiles are "profiles" rather than gamer
// profiles, saving asks you not to close the game rather than turn off the
// console, and Rock Band 3 Deluxe's tips, platform line and settings speak of
// the PC.
// src/Hooks/modifiers.cpp's Locale::Localize hook gives these in place of the
// game's text, in every language.
//
// The wording is mostly Harmonix's own, from the PS3 and Wii text in the same
// locale (ui/locale/eng/locale_keep.dta) where it had any; the PC text there
// (HX_PC) is the Xbox 360's.
//
// Rock Band 3 Deluxe picks between three tokens for the overshell's entries
// and the matchmaking labels by $dx_connected_server (the game's own, go_ for
// GoCentral or Liveless, live_ for Xbox LIVE; _ark/ui/overshell/
// overshell_dir.dta and _ark/dx/ui/dx_ui_macros.dta, as of r1708), and
// they don't all do the same thing when picked, so band3 leaves its pick
// alone and names all three the same.
//
// Left as they are: the overshell's Invite Xbox LIVE Party (never drawn); the
// text for what band3 has no part of: the Music Store, name checks for
// uploads, parental controls; and the storage device prompts, since band3
// saves to one place that never goes away. Sign-in, leaderboard and Rock
// Central text is reworded: the overshell's sign_in dialog (ui/band_ui.dta),
// for a player going online without a profile, is reached.

namespace band3::pc_text {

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

    // going online without a profile: the overshell's sign_in dialog, whose
    // button opens band3's sign-in screen (src/Launcher/ui/profiles_screen.h);
    // the button's token is also Sign In in the overshell's own lists
    {"mm_need_a_profile_net_msg", "To play online, sign into a profile."},
    {"overshell_sign_in", "Choose Profile"},
    {"tour_choose_band_online_no_connection", "Sign into a profile to play online."},
    {"tour_choose_band_online_no_privileges", "Sign into a profile to play online."},
    {"finding_presence_no_multiplayer_privilege", "You must be signed into a profile and online to do this."},

    // losing the connection, and what needs one
    {"error_lost_connection",
     "You have lost your online connection. Online features won't be available until you reconnect."},
    {"error_ethernet_unplugged",
     "You have lost your online connection.  Make sure your network cable is connected.  Online features "
     "won't be available until you reconnect."},
    {"band_info_stats_online_only", "Band Statistics are only available while you're online."},
    {"lb_error_live", "You need to be online to access the leaderboards."},
    {"leaderboards_not_available_connection", "You will only be able to see local leaderboards while offline."},
    {"community_no_server_warning",
     "Couldn't connect to the Rock Central game servers.  You won't be able to access the online "
     "leaderboards.  Continue anyway?"},
    {"message_motd_noconnection", "Go online to get more information about Rock Band 3!"},
    {"message_motd_signin", "Please sign into a profile to get more information about Rock Band 3!"},
    {"motd_not_signed_in",
     "You must be online and signed into a profile to connect to the Rock Central game servers."},
    {"net_setlists_connect",
     "You must be signed into a profile and connected to the Rock Central game servers to get additional "
     "setlists."},

    // leaving
    {"overshell_confirm_disconnect", "Do you want to cancel this online session?"},
    {"overshell_confirm_remove_user",
     "Are you sure you want to stop playing online? You will lose any unsaved progress."},
    {"error_abandoned", "Your online band session has ended."},

    // profiles: band3's stand in for the Xbox 360's gamer profiles
    {"perf_name", "Profile"},
    {"mc_profile_title", "Profile:"},
    {"need_profile", "You must sign into a profile to do this."},
    {"band_chooser_non_active_select",
     "To view this profile's bands, please press a button on the controller they are currently "
     "signed into."},
    {"band_chooser_not_signed_in_desc", "(You must be signed into a profile to view its bands)"},
    {"campaign_need_signed_in_user",
     "Please sign into a profile to track your progress in the Career."},
    {"error_career_nobody_signedin", "Please sign into a profile to access Career."},
    {"tour_need_signed_in_user", "You must be signed into a profile to start a Road Challenge."},
    {"tour_create_band_choose_owner", "Which profile should be the keeper of the band's records?"},
    {"manage_band_no_profile", "Please sign into a profile to manage your band."},
    {"create_character_must_signin", "You must sign into a profile to create a character."},
    {"customize_must_signin", "You must sign into a profile to customize a character."},
    {"charcreator_full_profile_fmt",
     "Your profile already owns the maximum of %d characters. If you want this profile to own a "
     "new character, you'll have to first delete an old one."},
    {"charcreator_no_owner",
     "There are no profiles available who could own a new character.  Either no profiles are "
     "signed in, none are active, or none have any room in their save file for any more "
     "characters."},
    {"trainer_must_signin", "You must sign into a profile to use the Trainers."},
    {"no_details_stars", "Sign in to a profile to view performance data."},
    {"main_leaderboard_need_to_signin",
     "Unless you sign in to a profile you can only see local leaderboards.\n"},
    {"linking_code_signin_error", "Sign into a profile to get an account-linking code."},
    {"overshell_confirm_swap_profile",
     "Choosing this profile will drop its controller's current progress from the session. Are "
     "you sure?"},
    {"mm_need_a_profile_band_guest_msg",
     "You are currently signed into a Guest profile.  In order to join this session, the profile "
     "of whom you are a Guest must join first."},
    {"mc_manual_load_not_signed_in",
     "Sorry, but in order to save or load, you must be signed into a non-Guest profile."},
    {"mc_auto_load_newer_version_fmt",
     "Loading saved game failed for profile %s on controller %d because the save file was created "
     "with a newer version of the game.  Would you like to destroy this file and replace it with "
     "a new, empty one?"},
    {"mc_auto_load_obsolete_version_fmt",
     "Loading saved game failed for profile %s on controller %d because the save file version is "
     "obsolete. Would you like to destroy this file and replace it with a new, empty one?"},
    {"error_local_user_signed_out",
     "An important profile has signed out! Sorry, but you can't continue without that profile in "
     "this mode."},
    {"error_band_owner_signed_out", "The Record Label owner has signed out or switched profiles!\n"},
    {"error_profile_owner_signed_out",
     "A player with shared characters has signed out or switched profiles!\n\nPlease reform your "
     "group to continue."},
    {"error_tourprogress_owner_signed_out",
     "The signed-in profile for this Road Challenge has changed. Please sign back in to the "
     "profile which owns the data to continue."},

    // saving: closing the game is the PC's turning off the console
    {"autosave_warning_msg",
     "This game uses an autosave system. Whenever you see this symbol, the game is saving. Please "
     "do not close the game while this symbol is on the screen."},
    {"global_options_saving_long",
     "Saving Rock Band 3 audio/video settings.  Please don't close the game."},
    {"song_info_cache_saving_long", "Saving Rock Band 3 Song Cache.  Please don't close the game."},
    {"mc_save_long", "Saving content.  Please don't close the game."},

    // the PC's microphones
    {"mics_changed_desc",
     "A microphone has been disconnected! Please test to check that your microphone works before "
     "continuing."},

    // Rock Band 3 Deluxe's own text, as of r1772 (_ark/dx/locale/dx_locale_updates.dta,
    // dx_locale_tips.dta). Deluxe takes band3 for an Xbox 360 with RB3E (RB3E without
    // RB3E_EMULATOR; _ark/dx/ui/dx_ui_init.dta), so its platform line says so and Play a Show
    // warns the console may freeze.
    {"dx_loading_tip_27",
     "Got a soundbar? Try disabling \"Dolby Digital\" on it to eliminate audio lag."},
    {"platform_xbox_rb3e", "Platform: PC (band3)"},
    {"platform_xbox", "Platform: PC (band3)"},  // rb3e_mode off
    // Deluxe's own text for an emulator
    {"play_a_show_loading_hw", "Loading... This will take some time."},
    // band3's web song browser (http_enabled) is RB3E's song selection page
    {"os_party_ip_on_desc", "Shows this PC's IP in song select for RB3E HTML song selection"},
    {"os_party_ip_off_desc", "Shows this PC's IP in song select for RB3E HTML song selection"},
    {"os_songdelay_on_desc",
     "Adds an extra 2 seconds of loading time before the song starts, fixes a major bug on RPCS3 "
     "but this may not be necessary on PC"},
    {"os_songdelay_off_desc",
     "Adds an extra 2 seconds of loading time before the song starts, fixes a major bug on RPCS3 "
     "but this may not be necessary on PC"},
    // what was too much for the console's GPU can be for a PC's. Rotate Venues and Random
    // Backup Band keep "not recommended on console": band3 has the console's memory, which
    // may be why.
    {"os_venuefps_on_desc", "Increases the venue FPS to 60 (can be slow on less powerful PCs)"},
    {"60fps_warning", "WARNING 60FPS venues can be slow on less powerful PCs!"},
    {"highlod_warning", "WARNING High Detail Level can be slow on less powerful PCs!"},
    {"search_cache_generate_desc",
     "Your search cache is missing or outdated. Would you like to (re)generate it? This may take a "
     "while."},
};

// band3's text for a locale token, in place of the game's, or null
inline const char* Text(std::string_view token) {
    for (const auto& replacement : kReplacements) {
        if (replacement.token == token) return replacement.text;
    }
    return nullptr;
}

}  // namespace band3::pc_text
