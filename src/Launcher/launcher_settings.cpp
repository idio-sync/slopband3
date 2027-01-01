#include "launcher_settings.h"
#include "src/Content/content_import.h"
#include "src/Content/profiles.h"
#include "src/from_chars.h"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include "src/Hooks/frame_pacing.h"
#include "src/Input/joypad_lag_status.h"
#include "src/Net/online.h"
#include "src/Render/renderer_mode.h"
#include "src/paths.h"

namespace band3::launcher {

namespace {

// the "Open the launcher at startup" row (ShowAtStartup)
constexpr std::string_view kShowLauncher = "show_launcher";

// Choices

constexpr Choice kLanguages[] = {
    {"", "Default"},  {"eng", "English"}, {"esl", "Spanish"},
    {"fre", "French"}, {"ita", "Italian"}, {"deu", "German"},
};

// the disable_ settings, read the other way round: On is "false"
constexpr Choice kOnWhenFalse[] = {{"false", "On"}, {"true", "Off"}};

// music_video_venue_chance's
constexpr Choice kVideoVenueChances[] = {
    {"0", "Never"},
    {"25", "25%"},
    {"50", "50%"},
    {"75", "75%"},
    {"100", "Always"},
};

// music_video_max_height's
constexpr Choice kVideoHeights[] = {
    {"480", "480p"}, {"720", "720p"}, {"1080", "1080p"}, {"1440", "1440p"}, {"2160", "4K"},
};

// visualizer_style's and visualizer_intensity's
constexpr Choice kVisualizerStyles[] = {
    {"auto", "Auto (by song)"},
    {"album_art", "Album art"},
    {"band", "Player lights"},
    {"warp", "Warp"},
    {"lyrics", "Lyrics"},
    {"led_wall", "LED wall"},
    {"spectrum", "Spectrum bars"},
    {"milkdrop", "MilkDrop presets"},
};

constexpr Choice kVisualizerIntensities[] = {
    {"calm", "Calm"},
    {"normal", "Normal"},
    {"wild", "Wild"},
};

constexpr Choice kVideoFits[] = {
    {"fit", "Letterbox"},
    {"fill", "Crop to fill"},
    {"stretch", "Stretch"},
};

constexpr Choice kVenues[] = {
    {"false", "Default"},
    {"arena", "Arena"},
    {"big_club", "Big club"},
    {"small_club", "Small club"},
    {"festival", "Festival"},
    {"video", "Video venue"},
    {"visualizer", "Visualizer venue"},
    {.value = "theater", .label = "Theater (imported)", .imported = Imported::kVenues},
    {.value = "rb1", .label = "Rock Band 1 (imported)", .imported = Imported::kVenues},
    {.value = "rb2", .label = "Rock Band 2 (imported)", .imported = Imported::kVenues},
    {"none", "None (black)"},
};

constexpr Choice kIngameSounds[] = {
    {"rb3", "Rock Band 3"},
    {"classic", "Classic (Rock Band 1 and 2)"},
};

constexpr Choice kOldGameMovies[] = {
    {"game", "Default"},
    {"rb2", "Rock Band 2"},
    {"rb1", "Rock Band 1"},
    {"random", "Random"},
};
// intro_movie's: the end credits' and Rock Band 3 Deluxe's own intro choices
// (src/Game/deluxe_settings.h's IntroFor)
constexpr Choice kIntroMovies[] = {
    {"game", "Default"},
    {"rb3", "Rock Band 3"},
    {.value = "rb2", .label = "Rock Band 2", .imported = Imported::kMovies},
    {.value = "rb1", .label = "Rock Band 1", .imported = Imported::kMovies},
    {"random", "Random"},
    {"none", "None"},
};

constexpr Choice kVenueEras[] = {
    {"mixed", "All three games"},
    {"rb3", "Rock Band 3"},
    {"rb2", "Rock Band 2"},
    {"rb1", "Rock Band 1"},
};

// where the monitors can't be listed (off Windows); named from the list otherwise
constexpr Choice kMonitors[] = {
    {"0", "Default"},   {"1", "Primary"},   {"2", "Monitor 2"},
    {"3", "Monitor 3"}, {"4", "Monitor 4"},
};

constexpr Choice kResolutions[] = {
    {"", "Default"},
    {"720p", "1280 x 720"},
    {"1080p", "1920 x 1080"},
    {"1440p", "2560 x 1440"},
    {"4k", "3840 x 2160"},
    // 4:3, as on a CRT or an old TV
    {"960x720", "960 x 720 (4:3)"},
    {"1440x1080", "1440 x 1080 (4:3)"},
    {"1920x1440", "1920 x 1440 (4:3)"},
};

// events_enabled: off still sends them for the wireless kits (events::Enabled)
constexpr Choice kSendEvents[] = {{"false", "Auto"}, {"true", "On"}};
constexpr Choice kAspect[] = {{"true", "Keep 16:9"}, {"false", "Stretch"}};
// native_fill_window and present_letterbox (kComboPair)
constexpr Choice kPictureShapes[] = {
    {"true|*", "Fill"}, {"false|true", "Keep 16:9"}, {"false|false", "Stretch"}};

// src/Input/mouse_cursor.h's
// touch_instrument's and touch_layout's (src/Input/touch_play.h)
constexpr Choice kTouchInstruments[] = {
    {"guitar", "Guitar / Bass"}, {"drums", "Drums"}, {"keys", "Keys"}};
constexpr Choice kTouchLayouts[] = {{"highway", "On the highway"}, {"wide", "Across the screen"}};

constexpr Choice kMouseCursors[] = {
    {"show", "Show"}, {"idle", "Hide when still"}, {"hide", "Always hide"}};

// launcher_start.h's LauncherWindowed
constexpr Choice kLauncherWindows[] = {{"game", "Same as game"}, {"windowed", "Windowed"}};

// game_version's (src/Content/game_version.h)
constexpr Choice kGameVersions[] = {
    {"auto", "Automatic"}, {"copy", "From copy"}, {"tu5", "Title Update 5"}, {"deluxe", "Rock Band 3 Deluxe"}};
// ui/theme.h's Look
constexpr Choice kMenuStyles[] = {{"rb3", "Rock Band 3"}, {"simple", "Simple"}};

// the FPS counter's (src/Launcher/ui/fps_counter_model.h)
constexpr Choice kFpsCounterStyles[] = {{"simple", "Simple"}, {"detailed", "Detailed"}};
// debug_overlay and fps_counter_style (kComboPair)
constexpr Choice kFpsCounter[] = {
    {"false|*", "Off"}, {"true|simple", "Simple"}, {"true|detailed", "Detailed"}};
// native_world_ahead_auto and native_world_ahead (kComboPair): with
// native_world_ahead on it draws ahead on every GPU, whatever the other is
constexpr Choice kDrawAhead[] = {
    {"true|false", "Auto"}, {"*|true", "On"}, {"false|false", "Off"}};
constexpr Choice kScreenCorners[] = {{"top_left", "Top left"},
                                     {"top_right", "Top right"},
                                     {"bottom_left", "Bottom left"},
                                     {"bottom_right", "Bottom right"}};

// update_check's
constexpr Choice kUpdateChecks[] = {{"ask", "Ask me"}, {"on", "On"}, {"off", "Off"}};

// renderer_mode.h's RendererLabel
// vr_viewpoint's (src/Render/vr_venue.h)
constexpr Choice kVrViewpoints[] = {{"game_camera", "Game camera"},
                                    {"front_row", "Front row"},
                                    {"on_stage", "On stage"},
                                    {"venue", "Behind the crowd"}};

constexpr Choice kRenderers[] = {
    {"native", "Native"},
    {"emulated", "Emulated"},
    // a comparison for debugging: set in band3.toml or with --renderer=both
    {.value = "both", .label = "Both (debug)", .unlisted = true},
};

// native_view_msaa and native_fxaa (kComboPair)
constexpr Choice kNativeAntiAliasing[] = {
    {"1|false", "Off"},          {"1|true", "FXAA"},     {"2|false", "Console (2x)"},
    {"2|true", "Console + FXAA"}, {"4|false", "4x"},      {"4|true", "4x + FXAA"},
};

// the CRT output's (src/Groovy)
constexpr Choice kCrtAspects[] = {
    {"relayout", "Rearranged for 4:3"},
    {"letterbox", "Letterbox"},
    {"crop", "Crop to 4:3"},
    {"anamorphic", "Squeezed (16:9 CRT)"},
};
constexpr Choice kCrtFlicker[] = {{"off", "Off"}, {"light", "Light"}, {"full", "Full"}};
constexpr Choice kCrtVideo[] = {{"ntsc", "NTSC 480i (60 Hz)"}, {"pal", "PAL 576i (50 Hz)"}};
constexpr Choice kCrtFieldOrder[] = {{"bff", "Bottom first"}, {"tff", "Top first"}};

// native_view_shadow_scale's: the characters' self-shadow maps, times the game's 512x512
constexpr Choice kShadowScales[] = {
    {"1", "Console (512)"},
    {"2", "High (1024)"},
    {"3", "Higher (1536)"},
    {"4", "Highest (2048)"},
};

// gpu_clock's, in MHz
constexpr Choice kGpuClocks[] = {
    {"0", "Auto (SteamOS)"},
    {"800", "800 MHz"},
    {"1000", "1000 MHz"},
    {"1200", "1200 MHz"},
    {"1400", "1400 MHz"},
    {"1600", "1600 MHz (max)"},
};

// native_max_height and native_supersampling (kComboPair): the most lines
// drawn, a taller window's picture scaled up, or the picture drawn at this many
// percent of the window's size each way
constexpr Choice kRenderResolutions[] = {
    {"0|100", "Window size"},
    {"360|100", "360p"},
    {"480|100", "480p"},
    {"540|100", "540p"},
    {"720|100", "720p"},
    {"1080|100", "1080p"},
    {"1440|100", "1440p"},
    {"2160|100", "4K"},
    {"0|150", "1.5x window"},
    {"0|200", "2x window"},
};

// force_band_detail, force_crowd_detail and force_reflection_detail (kComboPair)
constexpr Choice kBandDetails[] = {{"false|false|false", "Console"}, {"true|true|true", "High"}};

constexpr Choice kEmulatedWhileNative[] = {
    {"skip_draws", "Only what's needed"},
    {"full", "Everything"},
    {"swap_only", "Sync only (test)"},
};

constexpr Choice kAntiAliasing[] = {
    {"none", "Off"},
    {"fxaa", "FXAA"},
    {"fxaa_extreme", "FXAA (extreme)"},
};

constexpr Choice kAnisotropic[] = {
    {"-1", "Console"}, {"0", "Off"}, {"1", "1x"}, {"2", "2x"},
    {"3", "4x"},       {"4", "8x"},  {"5", "16x"},
};

constexpr Choice kFrameSync[] = {{"-1", "Default"}, {"0", "Off"}, {"1", "On"}};

constexpr Choice kFrameCaps[] = {
    {"display", "Match display"},
    {"auto", "Just under display (VRR)"},
    {"off", "Console timing (60)"},
    {"60", "60 fps"},
    {"120", "120 fps"},
    {"144", "144 fps"},
    {"180", "180 fps"},
    {"240", "240 fps"},
};

constexpr Choice kBackgroundFps[] = {{"0", "Venue default"}};

// native_deferred_decode_threads': 0 decodes on the renderer's own thread
constexpr Choice kDecodeThreads[] = {{"0", "Off"}};

constexpr Choice kControllerTypes[] = {
    {"-1", "Default"},
    {"1", "Vocals"},
    {"7", "Guitar"},
    {"8", "Drums"},
};

// ParsePadButton's names (src/Input/gamepad_guitar.h), with Xbox's and PlayStation's
constexpr Choice kPadButtons[] = {
    {"a", "A / Cross"},
    {"b", "B / Circle"},
    {"x", "X / Square"},
    {"y", "Y / Triangle"},
    {"lb", "LB / L1"},
    {"rb", "RB / R1"},
    {"lt", "LT / L2"},
    {"rt", "RT / R2"},
    {"ls", "Left stick click / L3"},
    {"rs", "Right stick click / R3"},
    {"dpad_up", "D-pad up"},
    {"dpad_down", "D-pad down"},
    {"dpad_left", "D-pad left"},
    {"dpad_right", "D-pad right"},
};

// kPadButtons and the sticks' directions, the usual strum bar first
constexpr Choice kStrumButtons[] = {
    {"dpad_up", "D-pad up"},
    {"dpad_down", "D-pad down"},
    {"dpad_left", "D-pad left"},
    {"dpad_right", "D-pad right"},
    {"a", "A / Cross"},
    {"b", "B / Circle"},
    {"x", "X / Square"},
    {"y", "Y / Triangle"},
    {"lb", "LB / L1"},
    {"rb", "RB / R1"},
    {"lt", "LT / L2"},
    {"rt", "RT / R2"},
    {"ls", "Left stick click / L3"},
    {"rs", "Right stick click / R3"},
    {"ls_up", "Left stick up"},
    {"ls_down", "Left stick down"},
    {"rs_up", "Right stick up"},
    {"rs_down", "Right stick down"},
};

constexpr Choice kWhammies[] = {
    {"rs_x", "Right stick left/right"},
    {"rs_y", "Right stick up/down"},
    {"ls_x", "Left stick left/right"},
    {"ls_y", "Left stick up/down"},
    {"lt", "LT / L2"},
    {"rt", "RT / R2"},
    {"none", "None"},
};

constexpr std::string_view kKeyAbout =
    "Keyboard keys that press this button. You can combine keys with Shift, Ctrl, or Alt.";

constexpr Choice kGuitarTypes[] = {
    {"auto", "Auto"},
    {"rock_band", "Rock Band guitars"},
    {"guitar_hero", "Guitar Hero guitars"},
};

constexpr Choice kInputBackends[] = {{"sdl", "SDL"}, {"xinput", "XInput"}};

constexpr Choice kHttpAddresses[] = {
    {"0.0.0.0", "Your network"},
    {"127.0.0.1", "This PC only"},
};

constexpr Condition kWithTouch{"touch_controls", "true"};
constexpr Condition kWithMidiDrums{"midi_drums", "true"};
constexpr Condition kWithCasualTiming{"casual_timing", "true"};
constexpr Condition kWithMidiKeys{"midi_keys", "true"};
constexpr Condition kWithMidiGuitar{"midi_guitar", "true"};
constexpr Condition kAsGuitar{"controller_type", "7"};
constexpr Condition kWithBlitz{"gamepad_blitz", "true"};
constexpr Condition kWithAutoStrum{"gamepad_auto_strum", "true"};
constexpr Condition kWithKeyboard{"mnk_mode", "true"};
constexpr Condition kWithUsbMics{"usb_mics", "true"};
constexpr Condition kWithHttp{"http_enabled", "true"};
constexpr Condition kWithPartyQueue{"party_queue", "true"};
constexpr Condition kWithPartyOnline{"party_online", "true"};
constexpr Condition kWithLastfm{"lastfm_enabled", "true"};
constexpr Condition kWithListenBrainz{"listenbrainz_enabled", "true"};
constexpr Condition kWithEvents{"events_enabled", "true"};
constexpr Condition kWithGoCentral{"gocentral", "true"};
constexpr Condition kWithLiveless{"liveless", "true"};
constexpr Condition kWithHotspot{"wifi_hotspot", "true"};
constexpr Condition kWithCrt{"crt_output", "true"};
constexpr Condition kWithFpsCounter{"debug_overlay", "true"};
constexpr Condition kWithVr{"vr", "true"};
constexpr Condition kWithFsr{"native_fsr", "true"};
constexpr Condition kWithSmallerPicture{
    .cvar = "native_max_height", .value = "0", .unless = true};
constexpr Condition kWithSharperShadows{
    .cvar = "native_view_shadow_scale", .value = "1", .unless = true};
constexpr Condition kWithMusicVideos{"music_videos", "true"};
constexpr Condition kWithVisualizers{"visualizers", "true"};
constexpr Condition kWithVideosOrVisualizers{
    .cvar = "music_videos", .value = "true", .or_cvar = "visualizers"};
constexpr Condition kWithDiscord{"discord_enabled", "true"};
constexpr Condition kWithHaCommands{"ha_commands", "true"};
constexpr Condition kWithRooms{"liveless_rooms", "true"};
constexpr Condition kWithRequests{"requests_enabled", "true"};
// a broker's host turns Home Assistant's MQTT on
constexpr Condition kWithHaBroker{.cvar = "ha_mqtt_host", .not_empty = true};
// vsync paces the game only with the frame cap off; the cap turns it off
constexpr Condition kWithoutFrameCap{"frame_cap", "off"};

// the native renderer runs with native and both, the emulated GPU with
// emulated and both
constexpr uint8_t kWithNative = kForNative | kForBoth;
constexpr uint8_t kWithEmulatedGpu = kForEmulated | kForBoth;

constexpr Range kSpeeds{0.5, 2.0, 0.05};
constexpr Range kPorts{1, 65535, 1};
// liveless_port's
constexpr Range kGamePorts{1024, 65000, 1};

using enum Category;
using enum Widget;

constexpr Setting kSettings[] = {
    // Game
    {.cvar = "game_data_root", .category = kGame, .section = "Game files",
     .label = "Game copy", .widget = kPath, .launcher_only = true,
     .about = "Your Rock Band 3 copy: an .iso disc image, Games on Demand folder, or extracted "
              "disc folder. Read in place and never modified."},
    {.cvar = "game_version", .category = kGame, .section = "Game files", .label = "Game version",
     .widget = kCombo, .choices = kGameVersions, .launcher_only = true,
     .about = "Game update layered over your copy: Title Update 5, Rock Band 3 Deluxe, or built-in "
              "files from your copy (when supported)."},
    {.cvar = "content_folders", .category = kGame, .section = "Folders", .label = "Song folders",
     .widget = kFolderList, .launcher_only = true,
     .about = "Folders of extra songs (customs, exports, and DLC), loose or in packages, "
              "including subfolders. Loaded when the game starts."},
    {.cvar = "user_data_root", .category = kGame, .section = "Folders",
     .label = "User data folder", .widget = kPath, .launcher_only = true,
     .about = "Where saves, profiles, and score history are stored. Default keeps them "
              "beside band3."},
    {.cvar = "allow_game_relative_writes", .category = kGame, .section = "Folders",
     .label = "Allow writes to game folder", .widget = kCheckbox, .advanced = true,
     .about = "Lets the game and mods write to paths relative to the game data folder. "
              "When off, those writes are blocked."},
    {.cvar = "skip_profile_prompt", .category = kGame, .section = "Profile",
     .label = "Auto-join as guest", .widget = kCheckbox,
     .about = "Players who join when no profile is free join as guests without being asked. "
              "With a free profile, or when off, the game prompts as on console."},
    {.cvar = "score_history", .category = kGame, .section = "Profile", .label = "Score history",
     .widget = kCheckbox,
     .about = "Saves finished song results (score, stars, notes hit) for the web page's "
              "History tab. Songs played with autoplay are excluded."},
    // set by the Characters screen (Profile's Characters screen row), not
    // drawn as rows: here so the settings reference has them
    {.cvar = "hidden_characters", .category = kGame, .section = "Profile",
     .label = "Hidden characters", .widget = kNone},
    {.cvar = "favorite_characters", .category = kGame, .section = "Profile",
     .label = "Favorite characters", .widget = kNone},
    {.cvar = "show_launcher", .category = kGame, .section = "Startup",
     .label = "Open launcher at startup", .widget = kCheckbox,
     .about = "When off, the game starts directly. Hold Shift at startup or launch with "
              "--launcher to open the launcher again."},
    {.cvar = "launcher_window", .category = kGame, .section = "Startup",
     .label = "Launcher window", .widget = kCombo, .choices = kLauncherWindows,
     .about = "Windowed keeps the launcher in a window and switches to the game's Window mode "
              "when you press Play."},
    {.cvar = "update_check", .category = kGame, .section = "Startup",
     .label = "Check for updates", .widget = kCombo, .choices = kUpdateChecks,
     .about = "Checks GitHub at startup for newer band3 nightly builds and outdated Rock Band 3 "
              "Deluxe versions. Nothing downloads until you confirm."},
    {.cvar = "fast_start", .category = kGame, .section = "Startup",
     .label = "Skip splash screens", .widget = kCheckbox,
     .about = "Skips startup logos and goes straight to the title screen once loaded."},
    // set by band3 once Deluxe's own were carried over (src/Hooks/deluxe_settings.cpp)
    {.cvar = "deluxe_settings_taken", .category = kGame, .section = "Startup",
     .label = "Deluxe settings carried over", .widget = kNone, .saved_by_band3 = true},
    {.cvar = "lang", .category = kGame, .section = "General", .label = "Language",
     .widget = kCombo, .choices = kLanguages,
     .about = "In-game language. Default uses the game data's language."},
    {.cvar = "disable_metamusic", .category = kGame, .section = "General",
     .label = "Menu music", .widget = kCombo, .choices = kOnWhenFalse,
     .about = "Background music in the game's menus."},
    {.cvar = "autosave", .category = kGame, .section = "General", .label = "Autosave",
     .widget = kCheckbox, .advanced = true,
     .about = "Saves your profile automatically after songs and setlist edits. When off, save "
              "manually from in-game Options or progress is lost on exit."},
    {.cvar = "intro_movie", .category = kGame, .section = "Movies", .label = "Intro movie",
     .widget = kCombo, .choices = kIntroMovies, .imported = Imported::kMoviesOrDeluxe,
     .about = "Startup intro video. Default plays Rock Band 3 Deluxe's intro (or Rock Band 3's "
              "without Deluxe). Rock Band 1 and 2 require imported movies; Rock Band 3 and None "
              "require Deluxe. Replaces Deluxe's intro setting."},
    {.cvar = "credits_movie", .category = kGame, .section = "Movies", .label = "End credits movie",
     .widget = kCombo, .choices = kOldGameMovies, .imported = Imported::kMovies,
     .about = "Video played before the end credits. Rock Band 1 and 2 require imported movies "
              "(Content Import)."},
    {.cvar = "party_queue", .category = kGame, .section = "Party", .label = "Party queue",
     .widget = kCheckbox, .note = "Requires Web song browser (Other Apps)",
     .about = "Guests scan a QR code to request songs and sign up for instruments. Manage the "
              "queue from your phone by opening the web page URL with /host at the end."},
    {.cvar = "party_host_pin", .category = kGame, .section = "Party", .label = "Host PIN",
     .widget = kText, .shown_when = kWithPartyQueue,
     .about = "PIN required to sign in to /host. Leave empty to generate one automatically. "
              "Changing it signs out all active hosts."},
    {.cvar = "party_online", .category = kGame, .section = "Party",
     .label = "Let guests join over the internet", .widget = kCheckbox, .shown_when = kWithPartyQueue,
     .about = "Serves the guest page through band3's relay so guests can join without your Wi-Fi "
              "password. Guest names, requests, and your song list pass through the server while "
              "the party runs."},
    {.cvar = "party_online_token", .category = kGame, .section = "Party", .label = "Online access key",
     .widget = kText, .shown_when = kWithPartyOnline,
     .about = "Access key required for band3's online party server."},
    {.cvar = "party_mode", .category = kGame, .section = "Party", .label = "Party mode",
     .widget = kCheckbox,
     .about = "Hides selected menu items (like Career, Options, Quit, and PC Menu) for parties "
              "or events. Disables the controller pause shortcut while PC Menu is hidden; Escape "
              "still opens it. Configure hidden items below."},
    // set by the Party mode items screen, under the switch
    {.cvar = "party_hidden_items", .category = kGame, .section = "Party",
     .label = "Party mode items", .widget = kNone},

    // Gameplay
    {.cvar = "song_speed", .category = kGameplay, .section = "Speed and timing",
     .label = "Song speed", .widget = kFloatSlider, .range = kSpeeds, .unit = "x",
     .about = "Plays songs faster or slower starting next song. Practice mode keeps its own "
              "speed. Replaces Rock Band 3 Deluxe's Song speed."},
    {.cvar = "track_speed", .category = kGameplay, .section = "Speed and timing",
     .label = "Note speed", .widget = kFloatSlider, .range = kSpeeds, .unit = "x",
     .about = "How fast notes scroll down the track; faster spaces notes out. Applies next song."},
    {.cvar = "casual_timing", .category = kGameplay, .section = "Speed and timing",
     .label = "Casual timing", .widget = kCheckbox,
     .about = "Stops timing windows from shrinking on fast note runs. Scores aren't saved while "
              "enabled (like autoplay). Disabled online."},
    {.cvar = "casual_timing_window", .category = kGameplay, .section = "Speed and timing",
     .label = "Smallest timing window", .widget = kIntSlider, .range = Range{0, 150, 5},
     .unit = "ms", .shown_when = kWithCasualTiming,
     .about = "Minimum hit window on each side of a note. At 150, windows never shrink; at 0, "
              "uses standard game timing. Capped at the track's full window (100 ms, 125 ms on "
              "Pro Guitar)."},
    {.cvar = "unlock_clothing", .category = kGameplay, .section = "Unlocks",
     .label = "Unlock all clothing", .widget = kCheckbox,
     .about = "Unlocks all clothing, tattoos, face paint, and video venues immediately."},
    {.cvar = "gold_on_all_difficulties", .category = kGameplay, .section = "Unlocks",
     .label = "Gold stars on all difficulties", .widget = kCheckbox,
     .about = "Lets you earn gold stars on any difficulty, not just Expert. Applies next song."},
    {.cvar = "forced_venue", .category = kGameplay, .section = "Venue", .label = "Venue",
     .widget = kComboText, .choices = kVenues,
     .about = "Plays every song in this venue instead of letting the game choose. Applies on the "
              "next venue load."},
    {.cvar = "venue_era", .category = kGameplay, .section = "Venue", .label = "Pick venues from",
     .widget = kCombo, .choices = kVenueEras, .imported = Imported::kVenues,
     .about = "Which game's clubs and arenas are used when the game picks a venue. Theaters play "
              "in place of big clubs. Disabled online. Applies on the next venue load."},
    {.cvar = "duplicate_parts", .category = kGameplay, .section = "Band",
     .label = "Allow shared parts (experimental)", .widget = kCheckbox,
     .about = "Lets multiple players pick the same instrument (like two guitars or two drums) in "
              "Quickplay, each with their own track and difficulty. Not available online, in "
              "career, tour, battles, or training."},
    {.cvar = "head_to_head", .category = kGameplay, .section = "Band",
     .label = "Head to Head (experimental)", .widget = kCheckbox,
     .about = "Adds Rock Band 1's Head to Head (Score Duel and Tug of War) to Play Now, letting "
              "two players compete on the same instrument. Disabled online."},
    {.cvar = "game_origin_icons", .category = kGameplay, .section = "Song list and charts",
     .label = "Song source icons", .widget = kCheckbox, .deluxe_only = true,
     .about = "Shows an icon in the song list for each song's source game or pack (requires Rock "
              "Band 3 Deluxe). Applies next time the song list opens."},
    {.cvar = "open_and_tap_notes", .category = kGameplay, .section = "Song list and charts",
     .label = "Open and tap notes (experimental)", .widget = kCheckbox,
     .about = "Plays open notes and tap notes on guitar and bass in Clone Hero, YARG, and Guitar "
              "Hero charts. Standard Rock Band songs are unaffected. Disabled online. Applies "
              "next song."},

    // Display
    {.cvar = "monitor", .category = kDisplay, .section = "Screen", .label = "Monitor",
     .widget = kMonitor, .choices = kMonitors, .about = "Display the game opens on."},
    {.cvar = "fullscreen", .category = kDisplay, .section = "Screen", .label = "Window mode",
     .widget = kWindowMode, .companion = "fullscreen_exclusive",
     .about = "Borderless fills the screen and Alt+Tabs instantly. Exclusive can reduce latency "
              "on some displays. Alt+Enter toggles fullscreen."},
    {.cvar = "fullscreen_exclusive", .category = kDisplay, .section = "Screen",
     .label = "Exclusive fullscreen", .widget = kNone},
    {.cvar = "resolution", .category = kDisplay, .section = "Screen", .label = "Window size",
     .widget = kResolution, .choices = kResolutions,
     .about = "Game window size. Your monitor's resolutions come first, followed by common "
              "presets. A 4:3 size with Picture shape on Fill rearranges menus and tracks for 4:3."},
    // what a screen that isn't 16:9 shows: with the native renderer, filling
    // it (native_fill_window) or present_letterbox's two; the emulated GPU's
    // has only those two
    {.cvar = "native_fill_window", .category = kDisplay, .section = "Screen",
     .label = "Picture shape", .widget = kComboPair, .choices = kPictureShapes,
     .renderers = kWithNative, .companion = "present_letterbox",
     .about = "How non-16:9 windows are framed. Fill adapts the view (wider screens show more "
              "to the sides; 4:3 rearranges menus and tracks). Keep 16:9 adds black bars; Stretch "
              "stretches to fit."},
    {.cvar = "present_letterbox", .category = kDisplay, .section = "Screen",
     .label = "Picture shape", .widget = kCombo, .choices = kAspect, .renderers = kForEmulated,
     .about = "On non-16:9 screens, keep 16:9 with black bars or stretch to fill the screen."},
    {.cvar = "launcher_style", .category = kDisplay, .section = "Screen", .label = "Menu style",
     .widget = kCombo, .choices = kMenuStyles,
     .about = "Visual theme for these menus. Rock Band 3 uses game textures; Simple uses solid "
              "color boxes on a plain background for easier reading."},
    {.cvar = "steam_deck_defaults", .category = kDisplay, .section = "Screen",
     .label = "Steam Deck settings", .widget = kCheckbox, .deck_only = true,
     .about = "Uses Steam Deck defaults (fullscreen, letterboxed, 60 Hz, VSync on); your own "
              "changes override them. When off, uses standard desktop defaults."},
    // first: what rhythm players tune for least lag
    {.cvar = "frame_cap", .category = kDisplay, .section = "Smoothness", .label = "Frame rate cap",
     .widget = kComboText, .choices = kFrameCaps,
     .note = "Recalibrate in the game's Options after changing this",
     .about = "Higher caps reduce input delay because hits are judged once per frame, even above "
              "your monitor's refresh rate. Just under display (VRR) suits G-Sync and FreeSync. "
              "Console timing runs at 60 fps like an Xbox 360."},
    {.cvar = "native_present_pacing", .category = kDisplay, .section = "Smoothness",
     .label = "Smooth frame pacing", .widget = kCheckbox, .renderers = kWithNative,
     .advanced = true,
     .note = "Recalibrate in the game's Options after changing this",
     .about = "Presents each frame at a steady delay so frames don't bunch up. Turning off cuts "
              "3-4 ms of delay with occasional uneven steps. Only active below 1.5x refresh rate."},
    {.cvar = "rnd_sync", .category = kDisplay, .section = "Smoothness", .label = "Game frame sync",
     .widget = kCombo, .choices = kFrameSync, .advanced = true,
     .about = "The game's built-in vertical sync. Overridden by Frame rate cap (Display) while "
              "the cap is active."},
    // the emulated GPU's VSync, beside the cap it gives way to
    {.cvar = "vsync", .category = kDisplay, .section = "Smoothness", .label = "VSync",
     .widget = kCheckbox, .shown_when = kWithoutFrameCap, .renderers = kWithEmulatedGpu,
     .about = "Waits for the display's refresh on the emulated GPU. Only used when Frame rate "
              "cap is off."},
    {.cvar = "gpu_clock", .category = kDisplay, .section = "Smoothness",
     .label = "GPU clock", .widget = kComboText, .choices = kGpuClocks, .deck_only = true,
     .linux_only = true, .note = "Higher clocks use more battery",
     .about = "Locks the Steam Deck's GPU clock while playing to prevent dips on camera cuts. "
              "Overrides the Quick Access menu's Manual GPU Clock and restores it on exit."},
    // on or off (debug_overlay) and the style (fps_counter_style) in one
    {.cvar = "debug_overlay", .category = kDisplay, .section = "Smoothness",
     .label = "FPS counter", .widget = kComboPair, .choices = kFpsCounter,
     .companion = "fps_counter_style",
     .about = "Shows frame rate in a corner of the screen, turning amber or red if it drops "
              "below the cap. Detailed adds frame time, target and display rates, presentation "
              "delay, and CPU/RAM/GPU usage."},
    {.cvar = "fps_counter_style", .category = kDisplay, .section = "Smoothness",
     .label = "FPS counter style", .widget = kNone, .choices = kFpsCounterStyles},
    {.cvar = "fps_counter_corner", .category = kDisplay, .section = "Smoothness",
     .label = "FPS counter position", .widget = kCombo, .choices = kScreenCorners,
     .shown_when = kWithFpsCounter,
     .about = "Corner of the window where the FPS counter appears."},

    // Graphics
    {.cvar = "renderer", .category = kGraphics, .section = "Renderer", .label = "Renderer",
     .widget = kCombo, .choices = kRenderers,
     .about = "Native uses band3's own renderer (default on Windows and Steam Deck). Emulated "
              "uses the emulated Xbox 360 GPU."},
    // retired (settings.cpp's MigrateRendererSettings clears it): not drawn,
    // here so Save removes its key from band3.toml
    {.cvar = "emulated_gpu", .category = kGraphics, .section = "Renderer",
     .label = "Emulated GPU", .widget = kNone},
    // the lines drawn at most (native_max_height), or more than the window's
    // (native_supersampling), in one
    {.cvar = "native_max_height", .category = kGraphics, .section = "Quality",
     .label = "Render resolution", .widget = kComboPair, .choices = kRenderResolutions,
     .renderers = kWithNative, .companion = "native_supersampling",
     .about = "Internal drawing size before scaling to the window. Lower values help slower GPUs. "
              "1.5x and 2x supersample for sharper edges at roughly 2.3x and 4x the GPU cost."},
    {.cvar = "native_supersampling", .category = kGraphics, .section = "Quality",
     .label = "Supersampling", .widget = kNone, .renderers = kWithNative},
    {.cvar = "native_fsr", .category = kGraphics, .section = "Quality",
     .label = "Sharper upscaling (FSR)", .widget = kCheckbox, .shown_when = kWithSmallerPicture,
     .renderers = kWithNative,
     .about = "Upscales lower render resolutions with AMD FSR 1 for sharper edges and text than "
              "plain stretching, at minimal GPU cost."},
    {.cvar = "native_fsr_sharpness", .category = kGraphics, .section = "Quality",
     .label = "FSR sharpening", .widget = kIntStepper, .range = Range{0, 100, 10}, .unit = "%",
     .shown_when = kWithFsr, .renderers = kWithNative, .advanced = true,
     .about = "Strength of FSR sharpening. Lower if edges look harsh."},
    {.cvar = "resolution_scale", .category = kGraphics, .section = "Quality",
     .label = "Render scale", .widget = kIntStepper, .range = Range{1, 8, 1}, .unit = "x",
     .renderers = kWithEmulatedGpu,
     .about = "Multiplies the console's 1280 x 720 resolution on each axis. Higher values "
              "require much more GPU power."},
    // the track's, the HUD's and the menus' (native_view_msaa) and the venue's
    // (native_fxaa), in one
    {.cvar = "native_view_msaa", .category = kGraphics, .section = "Quality",
     .label = "Anti-aliasing", .widget = kComboPair, .choices = kNativeAntiAliasing,
     .renderers = kWithNative, .companion = "native_fxaa",
     .about = "Smooths jagged edges. Console (2x) and 4x smooth the track, HUD, and menus. FXAA "
              "also smooths the venue and band at minimal cost, with a slight softness."},
    {.cvar = "native_fxaa", .category = kGraphics, .section = "Quality",
     .label = "Edge smoothing (FXAA)", .widget = kNone, .renderers = kWithNative},
    {.cvar = "swap_post_effect", .category = kGraphics, .section = "Quality",
     .label = "Anti-aliasing", .widget = kCombo, .choices = kAntiAliasing,
     .renderers = kWithEmulatedGpu,
     .about = "Full-screen post-process filter that smooths jagged edges."},
    {.cvar = "native_anisotropic", .category = kGraphics, .section = "Quality",
     .label = "Texture filtering", .widget = kCombo, .choices = kAnisotropic,
     .renderers = kWithNative,
     .about = "Keeps the track and stage textures sharp at steep angles. Console matches the "
              "Xbox 360."},
    {.cvar = "anisotropic_override", .category = kGraphics, .section = "Quality",
     .label = "Texture filtering", .widget = kCombo, .choices = kAnisotropic,
     .renderers = kWithEmulatedGpu,
     .about = "Keeps the track and stage textures sharp at steep angles. Console matches the "
              "Xbox 360."},
    {.cvar = "native_view_shadow_scale", .category = kGraphics, .section = "Quality",
     .label = "Shadow detail", .widget = kCombo, .choices = kShadowScales,
     .renderers = kWithNative,
     .about = "Resolution of shadows cast by characters onto themselves."},
    {.cvar = "native_soft_shadows", .category = kGraphics, .section = "Quality",
     .label = "Soft shadow edges", .widget = kCheckbox, .shown_when = kWithSharperShadows,
     .renderers = kWithNative,
     .about = "Keeps shadow edges soft like the console while preserving higher shadow detail."},
    {.cvar = "native_less_banding", .category = kGraphics, .section = "Quality",
     .label = "Smoother gradients", .widget = kCheckbox, .renderers = kWithNative,
     .about = "Reduces color banding in smoke, haze, glows, and dark fades using slightly more "
              "video memory."},
    {.cvar = "native_per_pixel_lighting", .category = kGraphics, .section = "Quality",
     .label = "Smoother drum highlights", .widget = kCheckbox, .renderers = kWithNative,
     .about = "Uses per-pixel lighting for smooth, round highlights on drum kits instead of "
              "blocky console shading."},
    {.cvar = "background_fps", .category = kGraphics, .section = "Quality",
     .label = "Venue frame rate", .widget = kIntStepper, .choices = kBackgroundFps,
     .range = Range{0, 240, 5}, .unit = "fps",
     .about = "Frame rate for the venue behind the track: Venue default (usually 30 fps) or a "
              "fixed rate like 60. Replaces Rock Band 3 Deluxe's Venue FPS."},
    // the band's, the flat crowd's and the reflections', in one
    {.cvar = "force_band_detail", .category = kGraphics, .section = "Effects",
     .label = "Band and crowd detail", .widget = kComboPair, .choices = kBandDetails,
     .companion = "force_crowd_detail", .companion2 = "force_reflection_detail",
     .about = "High keeps the band, hair physics, self-shadows, crowd textures, and floor "
              "reflections at full detail at any distance. Console reduces detail at a distance "
              "like the Xbox 360."},
    {.cvar = "force_crowd_detail", .category = kGraphics, .section = "Effects",
     .label = "Sharp crowd", .widget = kNone},
    {.cvar = "force_reflection_detail", .category = kGraphics, .section = "Effects",
     .label = "Full-detail reflections", .widget = kNone},
    {.cvar = "native_sharper_crowd", .category = kGraphics, .section = "Effects",
     .label = "Sharper crowd", .widget = kCheckbox, .renderers = kWithNative,
     .about = "Draws the crowd at twice the console's resolution. Most visible at 1440p, 4K, and "
              "in VR. Works best with Band and crowd detail on High."},
    {.cvar = "native_flare_occlusion", .category = kGraphics, .section = "Effects",
     .label = "Hide lens flares behind band", .widget = kCheckbox, .renderers = kWithNative,
     .about = "Dims or hides lens flares behind characters and stage props like on console, with "
              "a 1-2 frame lag."},
    {.cvar = "native_bloom", .category = kGraphics, .section = "Effects", .label = "Bloom",
     .widget = kCheckbox, .renderers = kWithNative,
     .about = "Glow around bright lights. Turn off to improve GPU performance."},
    {.cvar = "native_depth_of_field", .category = kGraphics, .section = "Effects",
     .label = "Depth of field", .widget = kCheckbox, .renderers = kWithNative,
     .about = "Blurs out-of-focus background areas. Turn off to improve GPU performance."},
    {.cvar = "native_motion_blur", .category = kGraphics, .section = "Effects",
     .label = "Motion blur", .widget = kCheckbox, .renderers = kWithNative,
     .about = "Camera motion blur (venue light trails stay). Turn off to improve GPU performance."},
    // the three effects above at once: settings.cpp's MigratePostEffects turns one
    // set off in band3.toml into theirs, and Save removes its key
    {.cvar = "native_post_effects", .category = kGraphics, .section = "Effects",
     .label = "Bloom, depth of field, motion blur", .widget = kNone, .renderers = kWithNative},
    {.cvar = "disable_approximate_lights", .category = kGraphics, .section = "Effects",
     .label = "Approximate lighting", .widget = kCombo, .choices = kOnWhenFalse, .advanced = true,
     .about = "The game's approximate character lighting. Off by default to work around a "
              "lighting bug."},
    {.cvar = "force_self_shadow", .category = kGraphics, .section = "Effects",
     .label = "Self-shadows in every shot", .widget = kCheckbox, .advanced = true,
     .about = "Keeps character self-shadows on even in camera shots that normally disable them. "
              "A few shots may show visual glitches."},
    {.cvar = "force_hair_physics", .category = kGraphics, .section = "Effects",
     .label = "Hair physics in every shot", .widget = kCheckbox, .advanced = true,
     .about = "Keeps hair and cloth moving in distant camera shots that normally freeze them."},
    {.cvar = "force_3d_crowd", .category = kGraphics, .section = "Effects",
     .label = "3D crowd (experimental)", .widget = kCheckbox, .advanced = true,
     .about = "Draws the entire crowd in 3D in every shot. Much slower, and can look worse up "
              "close than the flat crowd."},
    {.cvar = "disable_hair_shader", .category = kGraphics, .section = "Effects",
     .label = "Hair shader", .widget = kCombo, .choices = kOnWhenFalse, .advanced = true,
     .about = "Special shading on character hair. Applies to characters loaded afterwards."},
    // ignored with renderer native (Hooks/graphics.cpp)
    {.cvar = "compress_character_textures", .category = kGraphics, .section = "Effects",
     .label = "Compress character textures", .widget = kCheckbox, .renderers = kWithEmulatedGpu,
     .advanced = true,
     .about = "Saves video memory on character textures. Applies to characters loaded afterwards."},
    {.cvar = "native_world_ahead_auto", .category = kGraphics, .section = "Performance",
     .label = "Draw ahead", .widget = kComboPair, .choices = kDrawAhead, .renderers = kWithNative,
     .companion = "native_world_ahead", .advanced = true,
     .note = "On is experimental. On fast GPUs at high refresh rates it may repeat more frames; "
             "band3 auto-checks and keeps whichever performs better",
     .about = "Draws the venue ahead of the next frame to reduce repeated frames and delay. Auto "
              "enables it on integrated GPUs and Steam Deck; On forces it on all GPUs."},
    {.cvar = "native_world_ahead", .category = kGraphics, .section = "Performance",
     .label = "Draw ahead on every GPU", .widget = kNone},
    {.cvar = "native_deferred_decode_threads", .category = kGraphics, .section = "Performance",
     .label = "Texture decode threads", .widget = kIntStepper, .choices = kDecodeThreads,
     .range = Range{0, 3, 1}, .renderers = kWithNative, .advanced = true,
     .about = "Background threads for unpacking new textures and meshes to cut loading hitches. "
              "On CPUs with 4 threads or fewer, try 1 or Off."},
    {.cvar = "emulated_gpu_while_native", .category = kGraphics, .section = "Performance",
     .label = "Emulated GPU work", .widget = kCombo, .choices = kEmulatedWhileNative,
     .renderers = kForBoth, .advanced = true,
     .about = "When Renderer is Both (F8 switches views), controls what the emulated GPU keeps "
              "drawing while the native picture is shown."},
    // VR (src/Render/xr_present.h), a page of Display's; the rest of vr_* are in
    // Developer settings
    {.cvar = "vr", .category = kVr, .section = "VR headset", .label = "Play in VR",
     .widget = kCheckbox, .renderers = kWithNative, .windows_only = true,
     .about = "Renders the venue in 3D in a VR headset via OpenXR, with the track and menus on "
              "floating panels. Start SteamVR before band3. Extra VR options are in Advanced > "
              "Developer settings."},
    {.cvar = "vr_viewpoint", .category = kVr, .section = "VR headset", .label = "Where you stand",
     .widget = kCombo, .choices = kVrViewpoints, .shown_when = kWithVr, .renderers = kWithNative,
     .windows_only = true,
     .about = "Your viewpoint during songs. Game camera follows the game's cuts through a 3D "
              "window. Fixed viewpoints (Front row, On stage, Behind the crowd) stay put and draw "
              "the whole venue, requiring much more GPU power."},
    {.cvar = "vr_window_width", .category = kVr, .section = "VR headset", .label = "Window width",
     .widget = kFloatSlider, .range = Range{60, 150, 5}, .unit = "degrees", .shown_when = kWithVr,
     .renderers = kWithNative, .windows_only = true,
     .about = "Angular width of the Game camera window. Close-up shots fill the window; above "
              "~100 degrees the headset edges may clip it."},
    {.cvar = "vr_eye_scale", .category = kVr, .section = "VR headset", .label = "Eye resolution",
     .widget = kFloatSlider, .range = Range{0.5, 1.5, 0.05}, .unit = "x", .shown_when = kWithVr,
     .renderers = kWithNative, .windows_only = true,
     .about = "Per-eye resolution multiplier for fixed viewpoints (Front row, On stage, Behind "
              "the crowd). Lower values run faster with a slightly softer image."},
    // the CRT output (src/Groovy/groovy_sender.h), a page of Display's
    {.cvar = "crt_output", .category = kCrt, .section = "MiSTer", .label = "Play on CRT TV",
     .widget = kCheckbox, .renderers = kWithNative,
     .note = "Recalibrate in the game's Options for the CRT",
     .about = "Streams video and audio to a MiSTer running the Groovy_MiSTer core for NTSC 480i "
              "or PAL 576i CRT output. Load the core on MiSTer first."},
    {.cvar = "crt_mister_address", .category = kCrt, .section = "MiSTer",
     .label = "MiSTer address", .widget = kText, .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "IP address or hostname of the MiSTer on your network."},
    {.cvar = "crt_video", .category = kCrt, .section = "MiSTer", .label = "Video standard",
     .widget = kCombo, .choices = kCrtVideo, .shown_when = kWithCrt, .renderers = kWithNative,
     .note = "Recalibrate in the game's Options after changing this",
     .about = "NTSC (60 Hz) for North America/Japan; PAL (50 Hz) for Europe/Australia (runs the "
              "game at 50 fps)."},
    {.cvar = "crt_audio", .category = kCrt, .section = "MiSTer", .label = "Sound on CRT",
     .widget = kCheckbox, .shown_when = kWithCrt, .renderers = kWithNative,
     .about = "Sends game audio to the MiSTer as well. Mute this PC to hear only the CRT."},
    {.cvar = "crt_lz4", .category = kCrt, .section = "MiSTer", .label = "Compress picture",
     .widget = kCheckbox, .shown_when = kWithCrt, .renderers = kWithNative,
     .about = "Cuts network bandwidth by two-thirds or more (uncompressed uses 31 MB/s)."},
    {.cvar = "crt_frame_lead_ms", .category = kCrt, .section = "MiSTer", .label = "Frame lead",
     .widget = kFloatSlider, .range = Range{1, 12, 0.5}, .unit = "ms", .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "How early each frame finishes before the CRT needs it. Lower reduces delay; raise "
              "if the CRT repeats frames."},
    {.cvar = "crt_aspect", .category = kCrt, .section = "Picture", .label = "Fit to 4:3",
     .widget = kCombo, .choices = kCrtAspects, .shown_when = kWithCrt, .renderers = kWithNative,
     .about = "Rearranged adapts tracks, HUD, and menus for 4:3. Letterbox adds black bars like "
              "Xbox 360. Crop shows the center 4:3. Squeezed is for 16:9 CRTs."},
    {.cvar = "crt_safe_area", .category = kCrt, .section = "Picture", .label = "Safe area",
     .widget = kIntStepper, .range = Range{80, 100, 1}, .unit = "%", .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "How far inward from the CRT edges rearranged tracks and HUD stay."},
    {.cvar = "crt_flicker_filter", .category = kCrt, .section = "Picture",
     .label = "Flicker filter", .widget = kCombo, .choices = kCrtFlicker, .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "Softens thin lines slightly to reduce flicker on interlaced CRTs, like Xbox 360."},
    {.cvar = "crt_field_order", .category = kCrt, .section = "Picture", .label = "Field order",
     .widget = kCombo, .choices = kCrtFieldOrder, .shown_when = kWithCrt, .renderers = kWithNative,
     .about = "Leave on Bottom first unless hardware between the MiSTer and TV swaps fields."},
    {.cvar = "crt_h_size", .category = kCrt, .section = "Picture", .label = "Picture width",
     .widget = kFloatSlider, .range = Range{80, 100, 1}, .unit = "%", .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "Shrinks picture width to fit within your CRT's overscan."},
    {.cvar = "crt_v_size", .category = kCrt, .section = "Picture", .label = "Picture height",
     .widget = kFloatSlider, .range = Range{80, 100, 1}, .unit = "%", .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "Shrinks picture height to fit within your CRT's overscan."},
    {.cvar = "crt_h_offset", .category = kCrt, .section = "Picture", .label = "Horizontal offset",
     .widget = kIntStepper, .range = Range{-72, 72, 1}, .unit = "px", .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "Shifts the picture right (positive) or left (negative)."},
    {.cvar = "crt_v_offset", .category = kCrt, .section = "Picture", .label = "Vertical offset",
     .widget = kIntStepper, .range = Range{-28, 28, 1}, .unit = "lines", .shown_when = kWithCrt,
     .renderers = kWithNative,
     .about = "Shifts the picture down (positive) or up (negative)."},
    {.cvar = "crt_pattern", .category = kCrt, .section = "Picture", .label = "Calibration pattern",
     .widget = kCheckbox, .shown_when = kWithCrt, .renderers = kWithNative,
     .about = "Displays a grid and safe-area test pattern on the CRT for sizing and alignment."},

    // Audio
    {.cvar = "game_volume", .category = kAudio, .section = "Output", .label = "Volume",
     .widget = kIntSlider, .range = Range{0, 200, 5}, .unit = "%",
     .about = "100% is Rock Band 3's original level, which is quieter than most apps. Values "
              "above 100% boost volume with soft limiting to prevent clipping."},
    {.cvar = "audio_maxqframes", .category = kAudio, .section = "Output", .label = "Audio buffer",
     .widget = kIntStepper, .range = Range{4, 64, 1}, .unit = "blocks",
     .about = "Smaller values reduce audio delay. Raise if sound crackles."},
    {.cvar = "ingame_sounds", .category = kAudio, .section = "Sounds", .label = "In-game sounds",
     .widget = kCombo, .choices = kIngameSounds, .imported = Imported::kSounds,
     .about = "Gameplay sound effects (misses, overdrive, fail-outs, count-ins). Classic uses "
              "Rock Band 1 and 2 sounds where available. Applies next launch."},
    {.cvar = "usb_mic_devices", .category = kAudio, .section = "Microphones",
     .label = "Microphones", .widget = kMicSlots, .shown_when = kWithUsbMics,
     .about = "Microphone assigned to each singer. If none are picked, singer 1 uses the system "
              "default."},
    {.cvar = "usb_mic_monitor", .category = kAudio, .section = "Microphones",
     .label = "Faster mic playback", .widget = kCheckbox, .shown_when = kWithUsbMics,
     .about = "Monitors microphones directly through band3 (~30 ms latency instead of ~80 ms). "
              "In-game pitch correction won't be heard in the monitor."},
    {.cvar = "usb_mics", .category = kAudio, .section = "Microphones", .label = "PC microphones",
     .widget = kCheckbox, .advanced = true,
     .about = "Uses PC microphones (USB mics, headsets, audio interfaces) as console USB mics, "
              "configured in Audio > Microphones. Leave on unless troubleshooting."},

    // Song mix
    {.cvar = "mix_drums", .category = kSongMix, .section = "Instruments", .label = "Drums",
     .widget = kIntSlider, .range = Range{0, 100, 5}, .unit = "%", .level_bar = true,
     .about = "Recorded drum track volume."},
    {.cvar = "mix_bass", .category = kSongMix, .section = "Instruments", .label = "Bass",
     .widget = kIntSlider, .range = Range{0, 100, 5}, .unit = "%", .level_bar = true,
     .about = "Recorded bass track volume."},
    {.cvar = "mix_guitar", .category = kSongMix, .section = "Instruments", .label = "Guitar",
     .widget = kIntSlider, .range = Range{0, 100, 5}, .unit = "%", .level_bar = true,
     .about = "Recorded guitar track volume."},
    {.cvar = "mix_keys", .category = kSongMix, .section = "Instruments", .label = "Keys",
     .widget = kIntSlider, .range = Range{0, 100, 5}, .unit = "%", .level_bar = true,
     .about = "Recorded keys track volume (for songs with keys)."},
    {.cvar = "mix_vocals", .category = kSongMix, .section = "Vocals and backing", .label = "Vocals",
     .widget = kIntSlider, .range = Range{0, 100, 5}, .unit = "%", .level_bar = true,
     .about = "Recorded vocal track volume. Lower to hear yourself better; doesn't affect your mic."},
    {.cvar = "mix_backing", .category = kSongMix, .section = "Vocals and backing", .label = "Backing",
     .widget = kIntSlider, .range = Range{0, 100, 5}, .unit = "%", .level_bar = true,
     .about = "All other audio in the recording (or the entire song for single-track mixes)."},

    // Controllers
    {.cvar = "controller_type", .category = kControllers, .section = "Instruments",
     .label = "Gamepads play as", .widget = kCombo, .choices = kControllerTypes,
     .about = "Instrument type for standard gamepads and the keyboard. Dedicated instruments "
              "keep their own type."},
    {.cvar = "guitar_type", .category = kControllers, .section = "Instruments",
     .label = "Guitars play as", .widget = kCombo, .choices = kGuitarTypes,
     .about = "Rock Band guitars have an effects switch; Guitar Hero guitars don't. Auto detects "
              "each guitar automatically."},
    {.cvar = "input_backend", .category = kControllers, .section = "Instruments",
     .label = "Controller reading", .widget = kCombo, .choices = kInputBackends, .advanced = true,
     .windows_only = true,
     .about = "Input driver used to read controllers. Only change if a controller isn't detected."},
    {.cvar = "hid_instruments", .category = kControllers, .section = "Instruments",
     .label = "Other console instruments", .widget = kCheckbox, .advanced = true,
     .about = "Maps PlayStation, Wii, and Xbox One Rock Band dongles, plus PS3 and PC Guitar Hero "
              "guitars, to Xbox 360 instruments. Leave on unless troubleshooting."},
    {.cvar = "left_stick_deadzone_percentage", .category = kControllers, .section = "Instruments",
     .label = "Left stick deadzone", .widget = kPercentSlider, .range = Range{0, 1, 0.01},
     .advanced = true,
     .about = "How far the left stick must move before registering."},
    {.cvar = "right_stick_deadzone_percentage", .category = kControllers, .section = "Instruments",
     .label = "Right stick deadzone", .widget = kPercentSlider, .range = Range{0, 1, 0.01},
     .advanced = true,
     .about = "How far the right stick must move before registering."},
    {.cvar = "left_out_controllers", .category = kControllers, .section = "Instruments",
     .label = "Ignored controllers", .widget = kLeftOut,
     .about = "Controllers excluded from the game so others can take player slots. Pick one to "
              "ignore or re-enable it."},
    {.cvar = "leave_out_deck_controls", .category = kControllers, .section = "Instruments",
     .label = "Auto-ignore Deck controls", .widget = kCheckbox,
     .deck_only = true,
     .about = "Ignores the Steam Deck's built-in controls whenever another controller is "
              "connected, so a docked Deck doesn't take a player slot."},
    {.cvar = "steam_input_direct", .category = kControllers, .section = "Instruments",
     .label = "Bypass Steam Input", .widget = kCheckbox, .deck_only = true,
     .about = "Reads external controllers directly instead of through Steam Input, preventing "
              "instruments from losing their type (like drums showing up as a guitar). Built-in "
              "Deck controls still use Steam Input."},
    {.cvar = "xbox360_wireless_adapter", .category = kControllers, .section = "Instruments",
     .label = "Xbox 360 wireless adapter", .widget = kCheckbox, .deck_only = true,
     .about = "Reads the Xbox 360 wireless adapter directly so guitars and drums keep their "
              "instrument types. When off, the OS reports everything on it as a standard gamepad."},
    {.cvar = "mouse_menus", .category = kControllers, .section = "Menus",
     .label = "Mouse in menus", .widget = kCheckbox,
     .about = "Hover to highlight buttons, left-click to select, right-click to go back, and "
              "scroll with the wheel. Disabled during songs."},
    {.cvar = "mouse_cursor", .category = kControllers, .section = "Menus",
     .label = "Mouse pointer", .widget = kCombo, .choices = kMouseCursors,
     .about = "Hides the mouse pointer over the game when still or always. Always shown in "
              "band3's own menus."},
    {.cvar = "keyboard_search", .category = kControllers, .section = "Menus",
     .label = "Type to search", .widget = kCheckbox,
     .about = "Start typing in the song list to search (requires Rock Band 3 Deluxe with "
              "keyboard search). Disabled during songs."},
    {.cvar = "menu_shortcut", .category = kControllers, .section = "Menus",
     .label = "Pause menu stick shortcut", .widget = kCheckbox,
     .about = "Hold both stick clicks for a second to open the pause menu (or both stick clicks "
              "+ LB for Instrument Lab)."},
    {.cvar = "touch_controls", .category = kControllers, .section = "Touch screen",
     .label = "Touch controls", .widget = kCheckbox,
     .about = "Tap notes as they hit the bottom of the highway (no strumming). In menus, tap to "
              "select. Plays as player 1."},
    {.cvar = "touch_instrument", .category = kControllers, .section = "Touch screen",
     .label = "Touch instrument", .widget = kCombo, .choices = kTouchInstruments,
     .shown_when = kWithTouch,
     .about = "Instrument played by touch (Pro parts aren't supported)."},
    {.cvar = "touch_layout", .category = kControllers, .section = "Touch screen",
     .label = "Touch lanes", .widget = kCombo, .choices = kTouchLayouts,
     .shown_when = kWithTouch,
     .about = "Tap directly on the highway, or use wider lanes across the bottom of the screen "
              "(recommended with two or more highways)."},
    {.cvar = "touch_guides", .category = kControllers, .section = "Touch screen",
     .label = "Show lane outlines", .widget = kCheckbox, .shown_when = kWithTouch,
     .about = "Draws outlines around touch lanes during songs. When off, lanes only appear while "
              "touched."},
    {.cvar = "gamepad_auto_strum", .category = kControllers, .section = "Gamepad as a guitar",
     .label = "Auto-strum", .widget = kCheckbox, .shown_when = kAsGuitar,
     .about = "Strums automatically whenever you press a fret on a gamepad or keyboard. "
              "Real guitars aren't affected."},
    {.cvar = "gamepad_strum_delay_ms", .category = kControllers, .section = "Gamepad as a guitar",
     .label = "Auto-strum delay", .widget = kIntSlider, .range = Range{0, 60, 1}, .unit = "ms",
     .shown_when = kWithAutoStrum,
     .about = "Delay before auto-strumming (0 ms recommended, even for chords; higher values can "
              "drop fast notes)."},
    {.cvar = "gamepad_two_lanes", .category = kControllers, .section = "Gamepad as a guitar",
     .label = "Two lanes (experimental)", .widget = kCheckbox, .shown_when = kAsGuitar,
     .about = "Plays guitar and bass on two lanes like Rock Band Blitz (d-pad for left, A/B/X/Y "
              "for right, no strumming). Scores aren't saved; real guitars are unaffected. "
              "Disabled online. Applies next song."},
    {.cvar = "gamepad_blitz", .category = kControllers, .section = "Gamepad as a guitar",
     .label = "Blitz (experimental)", .widget = kCheckbox, .shown_when = kAsGuitar,
     .about = "Solo Rock Band Blitz-style mode on guitar or bass: LB/RB switches between drums, "
              "bass, guitar, and keys, each with its own multiplier. Quickplay only; scores "
              "aren't saved. Applies next song."},
    {.cvar = "blitz_road", .category = kControllers, .section = "Gamepad as a guitar",
     .label = "Blitz side-by-side highways", .widget = kCheckbox, .shown_when = kWithBlitz,
     .about = "Shows every part at once in its own color, like Rock Band Blitz. When off, you "
              "only see the part you're playing. Applies next song."},
    // the SDK's keyboard driver
    {.cvar = "mnk_mode", .category = kControllers, .section = "Keyboard",
     .label = "Play with keyboard", .widget = kCheckbox,
     .about = "Lets the keyboard act as Player 1's controller using the bindings in Keyboard "
              "keys. When off, keyboard controller bindings are ignored."},
    {.cvar = "midi_drums", .category = kControllers, .section = "MIDI",
     .label = "MIDI drum kit", .widget = kCheckbox,
     .about = "Uses a MIDI electronic drum kit as a Pro Drum kit without a MIDI Pro Adapter."},
    {.cvar = "midi_drums_device", .category = kControllers, .section = "MIDI",
     .label = "Drum kit port", .widget = kMidiPort, .shown_when = kWithMidiDrums,
     .about = "MIDI input port for the drum kit. First port shows what band3 selects "
              "automatically."},
    {.cvar = "midi_drums_min_velocity", .category = kControllers, .section = "MIDI",
     .label = "Drum kit minimum velocity", .widget = kIntSlider, .range = Range{1, 127, 1},
     .shown_when = kWithMidiDrums, .about = "Hits softer than this velocity are ignored."},
    {.cvar = "midi_drums_combos", .category = kControllers, .section = "MIDI",
     .label = "Drum kit menu combos", .widget = kCheckbox, .shown_when = kWithMidiDrums,
     .about = "Tap hi-hat pedal 3 times, then hit snare for Start, rim for Select, or kick to "
              "hold kick."},
    {.cvar = "midi_drums_notes", .category = kControllers, .section = "MIDI",
     .label = "Drum kit note overrides", .widget = kText, .shown_when = kWithMidiDrums,
     .about = "Comma-separated note=Part pairs (e.g. 44=Kick,40=Snare). Parts: Kick, HihatPedal, "
              "Snare, SnareRim, HiTom, LowTom, FloorTom, Hihat, Ride, Crash, None."},
    {.cvar = "midi_drums_pulse_ms", .category = kControllers, .section = "MIDI",
     .label = "Drum kit hit length", .widget = kIntStepper, .range = Range{20, 100, 1}, .unit = "ms",
     .shown_when = kWithMidiDrums,
     .about = "How long each drum hit is held. Simultaneous cymbals are spaced apart by this "
              "amount."},
    {.cvar = "midi_keys", .category = kControllers, .section = "MIDI",
     .label = "MIDI keyboard", .widget = kCheckbox,
     .about = "Uses a MIDI keyboard as a Rock Band keytar for Keys and Pro Keys."},
    {.cvar = "midi_keys_device", .category = kControllers, .section = "MIDI",
     .label = "Keyboard port", .widget = kMidiPort, .shown_when = kWithMidiKeys,
     .about = "MIDI input port for the keyboard. First port shows what band3 selects "
              "automatically."},
    {.cvar = "midi_keys_base_note", .category = kControllers, .section = "MIDI",
     .label = "Keyboard lowest C", .widget = kMidiNote, .range = Range{0, 103, 1},
     .shown_when = kWithMidiKeys,
     .about = "MIDI note mapped to the keytar's lowest C (48 / C3 on most 25-key keyboards)."},
    // the test harness's (`midi`), which nobody playing wants: not drawn, and
    // here so it isn't generated into the Developer settings
    {.cvar = "midi_keys_test_device", .category = kControllers, .section = "MIDI",
     .label = "Harness keyboard", .widget = kNone},
    {.cvar = "midi_guitar", .category = kControllers, .section = "MIDI",
     .label = "MIDI guitar (experimental)", .widget = kCheckbox,
     .about = "Experimental (untested with hardware). Uses a hexaphonic MIDI pickup (Fishman "
              "TriplePlay, Roland GK) as a Pro Guitar. Configure one channel per string."},
    {.cvar = "midi_guitar_device", .category = kControllers,
     .section = "MIDI", .label = "Guitar port", .widget = kMidiPort,
     .shown_when = kWithMidiGuitar,
     .about = "MIDI input port for the pickup. First port shows what band3 selects automatically."},
    {.cvar = "midi_guitar_channels", .category = kControllers,
     .section = "MIDI", .label = "Guitar string channels", .widget = kText,
     .shown_when = kWithMidiGuitar,
     .about = "MIDI channel per string, low E first (- for none). Typical pickups: 6 5 4 3 2 1. "
              "4-string bass: 4 3 2 1 - -."},
    {.cvar = "midi_guitar_tuning", .category = kControllers,
     .section = "MIDI", .label = "Guitar open notes", .widget = kText,
     .shown_when = kWithMidiGuitar,
     .about = "Open note per string, low E first. Standard: E2 A2 D3 G3 B3 E4. Drop D: D2 A2 D3 "
              "G3 B3 E4. Bass: E1 A1 D2 G2 C3 F3."},
    {.cvar = "midi_guitar_overdrive_cc", .category = kControllers,
     .section = "MIDI", .label = "Guitar overdrive pedal (MIDI CC)",
     .widget = kIntStepper, .range = Range{0, 119, 1}, .shown_when = kWithMidiGuitar,
     .about = "MIDI CC number that activates Overdrive (64 is a standard sustain pedal)."},
    {.cvar = "midi_guitar_overdrive_device", .category = kControllers,
     .section = "MIDI", .label = "Guitar pedal port", .widget = kMidiPort,
     .shown_when = kWithMidiGuitar,
     .about = "Optional separate MIDI port for the Overdrive pedal (e.g. a foot controller or "
              "keyboard sustain jack)."},
    {.cvar = "midi_guitar_invert_pedal", .category = kControllers,
     .section = "MIDI", .label = "Invert guitar pedal", .widget = kCheckbox,
     .shown_when = kWithMidiGuitar,
     .about = "Inverts footswitches that report pressed when released."},
    // the test harness's (`midi_guitar`): not drawn, as midi_keys_test_device
    {.cvar = "midi_guitar_test_device", .category = kControllers,
     .section = "MIDI", .label = "Harness guitar", .widget = kNone},
    // Gamepad buttons, a page of Controllers'
    {.cvar = "gamepad_green", .category = kGamepadButtons, .section = "Frets",
     .label = "Green fret", .widget = kCombo, .choices = kPadButtons, .shown_when = kAsGuitar,
     .about = "Button for the green fret in songs. Menus keep standard controls."},
    {.cvar = "gamepad_red", .category = kGamepadButtons, .section = "Frets", .label = "Red fret",
     .widget = kCombo, .choices = kPadButtons, .shown_when = kAsGuitar,
     .about = "Button for the red fret in songs."},
    {.cvar = "gamepad_yellow", .category = kGamepadButtons, .section = "Frets",
     .label = "Yellow fret", .widget = kCombo, .choices = kPadButtons, .shown_when = kAsGuitar,
     .about = "Button for the yellow fret in songs."},
    {.cvar = "gamepad_blue", .category = kGamepadButtons, .section = "Frets", .label = "Blue fret",
     .widget = kCombo, .choices = kPadButtons, .shown_when = kAsGuitar,
     .about = "Button for the blue fret in songs."},
    {.cvar = "gamepad_orange", .category = kGamepadButtons, .section = "Frets",
     .label = "Orange fret", .widget = kCombo, .choices = kPadButtons, .shown_when = kAsGuitar,
     .about = "Button for the orange fret in songs."},
    {.cvar = "gamepad_strum_up", .category = kGamepadButtons, .section = "Strum and whammy",
     .label = "Strum up", .widget = kCombo, .choices = kStrumButtons, .shown_when = kAsGuitar,
     .about = "Button or stick direction for strumming up in songs. Ignored if also bound to a "
              "fret."},
    {.cvar = "gamepad_strum_down", .category = kGamepadButtons, .section = "Strum and whammy",
     .label = "Strum down", .widget = kCombo, .choices = kStrumButtons, .shown_when = kAsGuitar,
     .about = "Button or stick direction for strumming down in songs. Ignored if also bound to a "
              "fret."},
    {.cvar = "gamepad_whammy", .category = kGamepadButtons, .section = "Strum and whammy",
     .label = "Whammy bar", .widget = kCombo, .choices = kWhammies, .shown_when = kAsGuitar,
     .about = "Stick or trigger for the whammy bar during sustained notes. Ignored if also bound "
              "to a fret or strum."},
    // Keyboard keys, a page of Controllers': the keys the SDK's keyboard driver
    // presses a pad's buttons with
    {.cvar = "keybind_a", .category = kKeyboardKeys, .section = "Playing",
     .label = "A button (green fret)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_b", .category = kKeyboardKeys, .section = "Playing",
     .label = "B button (red fret)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_y", .category = kKeyboardKeys, .section = "Playing",
     .label = "Y button (yellow fret)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_x", .category = kKeyboardKeys, .section = "Playing",
     .label = "X button (blue fret)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_left_shoulder", .category = kKeyboardKeys, .section = "Playing",
     .label = "Left bumper (orange fret)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_dpad_up", .category = kKeyboardKeys, .section = "Playing",
     .label = "D-pad up (strum)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_dpad_down", .category = kKeyboardKeys, .section = "Playing",
     .label = "D-pad down (strum)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_start", .category = kKeyboardKeys, .section = "Playing",
     .label = "Start (pause)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_back", .category = kKeyboardKeys, .section = "Playing",
     .label = "Back (overdrive)", .widget = kKeyList, .shown_when = kWithKeyboard,
     .about = kKeyAbout},
    {.cvar = "keybind_dpad_left", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "D-pad left", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_dpad_right", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "D-pad right", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_right_shoulder", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Right bumper", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_left_trigger", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Left trigger", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_right_trigger", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Right trigger", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_lstick_up", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Left stick up", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_lstick_down", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Left stick down", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_lstick_left", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Left stick left", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_lstick_right", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Left stick right", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_lstick_press", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Left stick click", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_rstick_up", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Right stick up", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_rstick_down", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Right stick down", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_rstick_left", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Right stick left", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_rstick_right", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Right stick right", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_rstick_press", .category = kKeyboardKeys,
     .section = "Other buttons", .label = "Right stick click", .widget = kKeyList,
     .shown_when = kWithKeyboard, .about = kKeyAbout},
    {.cvar = "keybind_guide", .category = kKeyboardKeys, .section = "Other buttons",
     .label = "Guide button", .widget = kKeyList, .shown_when = kWithKeyboard, .about = kKeyAbout},
    // Controller delay, a page of Controllers'
    {.cvar = "joypad_lag", .category = kDelays, .section = "Controller delay",
     .label = "Controller delay", .widget = kJoypadLag, .unit = "ms",
     .about = "Extra input delay per controller type, for instruments that lag behind the rest. "
              "Leave blank for the game's default. Replaces Rock Band 3 Deluxe's Controller Input "
              "Offsets."},

    // Music Videos
    {.cvar = "music_videos", .category = kVideos, .section = "Playback", .label = "Music videos",
     .widget = kCheckbox,
     .about = "Plays a song's music video in video venues when available in the videos folder."},
    {.cvar = "music_video_venue_chance", .category = kVideos, .section = "Playback",
     .label = "Video frequency", .widget = kCombo, .choices = kVideoVenueChances,
     .shown_when = kWithMusicVideos,
     .about = "How often songs with a music video are placed in a video venue."},
    {.cvar = "music_video_hide_band", .category = kVideos, .section = "Playback",
     .label = "Hide band", .widget = kCheckbox, .shown_when = kWithMusicVideos,
     .about = "Hides the band while a music video plays, showing only the video behind the tracks."},
    {.cvar = "music_video_song_marks", .category = kVideos, .section = "Playback",
     .label = "Mark songs with videos", .widget = kCheckbox, .shown_when = kWithMusicVideos,
     .about = "Shows a video icon next to songs that have a music video in the song list."},
    {.cvar = "music_video_as_is", .category = kVideos, .section = "Playback",
     .label = "Venue filters on videos", .widget = kCombo, .choices = kOnWhenFalse,
     .shown_when = kWithMusicVideos,
     .about = "Applies the video venue's color filter, grain, and glow over videos. When off, "
              "shows the video clean."},
    {.cvar = "music_video_fit", .category = kVideos, .section = "Playback", .label = "Video shape",
     .widget = kCombo, .choices = kVideoFits, .shown_when = kWithMusicVideos,
     .about = "How non-16:9 videos are fitted to the screen."},
    {.cvar = "music_video_auto_sync", .category = kVideos, .section = "Playback",
     .label = "Auto-sync videos", .widget = kCheckbox, .shown_when = kWithMusicVideos,
     .about = "Matches each video's audio against the song when picked and saves confident "
              "offsets automatically."},
    {.cvar = "music_video_full_rate", .category = kVideos, .section = "Playback",
     .label = "Full-rate videos and visualizers", .widget = kCheckbox,
     .shown_when = kWithVideosOrVisualizers,
     .about = "Renders the venue every frame during videos and visualizers for smooth 60 fps "
              "playback (about twice the GPU cost). When off, runs at 24 or 30 fps."},
    {.cvar = "music_videos_folder", .category = kVideos, .section = "Playback",
     .label = "Videos folder", .widget = kPath, .about = "Folder where music videos are stored."},
    {.cvar = "visualizers", .category = kVideos, .section = "Visualizers", .label = "Visualizers",
     .widget = kCheckbox,
     .about = "Shows an audio-reactive visualizer in video venues for songs without a video, "
              "driven by beats, instruments, album art, and stage lights."},
    {.cvar = "visualizer_venue_chance", .category = kVideos, .section = "Visualizers",
     .label = "Visualizer frequency", .widget = kCombo, .choices = kVideoVenueChances,
     .shown_when = kWithVisualizers,
     .about = "How often songs without a selected music video play in a visualizer venue."},
    {.cvar = "visualizer_style", .category = kVideos, .section = "Visualizers", .label = "Style",
     .widget = kCombo, .choices = kVisualizerStyles, .shown_when = kWithVisualizers,
     .about = "Visualizer look. Press the visualizer style key during a song to cycle and save "
              "a style for that song."},
    {.cvar = "visualizer_presets_folder", .category = kVideos, .section = "Visualizers",
     .label = "MilkDrop presets folder", .widget = kPath, .shown_when = kWithVisualizers,
     .about = "Folder containing MilkDrop presets (.milk files) for the MilkDrop style. "
              "Unzipped preset packs like Cream of the Crop work directly."},
    {.cvar = "visualizer_hide_band", .category = kVideos, .section = "Visualizers",
     .label = "Hide band in visualizers", .widget = kCheckbox,
     .shown_when = kWithVisualizers,
     .about = "Hides the band while a visualizer plays. Auto style adapts to whether the band is "
              "shown."},
    {.cvar = "visualizer_intensity", .category = kVideos, .section = "Visualizers",
     .label = "Intensity", .widget = kCombo, .choices = kVisualizerIntensities,
     .shown_when = kWithVisualizers,
     .about = "How much visualizers move and brighten."},
    {.cvar = "visualizer_no_flashing", .category = kVideos, .section = "Visualizers",
     .label = "No flashing", .widget = kCheckbox, .shown_when = kWithVisualizers,
     .about = "Limits visualizer brightness spikes to 3 per second and disables venue strobes "
              "on visualizers."},
    {.cvar = "music_video_ytdlp_path", .category = kVideos, .section = "Finding videos",
     .label = "yt-dlp program", .widget = kText, .advanced = true,
     .about = "Path to yt-dlp for searching and downloading videos (github.com/yt-dlp/yt-dlp). "
              "Leave blank to find it on PATH."},
    {.cvar = "music_video_ytdlp_args", .category = kVideos, .section = "Finding videos",
     .label = "Extra yt-dlp options", .widget = kText, .advanced = true,
     .about = "Additional command-line flags passed to yt-dlp (e.g. --cookies-from-browser "
              "firefox for sign-in-gated videos)."},
    {.cvar = "music_video_max_height", .category = kVideos, .section = "Finding videos",
     .label = "Download quality", .widget = kCombo, .choices = kVideoHeights,
     .about = "Maximum video resolution to download. Higher resolutions use more storage and "
              "decoding power."},
    {.cvar = "music_video_prefer_60fps", .category = kVideos, .section = "Finding videos",
     .label = "Download 60 fps videos", .widget = kCheckbox,
     .about = "Prefers 60 fps uploads when available. When off, downloads 30 fps."},
    {.cvar = "music_video_auto_accept", .category = kVideos, .section = "Finding videos",
     .label = "Auto-download sure matches", .widget = kCheckbox,
     .about = "Downloads confident official matches automatically. When off, waits for you to "
              "pick from search results."},
    {.cvar = "music_video_keep_audio", .category = kVideos, .section = "Finding videos",
     .label = "Keep video audio", .widget = kCheckbox, .advanced = true,
     .about = "Keeps downloaded video audio for re-syncing later. When off, audio is deleted "
              "after syncing."},

    // Lights: the Stage Kits found follow (the Settings screen's)
    {.cvar = "stagekit_usb", .category = kLights, .section = "Stage Kits",
     .label = "USB Stage Kits", .widget = kCheckbox,
     .about = "Drives USB Stage Kits plugged into this PC."},
    {.cvar = "pico_discovery", .category = kLights, .section = "Stage Kits",
     .label = "Wireless Stage Kits", .widget = kCheckbox,
     .about = "Finds RB3E Dashboard wireless Stage Kits (Pico W) on your network and sends them "
              "lighting events. Turn off while running RB3E Dashboard."},
    {.cvar = "black_background_lights", .category = kLights, .section = "Stage Kits",
     .label = "Lights with Black Background", .widget = kCheckbox,
     .about = "Keeps venue lighting active for Stage Kits even with the Black Background "
              "modifier enabled."},
    {.cvar = "events_enabled", .category = kLights, .section = "RB3E events",
     .label = "Send RB3E events", .widget = kCombo, .choices = kSendEvents,
     .about = "Broadcasts RB3E events (song, score, lights) over the network. Auto sends when a "
              "wireless Stage Kit is found; On always sends for overlays and other apps."},
    {.cvar = "events_target", .category = kLights, .section = "RB3E events",
     .label = "Send to", .widget = kText, .shown_when = kWithEvents,
     .about = "Target address for events. 255.255.255.255 broadcasts to your local network."},
    {.cvar = "events_port", .category = kLights, .section = "RB3E events",
     .label = "Events port", .widget = kIntStepper, .range = kPorts, .shown_when = kWithEvents,
     .about = "UDP port that receives RB3E events."},
    {.cvar = "wifi_hotspot", .category = kLights, .section = "Wi-Fi hotspot",
     .label = "Wi-Fi hotspot", .widget = kCheckbox, .hotspot = true,
     .about = "Creates a local Wi-Fi network while band3 runs for wireless Stage Kits and "
              "phones. Its name and password appear in the Music Library. On Steam Deck, "
              "disconnects from other Wi-Fi until band3 exits."},
    {.cvar = "wifi_hotspot_name", .category = kLights, .section = "Wi-Fi hotspot",
     .label = "Network name", .widget = kText, .shown_when = kWithHotspot, .hotspot = true,
     .about = "Wi-Fi SSID configured on your Pico W Stage Kits."},
    {.cvar = "wifi_hotspot_password", .category = kLights, .section = "Wi-Fi hotspot",
     .label = "Password", .widget = kText, .shown_when = kWithHotspot, .hotspot = true,
     .about = "Hotspot password (8-63 characters). Displayed in plain text for kit setup and "
              "guest devices."},

    // Online
    {.cvar = "liveless", .category = kOnline, .section = "Online play", .label = "Play online",
     .widget = kCheckbox,
     .about = "Play online with other band3 and RB3Enhanced players without Xbox Live."},
    {.cvar = "liveless_rooms", .category = kOnline, .section = "Online play", .label = "Rooms",
     .widget = kCheckbox, .shown_when = kWithLiveless,
     .about = "Join friends using a room code via a Liveless Rooms server instead of typing IP "
              "addresses."},
    {.cvar = "liveless_rooms_server", .category = kOnline, .section = "Online play",
     .label = "Rooms server", .widget = kText, .shown_when = kWithRooms,
     .about = "Liveless Rooms server (default: rockband.idiosynchronic.com). Friends must use "
              "the same server. Logging in registers your profile name there."},
    {.cvar = "lan_play_announce", .category = kOnline, .section = "Online play",
     .label = "Show game on LAN", .widget = kCheckbox, .shown_when = kWithLiveless,
     .about = "Lists your open online band for other band3 instances on your local network so "
              "they can join without a code."},
    {.cvar = "lan_guest_audio", .category = kOnline, .section = "Online play",
     .label = "Play song audio in LAN games", .widget = kCheckbox,
     .shown_when = kWithLiveless,
     .about = "Plays song audio locally when joining a LAN game instead of relying on the host's "
              "speakers."},
    {.cvar = "liveless_port", .category = kOnline, .section = "Online play",
     .label = "Online play port", .widget = kIntStepper, .range = kGamePorts,
     .shown_when = kWithLiveless,
     .about = "Port used for online play (must be reachable by joining players). Change it to "
              "run a second band3 instance on the same PC."},
    {.cvar = "liveless_port_mapping", .category = kOnline, .section = "Online play",
     .label = "Auto-open router port (UPnP)", .widget = kCheckbox, .shown_when = kWithLiveless,
     .about = "Asks your router to forward the online play port while playing so internet "
              "players can connect without manual setup. Closes when you leave online."},
    // the fallback to Rooms, the LAN list and Discord: an address typed in
    {.cvar = "liveless_connect", .category = kOnline, .section = "Connect by address",
     .label = "Host address", .widget = kText, .shown_when = kWithLiveless,
     .about = "Address of the host to join (include :port if not 9103). Use 127.0.0.1 to host."},
    {.cvar = "liveless_external_ip", .category = kOnline, .section = "Connect by address",
     .label = "Public address", .widget = kText, .shown_when = kWithLiveless,
     .about = "Your public IP for internet players joining your game. Leave blank to use your "
              "local network address."},
    {.cvar = "gocentral", .category = kOnline, .section = "GoCentral",
     .label = "Leaderboards and battles", .widget = kCheckbox,
     .about = "Connects to a fan-run GoCentral server for leaderboards, battles, and shared "
              "setlists. Your profile name is your account."},
    {.cvar = "gocentral_address", .category = kOnline, .section = "GoCentral",
     .label = "GoCentral server", .widget = kText, .shown_when = kWithGoCentral,
     .about = "GoCentral server address (default: rockband.idiosynchronic.com)."},
    {.cvar = "gocentral_song_names", .category = kOnline, .section = "GoCentral",
     .label = "Send song names to GoCentral", .widget = kCheckbox, .shown_when = kWithGoCentral,
     .about = "Sends song title and artist alongside uploaded scores so GoCentral's status page "
              "can name DLC and custom songs. Nothing else is sent."},

    // Other Apps
    {.cvar = "http_enabled", .category = kOtherApps, .section = "Web song browser",
     .label = "Web song browser", .widget = kCheckbox,
     .about = "Browse your song library and pick songs from a phone or another PC on your "
              "network."},
    {.cvar = "http_port", .category = kOtherApps, .section = "Web song browser",
     .label = "Web page port", .widget = kIntStepper, .range = kPorts, .shown_when = kWithHttp,
     .about = "Port used to serve the web song browser."},
    {.cvar = "http_rhythmverse", .category = kOtherApps, .section = "Web song browser",
     .label = "RhythmVerse downloads", .widget = kCheckbox, .shown_when = kWithHttp,
     .about = "Search and download custom songs from RhythmVerse via the web page into your "
              "first song folder. Added without restarting."},
    {.cvar = "http_qr_code", .category = kOtherApps, .section = "Web song browser",
     .label = "QR code in Music Library", .widget = kCheckbox, .shown_when = kWithHttp,
     .about = "Displays a QR code at the top of the Music Library so phones can scan to open "
              "the web page."},
    {.cvar = "http_address", .category = kOtherApps, .section = "Web song browser",
     .label = "Web access", .widget = kComboText, .choices = kHttpAddresses,
     .shown_when = kWithHttp,
     .about = "Allow any device on your network or only this PC."},
    {.cvar = "http_allow_scripts", .category = kOtherApps, .section = "Web song browser",
     .label = "Allow web scripts", .widget = kCheckbox, .shown_when = kWithHttp,
     .advanced = true, .note = "Only enable on a trusted network",
     .about = "Lets the web page run in-game scripts. Anyone on your network can run scripts "
              "while enabled."},
    {.cvar = "http_allow_cors", .category = kOtherApps, .section = "Web song browser",
     .label = "Other sites (CORS)", .widget = kCheckbox, .shown_when = kWithHttp, .advanced = true,
     .about = "Allows external web pages to call the web song browser's API (CORS)."},
    {.cvar = "discord_enabled", .category = kOtherApps, .section = "Discord",
     .label = "Discord status", .widget = kCheckbox,
     .about = "Shows the current song on your Discord profile (requires the Discord app)."},
    {.cvar = "discord_join", .category = kOtherApps, .section = "Discord",
     .label = "Allow Discord join requests", .widget = kCheckbox, .shown_when = kWithDiscord,
     .about = "Shows Ask to Join on your Discord profile so friends can join your band3 game. "
              "Requires Play online (Online) and a reachable online play port."},
    {.cvar = "requests_enabled", .category = kOtherApps, .section = "Discord",
     .label = "Discord song requests", .widget = kCheckbox,
     .about = "Downloads songs requested on your Discord server via a band3-bot on your network. "
              "Nothing downloads until paired below."},
    {.cvar = "requests_server", .category = kOtherApps, .section = "Discord",
     .label = "Request bot address", .widget = kText, .shown_when = kWithRequests,
     .about = "Address of the paired bot (set automatically when pairing, or enter "
              "http://host:port if discovery can't reach it)."},
    {.cvar = "requests_share_library", .category = kOtherApps, .section = "Discord",
     .label = "Share song list", .widget = kCheckbox, .shown_when = kWithRequests,
     .about = "Sends your song list and album art to the paired bot so its browse page shows "
              "what you already have."},
    {.cvar = "requests_token", .category = kOtherApps, .section = "Discord",
     .label = "Request bot token", .widget = kNone, .saved_by_band3 = true},
    {.cvar = "requests_bot_id", .category = kOtherApps, .section = "Discord",
     .label = "Request bot ID", .widget = kNone, .saved_by_band3 = true},
    {.cvar = "requests_game_id", .category = kOtherApps, .section = "Discord",
     .label = "Request game ID", .widget = kNone, .saved_by_band3 = true},
    {.cvar = "lastfm_enabled", .category = kOtherApps, .section = "Scrobbling",
     .label = "Last.fm", .widget = kCheckbox,
     .about = "Scrobbles played songs to Last.fm. Sign in below to connect your account."},
    {.cvar = "lastfm_session", .category = kOtherApps, .section = "Scrobbling",
     .label = "Last.fm account", .widget = kLastfmAccount, .shown_when = kWithLastfm,
     .companion = "lastfm_user",
     .about = "Select to sign in via your browser. Once authorized, shows your account name. "
              "Select again to sign out."},
    {.cvar = "lastfm_user", .category = kOtherApps, .section = "Scrobbling",
     .label = "Last.fm user", .widget = kNone},
    {.cvar = "listenbrainz_enabled", .category = kOtherApps, .section = "Scrobbling",
     .label = "ListenBrainz", .widget = kCheckbox,
     .about = "Submits played songs to ListenBrainz."},
    {.cvar = "listenbrainz_token", .category = kOtherApps, .section = "Scrobbling",
     .label = "ListenBrainz token", .widget = kPassword, .shown_when = kWithListenBrainz,
     .about = "Your user token from listenbrainz.org/settings. Use Check token below to verify it."},
    {.cvar = "ha_mqtt_host", .category = kOtherApps, .section = "Home Assistant",
     .label = "MQTT broker", .widget = kText,
     .about = "Home Assistant MQTT broker address. When set, reports current song, score, and "
              "screen state."},
    {.cvar = "ha_mqtt_port", .category = kOtherApps, .section = "Home Assistant",
     .label = "MQTT port", .widget = kIntStepper, .range = kPorts, .shown_when = kWithHaBroker,
     .about = "MQTT broker port (default: 1883)."},
    {.cvar = "ha_mqtt_username", .category = kOtherApps, .section = "Home Assistant",
     .label = "MQTT username", .widget = kText, .shown_when = kWithHaBroker,
     .about = "Broker username. Leave blank to connect anonymously."},
    {.cvar = "ha_mqtt_password", .category = kOtherApps, .section = "Home Assistant",
     .label = "MQTT password", .widget = kPassword, .shown_when = kWithHaBroker,
     .about = "Broker password (sent only when a username is set)."},
    {.cvar = "ha_discovery_prefix", .category = kOtherApps, .section = "Home Assistant",
     .label = "Discovery prefix", .widget = kText, .shown_when = kWithHaBroker,
     .about = "Home Assistant MQTT discovery prefix (default: homeassistant)."},
    {.cvar = "ha_stagekit", .category = kOtherApps, .section = "Home Assistant",
     .label = "Stage Kit lights", .widget = kCheckbox, .shown_when = kWithHaBroker,
     .about = "Publishes Stage Kit lights, strobe, and fog to Home Assistant. Exclude these from "
              "the recorder since they update many times per second."},
    {.cvar = "ha_commands", .category = kOtherApps, .section = "Home Assistant",
     .label = "Allow Home Assistant control", .widget = kCheckbox,
     .shown_when = kWithHaBroker,
     .about = "Lets Home Assistant pause/resume, pick songs, force venues, and adjust volume. "
              "When off, band3 is read-only."},
    {.cvar = "ha_commands_quit", .category = kOtherApps, .section = "Home Assistant",
     .label = "Allow quitting band3", .widget = kCheckbox, .shown_when = kWithHaCommands,
     .about = "Also lets Home Assistant close band3, even mid-song."},
    {.cvar = "ha_webhook_url", .category = kOtherApps, .section = "Home Assistant",
     .label = "Webhook URL", .widget = kText,
     .about = "Home Assistant webhook called on song start, end, and change (matching RB3E "
              "Dashboard)."},
    {.cvar = "rb3e_mode", .category = kOtherApps, .section = "RB3Enhanced", .label = "RB3E mode",
     .widget = kCheckbox, .advanced = true,
     .about = "Reports RB3Enhanced as active to game scripts so Rock Band 3 Deluxe enables its "
              "RB3E features."},
};

constexpr SettingsPage kPages[] = {
    {.page = kVr, .parent = kDisplay, .section = "Other screens",
     .label = "VR headset (experimental)",
     .about = "Play in a VR headset via SteamVR: viewpoint, window width, and eye resolution.",
     .shows = "vr"},
    {.page = kCrt, .parent = kDisplay, .section = "Other screens", .label = "CRT TV (MiSTer)",
     .about = "Play on a CRT TV via a MiSTer running Groovy_MiSTer: address, video standard, and "
              "picture geometry.",
     .shows = "crt_output"},
    {.page = kSongMix, .parent = kAudio, .section = "Output", .label = "Song mix",
     .about = "Adjust volume levels for each part of a song's recording: drums, bass, guitar, "
              "keys, vocals, and backing."},
    {.page = kGamepadButtons, .parent = kControllers, .section = "Gamepad as a guitar",
     .label = "Gamepad buttons",
     .about = "Fret, strum, and whammy bindings when using a gamepad as a guitar."},
    {.page = kKeyboardKeys, .parent = kControllers, .section = "Keyboard",
     .label = "Keyboard keys",
     .about = "Keyboard bindings for each controller button."},
    {.page = kDelays, .parent = kControllers, .section = "Instruments",
     .label = "Controller delay",
     .about = "Extra input delay per controller type, for instruments that lag behind the rest."},
    {.page = kLightsTest, .parent = kLights, .section = "Stage Kits", .label = "Test lights",
     .about = "Test each color, strobe, and fog on connected Stage Kits."},
    {.page = kDeveloper, .parent = kAdvanced, .section = "More", .label = "Developer settings",
     .about = "Internal band3 settings by their band3.toml names.",
     .warning_title = "INTERNAL BAND3 SETTINGS",
     .warning = "For testing and troubleshooting band3. Some options can break video, audio, or "
                "controls. Use Reset to restore a setting."},
    {.page = kSdk, .parent = kAdvanced, .section = "More", .label = "SDK settings",
     .about = "Low-level recompiler settings and key binds. Saves only what you change.",
     .warning_title = "SDK SETTINGS",
     .warning = "Low-level recompiler settings for testing and troubleshooting. Some options can "
                "prevent startup or break video or audio. Use Reset to restore a setting."},
};

// the controller types band3's instruments reach the game as
// (JoypadTypeName, Input/pro_instrument_status.cpp)
constexpr LagType kLagTypes[] = {
    {5, "Guitar"},
    {6, "RB2 guitar"},
    {29, "Core guitar"},
    {8, "Drums"},
    {9, "RB2 drums"},
    {33, "MIDI Pro Adapter drums"},
    {30, "Pro guitar (Mustang)"},
    {31, "Pro guitar (Squier)"},
    {32, "MIDI Pro Adapter keyboard"},
    {34, "Keytar"},
};

std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

// joypad_lag's numbers: whole ones without a point
std::string FormatMs(float ms) {
    char buffer[64];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), ms);
    return ec == std::errc() ? std::string(buffer, end) : std::to_string(ms);
}

