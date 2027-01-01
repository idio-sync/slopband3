#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "src/Launcher/device_lists.h"
#include "src/Launcher/launcher_settings.h"

// The Settings screen's rows, apart from drawing them: what a category lists
// (its settings' rows, a setting that opens into several rows, and the rows
// that act rather than set), the value each shows, the choices its list has,
// what left and right change it to, and search across every category. Pure:
// the model holds the values, DeviceLists what's plugged in.

namespace band3::launcher::ui {

// the devices the rows that pick one list, as the screen last found them
struct DeviceLists {
    std::vector<std::string> mics;
    std::vector<MidiPort> midi_ports;
    // empty where they can't be listed: then the setting's choices number them
    std::vector<Monitor> monitors;
    // the controllers that could play, for left_out_controllers
    struct Controller {
        std::string name;
        // input::LeftOutKey
        std::string key;
        // 1-4, 0 for none
        int player = 0;
        bool left_out = false;
        // a Steam Deck's own controls, left out by leave_out_deck_controls
        bool deck_aside = false;
    };
    std::vector<Controller> controllers;
};

enum class RowKind {
    kSetting,
    // one singer's microphone: a part of usb_mic_devices (`index` 0 to 2)
    kMicSlot,
    // one controller type's delay: a part of joypad_lag (`index` into
    // LagEditorTypes)
    kLagType,
    // does something rather than set something (`control`)
    kControl,
};

enum class Control {
    // shows where band3.toml is, and A opens its folder
    kSettingsFile,
    // opens the first of content_folders, where DLC and custom songs go
    kSongsFolder,
    // frame_cap and native_present_pacing for the least delay (LowestLatencyCap)
    kLowestDelay,
    kTestControllers,
    kVideosList,
    kCharactersList,
    // the Party mode items screen (party_hidden_items), under party_mode
    kPartyItems,
    // the Lights' test rows: which kit, then what to send it
    kLightsDevice,
    kLightsCheck,
    // how long the colour check holds each colour
    kLightsHold,
    kFog,
    kStrobe,
    kLightsColour,
    kLeds,
    kPattern,
    kChase,
    kLightsOff,
    // the way to a page (SettingsPages), its category in Row::index
    kPage,
    // asks ListenBrainz whose listenbrainz_token is (scrobble_account.h)
    kListenBrainzCheck,
    // the Discord song request bot (song_requests.h): A pairs with one found,
    // or unpairs
    kRequestsBot,
    // tests the Rooms server typed in (liveless_rooms_check.h): its ping, and
    // band3-rooms' version
    kRoomsCheck,
    // tests the GoCentral server typed in (gocentral_check.h): whether it
    // answers as RB3's, and its ping
    kGoCentralCheck,
    // whether the game's sound plays in 5.1 or stereo (speaker_output.h): told,
    // not set; the PC's speaker setup decides it
    kSpeakers,
    // stages a save from an Xbox 360 for the next start (save_import.h)
    kImportSave,
    // stages a save an import or restore backed up
    kRestoreSave,
    // one of the profiles (src/Content/profiles.h), its index in Row::index:
    // A renames or deletes it
    kProfile,
    // makes a profile
    kNewProfile,
    // goes back to the build before the last in-place update (the
    // launcher's only: update_apply.h's GoBack), then restarts band3
    kGoBack,
    // puts band3 in the player's Steam library (the launcher's only: steam_flow.h)
    kAddToSteam,
    // Content Import (src/Content/content_import.h)
    kImportAddCopy,
    // per-game content type toggle; Row::index = (game_idx << 8) | type_idx
    kImportGameType,
    // per-game Import / Rebuild / Remove / View progress; Row::index = game_idx
    kImportGameAction,
    // imports every game copy that has pending work
    kImportAll,
    // moves shadowing files in <user data>/game or assets/imports to a backup folder
    kImportShadowed,
    // Clone Hero and YARG songs (src/Content/clonehero_import.h): what was
    // found, converted and left out (A lists them, or asks about the download)
    kCloneHeroSongs,
    // pauses converting them (On/Off)
    kCloneHeroPause,
    // every one converted again at the next start
    kCloneHeroRebuild,
    // Song mix's last row: every part back to its default
    kResetMix,
};

struct Row {
    RowKind kind = RowKind::kSetting;
    // kSetting's setting, or the one kMicSlot and kLagType are parts of
    const Setting* setting = nullptr;
    int index = 0;
    Control control = Control::kSettingsFile;
    std::string label;
};

struct Section {
    std::string name;
    // a line under the band (SettingsModel::SectionNote)
    std::optional<std::string> note;
    std::vector<Row> rows;
};

struct ImportRowGroup {
    std::string header;                    // e.g. "Rock Band 2 — D:\Xbox\RB2.iso"
    std::string status;                    // section note under the header
    std::vector<std::string> type_labels;  // e.g. {"Songs"}
    std::string action_label;              // e.g. "Import", "Rebuild / Remove", "View progress"
};

struct RowOptions {
    Where where = Where::kLauncher;
    // Advanced's last row, Every SDK setting, which opens the SDK settings
    // page (Category::kSdk) after a warning
    bool sdk_settings = false;
    // the save import's rows, where the host knows the user data folder; Restore
    // a backup only once there's a backup
    bool save_import = false;
    bool save_backups = false;
    // Content Import rows (Category::kImport), where the host knows the user data folder
    bool content_import = false;
    std::vector<ImportRowGroup> import_groups;
    bool import_all = false;
    int import_shadowed_count = 0;
    // the Clone Hero and YARG songs section, after the copies, with its
    // status as the section's note; none where the host has no user data folder
    std::optional<std::string> clonehero_status;
    // the commit update/previous/ holds while going back to it is offered
    // (CanGoBack, on a nightly): Go back to <commit>, in the launcher only;
    // "" for none
    std::string go_back;
    // Add to Steam's value (SteamFlow::Value), in the launcher only; "" for no
    // such row
    std::string add_to_steam;
    // the profiles' names, a row each, where the host knows the user data folder
    bool profiles_shown = false;
    std::vector<std::string> profiles;
};

// the category's sections with the rows visible now; sections without any
// are left out. Without the emulated GPU's own settings the SDK settings page
// says, in its gpu section (kGpuSection), when they're listed.
std::vector<Section> CategoryRows(const SettingsModel& model, Category category,
                                  const RowOptions& options);
// the SDK settings page's section for the SDK's GPU settings (rexglue v0.11's
// gpu scope)
inline constexpr std::string_view kGpuSection = "gpu";
// and the start of the emulated GPU's own (gpu.xenos, gpu.xenos.<driver>),
// which v0.11 registers only while that GPU driver is the one loaded
inline constexpr std::string_view kEmulatedGpuSection = "gpu.xenos";

// The category list as the screen shows it while `open` is open: the
// categories, and `open` itself under its parent if it's a page
// (SettingsPages). How many entries it has, where `open` is in it, and the
// category at an index.
int CategoryListCount(Category open);
int CategoryListIndex(Category open);
Category CategoryListEntry(Category open, int index);
// the category the screen shows again with when `open` was open as it was left:
// the same, but a page only its warning leads to is its parent
Category CategoryOnShow(Category open);
// the index among all the sections' rows, as the screen counts them, of the
// first `control` row (for kPage, the one of `page`); -1 without one
int RowIndexOf(const std::vector<Section>& sections, Control control);
int PageRowIndex(const std::vector<Section>& sections, Category page);
// another bind pressed by a key of a bind's
struct SharedKey {
    // the bind's key, or chord of a controller key's ("Shift+Up")
    std::string key;
    const Setting* setting = nullptr;
};
// The other binds shown now (Widget::kKey and kKeyList rows) a key or chord
// of `setting`'s presses too, by each of its keys in order, and by the key
// (SdkKeyCode), not its name. A key bind fires on its key whatever modifiers
// are held, so it shares every chord of that key; two controller keys share
// only the same chord ("Up" isn't "Shift+Up"). None for an unset or unknown
// key.
std::vector<SharedKey> SameKeyBinds(const SettingsModel& model, const Setting& setting);
// every category's rows whose label, description, section, choices or setting
// names have `query` (ignoring case), a section per category or page; none for
// an empty query. The pages behind a warning aren't searched (Developer
// settings and the SDK's).
std::vector<Section> SearchRows(const SettingsModel& model, std::string_view query,
                                const RowOptions& options);

// a row's value as the screen shows it: "On", "8 frames", "Game's (2x)"
std::string ValueText(const SettingsModel& model, const Row& row, const DeviceLists& lists);

struct ChoiceItem {
    std::string label;
    // what picking it applies (ApplyValue)
    std::string value;
    bool current = false;
    bool is_default = false;
};
// A list row's choices, in order, the current one marked (a value typed in
// that none of them is comes last, as itself). Empty for a row without a
// list: a number, text, a folder.
std::vector<ChoiceItem> Choices(const SettingsModel& model, const Row& row,
                                const DeviceLists& lists);
// The value left (-1) or right (+1) changes the row to: the list's choice
// before or after, the number a step down or up. nullopt at the list's or
// the range's end, and for a row without steps (text, folders, controls).
std::optional<std::string> Stepped(const SettingsModel& model, const Row& row, int delta,
                                   const DeviceLists& lists);
// sets the row to `value`: the setting's, or its part of usb_mic_devices or
// joypad_lag; the window mode's two settings by "windowed", "borderless" or
// "exclusive"
bool ApplyValue(SettingsModel& model, const Row& row, std::string_view value);
// differs from its default (a lag type's: set at all; a page's: something on it does)
bool RowChanged(const SettingsModel& model, const Row& row);
bool ResetRow(SettingsModel& model, const Row& row);
// Song mix's parts back to their defaults, but for a locked one; whether any changed
bool ResetMix(SettingsModel& model);
// A picks from a list beside the row rather than stepping through it: the
// devices, the window sizes, a list with room for a value typed in, a long one
bool OpensList(const Row& row);
// A types the value on the on-screen keyboard
bool TypesText(const Row& row);

}