// an entry's type, if it's an entry joypad_lag reads
std::optional<uint32_t> LagEntryType(std::string_view entry) {
    input::JoypadLagOverrides overrides{};
    if (!input::ParseJoypadLagOverrides(entry, overrides).empty()) return std::nullopt;
    const std::string_view number = Trim(entry.substr(0, entry.find('=')));
    uint32_t type = 0;
    const auto [end, ec] = std::from_chars(number.data(), number.data() + number.size(), type);
    if (ec != std::errc() || end != number.data() + number.size()) return std::nullopt;
    return type;
}

bool InRange(const CvarFacts& facts, double value) {
    return (!facts.min || value >= *facts.min) && (!facts.max || value <= *facts.max);
}

// whether the cvar would take `value` (SetFlagByName's checks, as far as they're known here)
bool Takes(const CvarFacts& facts, std::string_view value) {
    switch (facts.type) {
    case ValueType::kBool: return true;
    case ValueType::kInt: {
        const auto v = AsInt(value);
        if (!v || !InRange(facts, static_cast<double>(*v))) return false;
        break;
    }
    case ValueType::kFloat: {
        const auto v = AsFloat(value);
        if (!v || !InRange(facts, *v)) return false;
        break;
    }
    case ValueType::kString: break;
    }
    return facts.allowed.empty() || std::ranges::find(facts.allowed, value) != facts.allowed.end();
}

}

std::span<const Category> Categories() {
    static constexpr Category kOrder[] = {
        Category::kGame,     Category::kGameplay, Category::kDisplay,     Category::kGraphics,
        Category::kAudio,    Category::kControllers, Category::kVideos,  Category::kLights,
        Category::kOnline,   Category::kOtherApps, Category::kImport,     Category::kAdvanced,
    };
    return kOrder;
}

std::span<const SettingsPage> SettingsPages() { return kPages; }

const SettingsPage* FindSettingsPage(Category category) {
    const auto it = std::ranges::find(kPages, category, &SettingsPage::page);
    return it == std::end(kPages) ? nullptr : &*it;
}

Category ParentOf(Category category) {
    const SettingsPage* page = FindSettingsPage(category);
    return page ? page->parent : category;
}

std::string_view CategoryName(Category category) {
    switch (category) {
    case Category::kGame: return "Game";
    case Category::kGameplay: return "Gameplay";
    case Category::kDisplay: return "Display";
    case Category::kGraphics: return "Graphics";
    case Category::kAudio: return "Audio";
    case Category::kControllers: return "Controllers";
    case Category::kVideos: return "Music Videos";
    case Category::kLights: return "Lights";
    case Category::kOnline: return "Online";
    case Category::kOtherApps: return "Other Apps";
    case Category::kImport: return "Content Import";
    case Category::kAdvanced: return "Advanced";
    case Category::kVr: return "VR headset";
    case Category::kCrt: return "CRT TV";
    case Category::kSongMix: return "Song mix";
    case Category::kGamepadButtons: return "Gamepad buttons";
    case Category::kKeyboardKeys: return "Keyboard keys";
    case Category::kDelays: return "Controller delay";
    case Category::kLightsTest: return "Test lights";
    case Category::kDeveloper: return "Developer settings";
    case Category::kSdk: return "SDK settings";
    }
    return "";
}

std::string_view CategoryAbout(Category category) {
    switch (category) {
    case Category::kGame:
        return "Game and song folders, profiles, startup options, movies, and party mode.";
    case Category::kGameplay:
        return "Speed, timing, unlocks, venues, shared parts, and custom chart features.";
    case Category::kDisplay:
        return "Monitor, window mode, frame pacing, FPS counter, VR headsets, and CRT TVs.";
    case Category::kGraphics:
        return "Renderer, resolution, anti-aliasing, shadows, and visual effects.";
    case Category::kAudio:
        return "Volume, audio latency, in-game sounds, and microphones.";
    case Category::kControllers:
        return "Gamepad, guitar, keyboard, and MIDI setup, controller delays, and menu controls.";
    case Category::kVideos:
        return "Music videos and visualizers behind the band, plus video downloading.";
    case Category::kLights:
        return "USB and wireless Stage Kits, RB3E events, Wi-Fi hotspot, and light tests.";
    case Category::kOnline:
        return "Online play, LAN discovery, Rooms, and GoCentral leaderboards.";
    case Category::kOtherApps:
        return "Web song browser, Discord, scrobbling, and Home Assistant.";
    case Category::kImport:
        return "Import songs, venues, characters, and more from your Xbox 360 discs.";
    case Category::kAdvanced:
        return "Options most players never need, grouped by category. Defaults suit nearly everyone.";
    case Category::kVr:
        return "Play in a VR headset via SteamVR: viewpoint, window width, and eye resolution.";
    case Category::kCrt:
        return "Play on a CRT TV via a MiSTer running the Groovy_MiSTer core.";
    case Category::kSongMix:
        return "Adjust volume levels for each part of a song's recording.";
    case Category::kGamepadButtons:
        return "Fret, strum, and whammy bindings when using a gamepad as a guitar. Menus stay unchanged.";
    case Category::kKeyboardKeys:
        return "Keyboard bindings for each controller button.";
    case Category::kDelays:
        return "Extra input delay per controller type. Replaces Rock Band 3 Deluxe's Controller Input Offsets.";
    case Category::kLightsTest:
        return "Test Stage Kit colors, strobe, and fog directly.";
    case Category::kDeveloper:
        return "Internal band3 settings by their band3.toml names, for testing and troubleshooting. "
               "Some can break video, audio, or controls. Use Reset to restore a setting.";
    case Category::kSdk:
        return "Low-level recompiler settings for testing and troubleshooting. Some can prevent "
               "startup or break video or audio. Use Reset to restore a setting.";
    }
    return "";
}

std::span<const Setting> SettingTable() { return kSettings; }

const Setting* FindSetting(std::span<const Setting> table, std::string_view cvar) {
    const auto it = std::ranges::find(table, cvar, &Setting::cvar);
    return it == table.end() ? nullptr : &*it;
}

std::vector<std::string_view> SectionsOf(std::span<const Setting> table, Category category) {
    std::vector<std::string_view> sections;
    for (const auto& s : table) {
        const std::string_view section = SectionOf(s);
        if (PageOf(s) == category && std::ranges::find(sections, section) == sections.end()) {
            sections.push_back(section);
        }
    }
    return sections;
}

std::string_view SectionOf(const Setting& setting) {
    return setting.advanced ? CategoryName(setting.category) : setting.section;
}

std::vector<std::string_view> CvarsOf(const Setting& setting) {
    std::vector<std::string_view> out{setting.cvar};
    if (!setting.companion.empty()) out.push_back(setting.companion);
    if (!setting.companion2.empty()) out.push_back(setting.companion2);
    return out;
}

std::string LowestLatencyCap(double display_hz) {
    constexpr int kMax = 240;  // frame_cap's highest (frame_pacing.h's ParseFrameCap)
    const int hz = static_cast<int>(std::lround(display_hz));
    if (hz <= 0 || hz >= kMax) return std::to_string(kMax);
    return std::to_string(hz * (kMax / hz));
}

bool LowestLatencyPacingOff(double display_hz) {
    const std::string cap = LowestLatencyCap(display_hz);
    return pacing::PacePublishing(pacing::FrameCapMode::kFixed, std::stod(cap), display_hz);
}

bool AsBool(std::string_view value) {
    // rex::string::from_string<bool>
    return value == "true" || value == "1" || value == "yes";
}

std::optional<int64_t> AsInt(std::string_view value) {
    int64_t v = 0;
    const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), v);
    if (ec != std::errc()) return std::nullopt;
    return v;
}

std::optional<double> AsFloat(std::string_view value) {
    double v = 0;
    const auto [end, ec] = band3::FromChars(value.data(), value.data() + value.size(), v);
    if (ec != std::errc() || end != value.data() + value.size()) return std::nullopt;
    return v;
}

bool SameValue(ValueType type, std::string_view a, std::string_view b) {
    switch (type) {
    case ValueType::kBool: return AsBool(a) == AsBool(b);
    case ValueType::kInt: {
        const auto x = AsInt(a);
        const auto y = AsInt(b);
        if (x && y) return *x == *y;
        break;
    }
    case ValueType::kFloat: {
        const auto x = AsFloat(a);
        const auto y = AsFloat(b);
        if (x && y) {
            // the cvars print six decimals (std::to_string)
            const double scale = std::max({1.0, std::fabs(*x), std::fabs(*y)});
            return std::fabs(*x - *y) <= 1e-6 * scale;
        }
        break;
    }
    case ValueType::kString: break;
    }
    return a == b;
}

std::string PathForConfig(std::string_view value, const std::filesystem::path& anchor) {
    if (Trim(value).empty()) return {};
    std::filesystem::path path = paths::Resolve(Trim(value), anchor).lexically_normal();
    // "songs/" is the folder songs
    if (!path.has_filename() && path.has_relative_path()) path = path.parent_path();
    const std::filesystem::path relative = path.lexically_relative(anchor.lexically_normal());
    if (!relative.empty() && *relative.begin() != "..") return Utf8(relative);
    return Utf8(path);
}

std::string FolderListForConfig(std::string_view value, const std::filesystem::path& anchor) {
    std::string out;
    for (const auto& folder : paths::SplitList(value)) {
        if (!out.empty()) out += '|';
        out += PathForConfig(folder, anchor);
    }
    return out;
}

std::string JoinMicSlots(std::span<const std::string> slots) {
    size_t count = slots.size();
    while (count > 0 && Trim(slots[count - 1]).empty()) count--;
    std::string out;
    for (size_t i = 0; i < count; i++) {
        if (i > 0) out += ',';
        out += Trim(slots[i]);
    }
    return out;
}

std::span<const LagType> LagEditorTypes() { return kLagTypes; }

std::optional<float> LagFor(std::string_view text, uint32_t type) {
    input::JoypadLagOverrides overrides{};
    input::ParseJoypadLagOverrides(text, overrides);
    if (type >= overrides.size() || !overrides[type]) return std::nullopt;
    return overrides[type]->game;
}

std::string WithLag(std::string_view text, uint32_t type, std::optional<float> ms) {
    std::vector<std::string> entries;
    while (!text.empty()) {
        const size_t comma = text.find(',');
        const std::string_view entry = Trim(text.substr(0, comma));
        text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
        if (!entry.empty()) entries.emplace_back(entry);
    }

    // the last entry for the type is the one the game reads
    std::optional<size_t> found;
    for (size_t i = 0; i < entries.size(); i++) {
        if (LagEntryType(entries[i]) == type) found = i;
    }
    const std::string game = ms ? FormatMs(*ms) : std::string();
    if (!found) {
        if (ms) entries.push_back(std::to_string(type) + "=" + game);
    } else {
        std::string& entry = entries[*found];
        const size_t equals = entry.find('=');
        const std::string_view values = std::string_view(entry).substr(equals + 1);
        const size_t slash = values.find('/');
        // the video and audio parts, as they were
        const std::string rest =
            slash == std::string_view::npos ? std::string() : std::string(values.substr(slash));
        bool rest_blank = true;
        for (char c : rest) {
            if (c != '/' && c != ' ') rest_blank = false;
        }
        if (!ms && rest_blank) {
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(*found));
        } else {
            entry = std::string(Trim(std::string_view(entry).substr(0, equals))) + "=" + game + rest;
        }
    }

    std::string out;
    for (const auto& entry : entries) {
        if (!out.empty()) out += ',';
        out += entry;
    }
    return out;
}

PageFeatures FeaturesFor(Where where) {
    switch (where) {
    case Where::kLauncher: return {};
    case Where::kInGame:
        return {.device_tester = false, .mic_meters = false, .next_start_notes = true};
    }
    return {};
}

const char* LockReason(Lock lock) {
    switch (lock) {
    case Lock::kCommandLine: return "Set on the command line";
    case Lock::kEnvironment: return "Set by an environment variable";
    case Lock::kNone: break;
    }
    return "";
}

SettingsModel::SettingsModel(std::span<const Setting> table, Environment env, CvarStore& store)
    : table_(table), env_(std::move(env)), store_(store) {
    if (const CvarFacts* facts = Facts(kShowLauncher); facts && facts->exists) {
        const bool on = AsBool(Value(kShowLauncher));
        show_at_startup_ = IsLocked(kShowLauncher) ? on : on && facts->from_config;
    }
    for (const auto& s : table_) {
        if (IsSdkRow(s)) opened_[std::string(s.cvar)] = Value(s.cvar);
    }
    MarkSaved();
}

bool SettingsModel::AtOpen(std::string_view cvar) const {
    const auto it = opened_.find(cvar);
    return it != opened_.end() && Same(cvar, Value(cvar), it->second);
}

const Setting* SettingsModel::Find(std::string_view cvar) const {
    return FindSetting(table_, cvar);
}

const CvarFacts* SettingsModel::Facts(std::string_view cvar) const {
    const auto it = env_.cvars.find(cvar);
    return it == env_.cvars.end() ? nullptr : &it->second;
}

std::string_view SettingsModel::Description(std::string_view cvar) const {
    const CvarFacts* facts = Facts(cvar);
    return facts ? std::string_view(facts->description) : std::string_view();
}

bool SettingsModel::Available(const Setting& setting) const {
    const CvarFacts* facts = Facts(setting.cvar);
    if (!facts || !facts->exists) return false;
    return !setting.windows_only || env_.windows;
}

bool SettingsModel::Visible(const Setting& setting) const {
    if (!Available(setting) || setting.widget == Widget::kNone) return false;
    if (setting.deck_only && !env_.steam_deck) return false;
    if (setting.linux_only && env_.windows) return false;
    if (setting.deluxe_only && !env_.deluxe) return false;
    // a Deck running Linux, or Windows not on a Deck (not through Proton)
    if (setting.hotspot && env_.windows == env_.steam_deck) return false;
    if (!ForRenderer(setting.renderers)) return false;
    // changed, it stays, to be put back
    if (!HasImported(setting.imported) && !IsChanged(setting.cvar)) return false;
    if (setting.shown_when.cvar.empty()) return true;
    auto matches = [&](std::string_view cvar) {
        const CvarFacts* facts = Facts(cvar);
        if (!facts || !facts->exists) return true;
        // the row that controls it hidden hides it too (Rooms' server, with online play off)
        if (const Setting* controller = Find(cvar);
            controller && controller != &setting && !Visible(*controller)) {
            return false;
        }
        if (setting.shown_when.not_empty) return !Value(cvar).empty();
        return SameValue(facts->type, Value(cvar), setting.shown_when.value) !=
               setting.shown_when.unless;
    };
    if (matches(setting.shown_when.cvar)) return true;
    return !setting.shown_when.or_cvar.empty() && matches(setting.shown_when.or_cvar);
}

bool SettingsModel::HasImported(Imported what) const {
    if (what == Imported::kNone) return true;
    const imported_content::Found found = ImportedContent();
    switch (what) {
    case Imported::kVenues: return found.rb1_venues + found.rb2_venues > 0;
    case Imported::kSounds: return found.classic_sounds;
    case Imported::kMovies: return found.rb1_movies + found.rb2_movies > 0;
    case Imported::kMoviesOrDeluxe: return env_.deluxe || found.rb1_movies + found.rb2_movies > 0;
    case Imported::kNone: break;
    }
    return true;
}

std::string SettingsModel::Label(const Setting& setting) const {
    // a row for one renderer, with both running
    const bool one_renderer = setting.renderers == (kForNative | kForBoth) ||
                              setting.renderers == (kForEmulated | kForBoth);
    if (!one_renderer || !ForRenderer(kForBoth) || ForRenderer(kForNative | kForEmulated)) {
        return std::string(setting.label);
    }
    const bool twin = std::ranges::any_of(table_, [&](const Setting& other) {
        return &other != &setting && PageOf(other) == PageOf(setting) &&
               other.label == setting.label && other.renderers != setting.renderers;
    });
    if (!twin) return std::string(setting.label);
    return std::string(setting.label) +
           (setting.renderers & kForNative ? " (native)" : " (emulated)");
}

int SettingsModel::ChangedIn(Category category) const {
    int count = 0;
    for (const Setting& s : table_) {
        if (PageOf(s) == category && Visible(s) && IsChanged(s.cvar)) count++;
    }
    for (const SettingsPage& page : kPages) {
        if (page.parent == category && page.page != Category::kSdk) count += ChangedIn(page.page);
    }
    return count;
}

bool SettingsModel::ForRenderer(uint8_t renderers) const {
    if (renderers == kForAnyRenderer) return true;
    const CvarFacts* facts = Facts("renderer");
    // a value it wouldn't take (nothing sets one) shows everything
    const auto mode =
        facts && facts->exists ? render::ParseRenderer(Value("renderer")) : std::nullopt;
    if (!mode) return true;
    switch (*mode) {
    case render::RendererMode::kNative: return renderers & kForNative;
    case render::RendererMode::kEmulated: return renderers & kForEmulated;
    case render::RendererMode::kBoth: return renderers & kForBoth;
    }
    return true;
}

bool SettingsModel::Offered(const Choice& choice) const {
    return !choice.unlisted && (!choice.windows_only || env_.windows) &&
           HasImported(choice.imported);
}

PairValues SplitPair(std::string_view choice) {
    PairValues out{kAnyValue, kAnyValue, kAnyValue};
    for (std::string_view* part : {&out.value, &out.companion, &out.companion2}) {
        const size_t bar = choice.find('|');
        *part = choice.substr(0, bar);
        if (bar == std::string_view::npos) break;
        choice.remove_prefix(bar + 1);
    }
    return out;
}

namespace {

// the index of the first choice `value_of` each of the row's settings matches, or -1
template <typename ValueOf>
int MatchPair(const SettingsModel& model, const Setting& setting, ValueOf&& value_of) {
    const auto matches = [&](std::string_view cvar, std::string_view want) {
        if (want == kAnyValue || cvar.empty()) return true;
        const CvarFacts* facts = model.Facts(cvar);
        return SameValue(facts ? facts->type : ValueType::kString, value_of(cvar), want);
    };
    for (size_t i = 0; i < setting.choices.size(); i++) {
        const PairValues pair = SplitPair(setting.choices[i].value);
        if (matches(setting.cvar, pair.value) && matches(setting.companion, pair.companion) &&
            matches(setting.companion2, pair.companion2)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}

int SettingsModel::PairIndex(const Setting& setting) const {
    return MatchPair(*this, setting, [this](std::string_view cvar) { return Value(cvar); });
}

int SettingsModel::DefaultPairIndex(const Setting& setting) const {
    return MatchPair(*this, setting, [this](std::string_view cvar) { return EffectiveDefault(cvar); });
}

std::string SettingsModel::PairValue(const Setting& setting) const {
    std::string out;
    for (const std::string_view cvar : CvarsOf(setting)) {
        if (!out.empty()) out += '|';
        out += Value(cvar);
    }
    return out;
}

bool SettingsModel::SetPair(const Setting& setting, std::string_view choice) {
    const PairValues pair = SplitPair(choice);
    bool ok = true;
    const auto set = [&](std::string_view cvar, std::string_view want) {
        if (want == kAnyValue || cvar.empty()) return;
        const CvarFacts* facts = Facts(cvar);
        if (SameValue(facts ? facts->type : ValueType::kString, Value(cvar), want)) return;
        ok = Set(cvar, want) && ok;
    };
    set(setting.companion2, pair.companion2);
    set(setting.companion, pair.companion);
    set(setting.cvar, pair.value);
    return ok;
}

std::optional<std::string> SettingsModel::SectionNote(Category category,
                                                      std::string_view section) const {
    // the game's calibration takes up what lag is left, as long as it doesn't change
    if (category == Category::kDisplay && section == "Smoothness") {
        return "Recalibrate in the game's Options after changing these so hit timing matches your "
               "new delay.";
    }
    // the emulated GPU's own settings are the plugin's, there only once it runs
    if (category == Category::kGraphics && section == "Quality" && !env_.emulated_gpu_running &&
        ForRenderer(kWithEmulatedGpu)) {
        return env_.in_game
                   ? "Emulated GPU settings (render scale, anti-aliasing, texture filtering, "
                     "VSync) appear once band3 runs with it. The new renderer applies at the next "
                     "start."
                   : "Emulated GPU settings (render scale, anti-aliasing, texture filtering, "
                     "VSync) appear once band3 runs with it. Play restarts band3 for the new "
                     "renderer.";
    }
    // the tries act on the kits at once, and none of them is a setting
    if (category == Category::kLightsTest) {
        return "These test connected kits right away and aren't saved.";
    }
    // the game has its folders: the game data, the user data and the songs
    if (env_.in_game && category == Category::kGame && section == "Game files") {
        return "Game files are loaded at startup; change them from the launcher.";
    }
    if (env_.in_game && category == Category::kGame && section == "Folders") {
        return "Folders are loaded at startup; change them from the launcher. New songs added to "
               "them appear on the next launch.";
    }
    // the settings that play Rock Band 1/2 content: what of it the game folders have
    if ((category == Category::kGameplay && section == "Venue") ||
        (category == Category::kGame && section == "Movies") ||
        (category == Category::kAudio && section == "Sounds")) {
        // missing content is only worth noting if the player actually picked an imported option
        if (section == "Venue" && !HasImported(Imported::kVenues)) {
            const std::string venue = Value("forced_venue");
            if (venue != "theater" && venue != "rb1" && venue != "rb2") return std::nullopt;
        }
        if (section == "Movies" && !HasImported(Imported::kMovies)) {
            const auto picked = [&](std::string_view cvar) {
                const std::string movie = Value(cvar);
                return movie == "rb1" || movie == "rb2";
            };
            if (!picked("intro_movie") && !picked("credits_movie")) return std::nullopt;
        }
        // none for a section whose rows wait for the content
        const bool shown = std::ranges::any_of(table_, [&](const Setting& s) {
            return PageOf(s) == category && s.section == section && Visible(s);
        });
        return shown ? imported_content::Note(section, ImportedContent()) : std::nullopt;
    }
    return std::nullopt;
}

imported_content::Found SettingsModel::ImportedContent() const {
    // the user data's game folder (loose files), managed import layers
    // (rb2 -> rb1 -> gh3 -> gh2), the legacy imports folder and the game data
    auto folder = [this](std::string_view cvar) {
        std::string v = Value(cvar);
        if (v.empty()) v = EffectiveDefault(cvar);
        return v.empty() ? std::filesystem::path() : paths::Resolve(v, env_.anchor);
    };
    const std::filesystem::path user = folder("user_data_root");
    const std::filesystem::path game_data = folder("game_data_root");
    // read again at most every few seconds: the rows are built as the screen draws
    static std::mutex mutex;
    static std::vector<std::filesystem::path> last_roots;
    static std::chrono::steady_clock::time_point last_time;
    static imported_content::Found last;
    std::lock_guard lock(mutex);
    const auto now = std::chrono::steady_clock::now();
    const std::vector<std::filesystem::path> roots{user, game_data, env_.imports_folder};
    if (roots == last_roots && now - last_time <= std::chrono::seconds(3)) return last;
    std::vector<std::filesystem::path> folders;
    folders.push_back(user.empty() ? user : user / "game");
    if (!user.empty()) {
        for (auto& layer : content_import::ImportedGameLayers(user)) {
            folders.push_back(std::move(layer));
        }
    }
    if (!env_.imports_folder.empty()) folders.push_back(env_.imports_folder);
    folders.push_back(game_data);
    last = imported_content::Scan(folders);
    last_roots = roots;
    last_time = now;
    return last;
}

std::string SettingsModel::Value(std::string_view cvar) const {
    const CvarFacts* facts = Facts(cvar);
    if (!facts || !facts->exists) return {};
    return store_.Get(cvar);
}

bool SettingsModel::DeckPresetsOn() const {
    return env_.steam_deck && AsBool(Value("steam_deck_defaults"));
}

std::string SettingsModel::DefaultFor(std::string_view cvar, bool deck_on) const {
    const CvarFacts* facts = Facts(cvar);
    if (!facts) return {};
    if (facts->path_default) return Utf8(*facts->path_default);
    if (facts->startup_forced) return *facts->startup_forced;
    if (deck_on && facts->deck_preset) return *facts->deck_preset;
    // ApplyLegacyIni leaves the default where the cvar refuses the ini's value
    if (facts->ini && Takes(*facts, *facts->ini)) return *facts->ini;
    if (facts->startup_default) return *facts->startup_default;
    return facts->registry_default;
}

std::string SettingsModel::EffectiveDefault(std::string_view cvar) const {
    return DefaultFor(cvar, DeckPresetsOn());
}

bool SettingsModel::Same(std::string_view cvar, std::string_view a, std::string_view b) const {
    const CvarFacts* facts = Facts(cvar);
    if (!facts) return a == b;
    const Setting* setting = Find(cvar);
    if (setting && setting->widget == Widget::kPath) {
        // an empty folder setting is the default folder
        const std::string x = PathForConfig(a, env_.anchor);
        const std::string y = PathForConfig(b, env_.anchor);
        const std::string fallback = facts->path_default
                                         ? PathForConfig(Utf8(*facts->path_default), env_.anchor)
                                         : std::string();
        return (x.empty() ? fallback : x) == (y.empty() ? fallback : y);
    }
    if (setting && setting->widget == Widget::kFolderList) {
        return FolderListForConfig(a, env_.anchor) == FolderListForConfig(b, env_.anchor);
    }
    return SameValue(facts->type, a, b);
}

bool SettingsModel::IsChanged(std::string_view cvar) const {
    const Setting* setting = Find(cvar);
    // the startup box is the player's either way (ShowAtStartup), written every save
    if (!setting || cvar == kShowLauncher) return false;
    auto changed = [this](std::string_view name) {
        const CvarFacts* facts = Facts(name);
        return facts && facts->exists && !Same(name, Value(name), EffectiveDefault(name));
    };
    // the player's: in band3.toml, or set here to other than it was as the
    // settings opened (stepped away and back isn't a change)
    if (IsSdkRow(*setting)) {
        const CvarFacts* facts = Facts(cvar);
        if (!facts || !changed(cvar)) return false;
        return facts->from_config || (touched_.contains(cvar) && !AtOpen(cvar));
    }
    return std::ranges::any_of(CvarsOf(*setting), changed);
}

bool SettingsModel::Set(std::string_view cvar, std::string_view value) {
    const CvarFacts* facts = Facts(cvar);
    if (!facts || !facts->exists || facts->lock != Lock::kNone || ReadOnly(cvar)) return false;

    const bool deck_toggle = cvar == "steam_deck_defaults" && env_.steam_deck;
    // the preset settings' defaults before the toggle
    std::map<std::string, std::string, std::less<>> old_defaults;
    if (deck_toggle) {
        for (const auto& s : table_) {
            const CvarFacts* f = Facts(s.cvar);
            if (f && f->exists && f->deck_preset) {
                old_defaults[std::string(s.cvar)] = EffectiveDefault(s.cvar);
            }
        }
    }

    if (!store_.Set(cvar, value)) return false;
    edited_.insert(std::string(cvar));
    touched_.insert(std::string(cvar));

    // turning the presets off (or on) doesn't make them overrides: settings
    // still at the old default follow to the new one
    for (const auto& [name, old_default] : old_defaults) {
        if (edited_.contains(name) || IsLocked(name)) continue;
        if (!Same(name, Value(name), old_default)) continue;
        const std::string new_default = EffectiveDefault(name);
        if (!Same(name, old_default, new_default)) store_.Set(name, new_default);
    }
    return true;
}

bool SettingsModel::Reset(std::string_view cvar) {
    const Setting* setting = Find(cvar);
    if (!setting || IsLocked(cvar) || ReadOnly(cvar)) return false;
    // an SDK row's value band3 set isn't the player's to take back
    if (IsSdkRow(*setting) && !IsChanged(cvar)) return false;
    auto reset = [this](std::string_view name) {
        const CvarFacts* facts = Facts(name);
        if (!facts || !facts->exists || facts->lock != Lock::kNone) return;
        const Setting* s = Find(name);
        // an empty folder setting is the default folder
        const std::string value =
            s && s->widget == Widget::kPath ? std::string() : EffectiveDefault(name);
        // setting a value it already has would still re-apply a HotReload one.
        // The Deck toggle goes through Set, so the preset settings the player
        // hasn't edited follow it as they do when it's ticked.
        const bool deck_toggle = name == "steam_deck_defaults" && env_.steam_deck;
        if (Same(name, Value(name), value) ||
            (deck_toggle ? Set(name, value) : store_.Set(name, value))) {
            edited_.erase(std::string(name));
            touched_.insert(std::string(name));
        }
    };
    for (const std::string_view name : CvarsOf(*setting)) reset(name);
    return true;
}

Lock SettingsModel::LockOf(std::string_view cvar) const {
    const CvarFacts* facts = Facts(cvar);
    return facts ? facts->lock : Lock::kNone;
}

bool SettingsModel::ReadOnly(std::string_view cvar) const {
    const Setting* setting = Find(cvar);
    if (setting && (setting->command_line_only || setting->saved_by_band3)) return true;
    if (!env_.in_game) return false;
    const CvarFacts* facts = Facts(cvar);
    return (facts && facts->lifecycle == Lifecycle::kInitOnly) ||
           (setting && setting->launcher_only);
}

bool SettingsModel::NextStartOnly(std::string_view cvar) const {
    const CvarFacts* facts = Facts(cvar);
    if (!env_.in_game || !facts || !facts->exists) return false;
    return facts->lifecycle != Lifecycle::kHotReload || facts->read_once;
}

bool SettingsModel::RendererNeedsRestart() const {
    const CvarFacts* facts = Facts("renderer");
    if (!facts || !facts->exists) return false;
    const render::RendererState run{.native_only = !env_.emulated_gpu_running,
                                    .presentable = env_.native_presentable};
    return render::RendererRestartNeeded(run, Value("renderer"));
}

bool SettingsModel::WaitsForNextStart(std::string_view cvar) const {
    // the startup box says what the next start does, nothing to wait for
    if (!env_.in_game || cvar == kShowLauncher) return false;
    if (cvar == "renderer") return RendererNeedsRestart();
    auto waits = [this](std::string_view name) {
        const CvarFacts* facts = Facts(name);
        return NextStartOnly(name) && facts->started_with &&
               !Same(name, Value(name), *facts->started_with);
    };
    const Setting* setting = Find(cvar);
    return setting ? std::ranges::any_of(CvarsOf(*setting), waits) : waits(cvar);
}

int SettingsModel::ChoiceIndex(const Setting& setting) const {
    const std::string value = Value(setting.cvar);
    const CvarFacts* facts = Facts(setting.cvar);
    const ValueType type = facts ? facts->type : ValueType::kString;
    for (size_t i = 0; i < setting.choices.size(); i++) {
        if (SameValue(type, value, setting.choices[i].value)) return static_cast<int>(i);
    }
    return -1;
}

WindowMode SettingsModel::GetWindowMode() const {
    if (!AsBool(Value("fullscreen"))) return WindowMode::kWindowed;
    return AsBool(Value("fullscreen_exclusive")) ? WindowMode::kExclusive : WindowMode::kBorderless;
}

bool SettingsModel::SetWindowMode(WindowMode mode) {
    const bool fullscreen = mode != WindowMode::kWindowed;
    const bool exclusive = mode == WindowMode::kExclusive;
    bool ok = true;
    // exclusive first, so the window doesn't go borderless on the way
    if (!SameValue(ValueType::kBool, Value("fullscreen_exclusive"), exclusive ? "true" : "false")) {
        ok = Set("fullscreen_exclusive", exclusive ? "true" : "false") && ok;
    }
    if (!SameValue(ValueType::kBool, Value("fullscreen"), fullscreen ? "true" : "false")) {
        ok = Set("fullscreen", fullscreen ? "true" : "false") && ok;
    }
    return ok;
}

std::optional<std::string> SettingsModel::Warning(std::string_view cvar) const {
    if (cvar == "resolution_scale" && env_.steam_deck) {
        const auto scale = AsInt(Value(cvar));
        if (scale && *scale > 1) {
            return "Costs a lot of GPU time for detail the Deck's 1280x800 screen can't show; "
                   "1 is the console's resolution";
        }
    }
    // what online::Start refuses, said before Play
    if (cvar == "gocentral" && AsBool(Value(cvar))) {
        // the name online goes by: the profile player 1 starts with
        std::string name = Value("username");
        if (profiles::Live().IsOpen()) {
            const profiles::Store store = profiles::Live().Snapshot();
            if (const profiles::Profile* p = profiles::Find(store, store.last_used)) name = p->name;
        }
        if (!online::IsOwnAccountName(name)) {
            return "Rename the profile player 1 starts with (Settings > Game > Profile) to a name "
                   "of your own first: it's your GoCentral account, and band3 won't connect as "
                   "\"User\"";
        }
    }
    if (cvar == "gocentral_address" && AsBool(Value("gocentral")) && Value(cvar).find_first_not_of(" 	") == std::string::npos) {
        return "Enter a GoCentral server: one you run, or one whose operator lets band3 connect";
    }
    if (cvar == "liveless_connect" && AsBool(Value("liveless"))) {
        const auto port = AsInt(Value("liveless_port"));
        if (!online::ParseJoinAddress(Value(cvar), static_cast<uint16_t>(port.value_or(online::kGamePort)))) {
            return "Not an address: an IP or a name, with :port if it isn't 9103";
        }
    }
    return std::nullopt;
}

bool SettingsModel::Secret(std::string_view cvar) const {
    const Setting* setting = Find(cvar);
    return setting && (setting->widget == Widget::kPassword || setting->widget == Widget::kLastfmAccount ||
                       cvar == "requests_token" || cvar == "party_online_token");
}

std::string SettingsModel::Refusal(std::string_view cvar, std::string_view value) const {
    if (Secret(cvar)) return "Not accepted";
    std::string text = "Not accepted: \"" + std::string(value) + "\"";
    const CvarFacts* facts = Facts(cvar);
    if (!facts) return text;
    auto number = [](double v) {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%g", v);
        return std::string(buffer);
    };
    const bool numeric = facts->type == ValueType::kInt || facts->type == ValueType::kFloat;
    const bool parses = facts->type == ValueType::kInt ? AsInt(value).has_value()
                                                       : AsFloat(value).has_value();
    if (numeric && !parses) return text + " isn't a number";
    if (numeric && (facts->min || facts->max)) {
        if (facts->min && facts->max) {
            return text + " isn't from " + number(*facts->min) + " to " + number(*facts->max);
        }
        return facts->min ? text + " is below " + number(*facts->min)
                          : text + " is above " + number(*facts->max);
    }
    if (!facts->allowed.empty()) {
        std::string list;
        for (const auto& allowed : facts->allowed) {
            if (!list.empty()) list += ", ";
            list += allowed.empty() ? "(empty)" : allowed;
        }
        return text + " isn't one of " + list;
    }
    return text;
}

bool SettingsModel::SetShowAtStartup(bool on) {
    const CvarFacts* facts = Facts(kShowLauncher);
    if (!facts || !facts->exists || IsLocked(kShowLauncher)) return false;
    show_at_startup_ = on;
    return true;
}

bool SettingsModel::HasUnsavedChanges() const {
    if (show_at_startup_ != saved_show_at_startup_) return true;
    for (const auto& s : table_) {
        if (!Available(s) || IsLocked(s.cvar) || ReadOnly(s.cvar)) continue;
        // what band3 set while running isn't the player's to save
        if (IsSdkRow(s) && !touched_.contains(s.cvar)) continue;
        const auto it = saved_.find(s.cvar);
        if (it == saved_.end() || !Same(s.cvar, Value(s.cvar), it->second)) return true;
    }
    return false;
}

std::optional<ConfigValue> SettingsModel::TypedValue(const Setting& setting) const {
    const CvarFacts* facts = Facts(setting.cvar);
    const std::string value = Value(setting.cvar);
    switch (facts->type) {
    case ValueType::kBool: return AsBool(value);
    case ValueType::kInt:
        if (const auto v = AsInt(value)) return *v;
        break;
    case ValueType::kFloat:
        if (const auto v = AsFloat(value)) return *v;
        break;
    case ValueType::kString: break;
    }
    if (setting.widget == Widget::kPath) return PathForConfig(value, env_.anchor);
    if (setting.widget == Widget::kFolderList) return FolderListForConfig(value, env_.anchor);
    return value;
}

std::vector<ConfigEdit> SettingsModel::Edits() const {
    std::vector<ConfigEdit> edits;
    for (const auto& s : table_) {
        // a locked value wouldn't win, and saving it would keep it after the
        // command line stops setting it; a read-only one is band3.toml's own
        if (!Available(s) || IsLocked(s.cvar) || ReadOnly(s.cvar)) continue;
        if (s.cvar == kShowLauncher) {
            edits.push_back({std::string(s.cvar), ConfigValue(show_at_startup_)});
            continue;
        }
        // an SDK setting the player didn't touch keeps its key, or its lack of
        // one, as does one they touched that's as it was when last saved (or
        // loaded); one that's back as it was as the settings opened, without a
        // key then, goes back to none, whatever its value
        if (IsSdkRow(s)) {
            if (!touched_.contains(s.cvar)) continue;
            const auto saved = saved_.find(s.cvar);
            if (saved != saved_.end() && Same(s.cvar, Value(s.cvar), saved->second)) continue;
            const CvarFacts* facts = Facts(s.cvar);
            const bool keyless = facts && !facts->from_config && AtOpen(s.cvar);
            const bool changed = !keyless && !Same(s.cvar, Value(s.cvar), EffectiveDefault(s.cvar));
            edits.push_back({std::string(s.cvar), changed ? TypedValue(s) : std::nullopt});
            continue;
        }
        const bool changed = !Same(s.cvar, Value(s.cvar), EffectiveDefault(s.cvar));
        edits.push_back({std::string(s.cvar), changed ? TypedValue(s) : std::nullopt});
    }
    return edits;
}

SaveResult SettingsModel::Save(const std::filesystem::path& file) {
    const auto edits = Edits();
    SaveResult result = SaveConfigFile(file, edits);
    if (!result.ok) return result;
    // into the cvar as well as the file, so the row and the cvar agree
    const Setting* show = Find(kShowLauncher);
    if (show && Available(*show) && !IsLocked(kShowLauncher)) {
        store_.Set(kShowLauncher, show_at_startup_ ? "true" : "false");
    }
    MarkSaved();
    return result;
}

void SettingsModel::MarkSaved() {
    saved_show_at_startup_ = show_at_startup_;
    saved_.clear();
    for (const auto& s : table_) {
        if (Available(s)) saved_[std::string(s.cvar)] = Value(s.cvar);
    }
}

}
