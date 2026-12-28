#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "config_file.h"
#include "src/Game/imported_content.h"

// The launcher's settings: the curated table of what each category shows, and
// the override model that decides what Save writes to band3.toml. The
// launcher and the in-game settings (ingame_settings_dialog.h) show the same
// table with the same model, plus rows generated from the registry
// (generated_rows.h).
//
// The launcher writes only overrides: a setting goes into band3.toml when its
// value differs from its effective default (what it would be with no key
// there), and its key is removed otherwise. show_launcher is the exception,
// written whatever it is (ShowAtStartup). The model is pure: it reads and
// sets values through a CvarStore and is told everything else (types,
// defaults, sources) in an Environment, which launcher_cvars.h fills in from
// the SDK in the game and tests write by hand.

namespace band3::launcher {

// The Settings screen's categories, in its order (Categories)
enum class Category {
    kGame,
    kGameplay,
    kDisplay,
    kGraphics,
    kAudio,
    // MIDI's too
    kControllers,
    kVideos,
    kLights,
    kOnline,
    kOtherApps,
    // Content Import (src/Content/content_import.h)
    kImport,
    // the rows marked `advanced`, whatever category they're of
    kAdvanced,

    // Pages: a list of its own behind a row of another category
    // (SettingsPages), so not in Categories()
    kVr,
    kCrt,
    kSongMix,
    kGamepadButtons,
    kKeyboardKeys,
    kDelays,
    kLightsTest,
    // Band3/Advanced's settings by their own names, generated from the registry
    kDeveloper,
    // the SDK's own settings, generated from the registry
    kSdk,
};

// the categories the Settings screen lists (all but the pages)
std::span<const Category> Categories();

// A page: rows a category would be long with, behind one row of it.
struct SettingsPage {
    Category page;
    // the category, and its section, with the row that opens it
    Category parent;
    std::string_view section;
    // the row's
    std::string_view label;
    std::string_view about;
    // an on/off setting the row shows the state of ("On"), if any
    std::string_view shows = {};
    // asked before it opens, every time; the page then isn't searched either
    std::string_view warning_title = {};
    std::string_view warning = {};

    bool Warns() const { return !warning.empty(); }
};
std::span<const SettingsPage> SettingsPages();
// nullptr for a category that isn't a page
const SettingsPage* FindSettingsPage(Category category);
// the category a page is in; a category itself
Category ParentOf(Category category);

// as the screen names it: "Music Videos", "Other Apps"
std::string_view CategoryName(Category category);
// what a category is for, in a sentence, for its panel
std::string_view CategoryAbout(Category category);

enum class Widget {
    kCheckbox,
    // one of the choices
    kCombo,
    // one of the choices, or a typed value (resolution's WxH, forced_venue's lists)
    kComboText,
    // a number with - and + buttons; choices, if any, name special values
    kIntStepper,
    kIntSlider,
    // a MIDI note number on a slider, shown with its name: 48 (C3)
    kMidiNote,
    kFloatSlider,
    // a number typed in, within the range if there is one (generated rows)
    kFloatInput,
    // a 0..1 fraction shown as 0..100%
    kPercentSlider,
    kText,
    // text drawn as dots, a password: its value is never shown, nor written to
    // the log or to a row's refusal (ha_mqtt_password)
    kPassword,
    // a folder: an editable path with Browse...; empty means the default folder
    kPath,
    // folders separated by '|' (paths::SplitList), shown resolved
    kFolderList,
    // up to three names, comma separated, one per mic slot (ParseDeviceList):
    // a dropdown of the PC's microphones per slot, with a level meter
    kMicSlots,
    // a MIDI input port from the list, or a typed name (midi_drums_device)
    kMidiPort,
    // the monitors by name; the choices number them where they can't be listed
    kMonitor,
    // the monitor's display modes, then the choices (presets), or a typed WxH
    kResolution,
    // one game lag number per controller type (LagEditorTypes, WithLag)
    kJoypadLag,
    // windowed / borderless / exclusive, over this setting (fullscreen) and its
    // companion (fullscreen_exclusive); see GetWindowMode and SetWindowMode
    kWindowMode,
    // one of the choices, each a value for this setting and one for its
    // companion (and the second one, with one): "true|detailed" (PairValues).
    // A side of "*" matches whatever that setting is, and picking the choice
    // leaves it as it is. The first choice that matches them all is the
    // current one; without one the row reads Custom (kCustomLabel).
    kComboPair,
    // the controllers left out of the band (left_out_controllers): A lists
    // the connected ones, and picking one leaves it out or brings it back
    kLeftOut,
    // the Last.fm session (lastfm_session), a secret, with the user it's for
    // (the companion, lastfm_user): A signs in through the browser
    // (scrobble_account.h), or out
    kLastfmAccount,
    // a key bind (the registry's Keybinds and Input/Keybinds/System): the
    // key's name as the SDK writes it ("F6", "Backtick", key_names.h); A
    // waits for a key to be pressed
    kKey,
    // a controller key (the registry's Input/Keybinds/Controller): a list of
    // chords ("Semicolon,Space", "Shift+Down", key_names.h); A waits for a
    // chord, which comes out of the list if it's there and goes in if not
    kKeyList,
    // not drawn: another row's widget sets it (the companion)
    kNone,
};

// Rock Band 1/2 content a row or choice does nothing without
// (SettingsModel::ImportedContent)
enum class Imported : uint8_t { kNone, kVenues, kSounds, kMovies, kMoviesOrDeluxe };

struct Choice {
    std::string_view value;
    std::string_view label;
    // offered on Windows only
    bool windows_only = false;
    // not offered: listed only while it's the setting's value (renderer's
    // Both, a comparison for debugging, set in band3.toml or with --renderer)
    bool unlisted = false;
    // offered only once this content is imported (or while it's the current value)
    Imported imported = Imported::kNone;
};

// a kComboPair choice's value split at its bars: this setting's, then its
// companions' ("*" for any: whatever it is)
struct PairValues {
    std::string_view value;
    std::string_view companion;
    std::string_view companion2;
};
PairValues SplitPair(std::string_view choice);
inline constexpr std::string_view kAnyValue = "*";
// a kComboPair row whose settings are a mix none of its choices is
inline constexpr std::string_view kCustomLabel = "Custom";

struct Range {
    double min = 0;
    double max = 0;
    double step = 1;
};

// shown only while `cvar` has `value`, compared by type; an empty cvar is always
struct Condition {
    std::string_view cvar;
    std::string_view value;
    // shown only while `cvar` isn't empty instead, whatever it is (a host name
    // that turns a feature on, as ha_mqtt_host does); `value` is unused
    bool not_empty = false;
    // shown only while `cvar` has any other value than `value` instead
    bool unless = false;
    // optional second cvar: shown when either `cvar` or `or_cvar` holds
    std::string_view or_cvar = {};
};

// the renderer values (src/Render/renderer_mode.h) a row applies to: it shows
// only while renderer is one of them
enum Renderers : uint8_t {
    kForNative = 1,
    kForEmulated = 2,
    kForBoth = 4,
    kForAnyRenderer = kForNative | kForEmulated | kForBoth,
};

struct Setting {
    std::string_view cvar;
    Category category;
    std::string_view section;
    // short, in sentence case; no other row of the category has it (Label
    // tells a renderer's twin apart)
    std::string_view label;
    Widget widget;
    std::span<const Choice> choices = {};
    std::optional<Range> range = {};
    // after the number, e.g. "ms"
    std::string_view unit = {};
    Condition shown_when = {};
    // and only for these renderers
    uint8_t renderers = kForAnyRenderer;
    // set by this row's widget too, and reset with it
    std::string_view companion = {};
    std::string_view companion2 = {};
    // For the few who go looking: listed on the Advanced page, under its
    // category's name, instead of in its category (PageOf, SectionOf). The
    // category and the section stay the ones it would have there.
    bool advanced = false;
    // shown only once that's imported, or while it's changed
    Imported imported = Imported::kNone;
    // input_backend's xinput, GoCentral and Liveless are Windows only
    bool windows_only = false;
    // shown only on a Steam Deck (steam_deck_defaults)
    bool deck_only = false;
    // not in the Windows build, which a Deck can run through Proton (gpu_clock)
    bool linux_only = false;
    // shown only with Rock Band 3 Deluxe in the game data (Environment::deluxe):
    // a setting that does nothing without it (game_origin_icons)
    bool deluxe_only = false;
    // the Wi-Fi hotspot's rows (src/Lights/hotspot.h): on a Steam Deck
    // running Linux (NetworkManager), or on Windows but not on a Deck, where
    // the Windows build runs through Proton, which has no Wi-Fi Direct
    bool hotspot = false;
    // a folder the game takes as it starts: changed on the launcher only, so
    // read-only in game (SettingsModel::ReadOnly)
    bool launcher_only = false;
    // read once as band3 starts, from the command line (a generated row of a
    // kInitOnly setting of band3's, as --settings_reference): shown, never
    // changed. The SDK's kInitOnly rows aren't: changed on the launcher only
    bool command_line_only = false;
    // set and saved by band3 itself, never by the settings (a song request
    // bot's pairing, song_requests.h): not shown, and Save leaves it as it is
    bool saved_by_band3 = false;
    // a kIntSlider drawn as a bar with a knob, which the mouse drags
    bool level_bar = false;
    // a warning about the choice, for the detail panel: what it costs the
    // game, where the row's label can't say it
    std::string_view note = {};
    // what the setting does, in plain words, for the detail panel; the
    // generated rows have the registry's description instead
    std::string_view about = {};
};

// a row of the SDK's own settings (Category::kSdk). The model treats these
// apart: only what the player changed counts as changed or is saved, since
// band3 and the SDK set some of them while they run (SettingsModel::IsChanged)
inline bool IsSdkRow(const Setting& setting) { return setting.category == Category::kSdk; }

// where the screen lists a row: its category and section, or Advanced's
// section for its category
inline Category PageOf(const Setting& setting) {
    return setting.advanced ? Category::kAdvanced : setting.category;
}
std::string_view SectionOf(const Setting& setting);
// the settings its row sets: its own, then its companions
std::vector<std::string_view> CvarsOf(const Setting& setting);

// every setting the launcher shows, in display order: category, then section, then row
std::span<const Setting> SettingTable();
const Setting* FindSetting(std::span<const Setting> table, std::string_view cvar);
// a category's sections, in order, as the screen lists them (PageOf, SectionOf)
std::vector<std::string_view> SectionsOf(std::span<const Setting> table, Category category);

// The Display category's Lowest delay row's frame_cap for a display of
// `display_hz` (0 when it can't be told): the most whole refreshes' worth of
// frames up to 240, so the window's picture still steps evenly; 240 for a
// display that can't be told
std::string LowestLatencyCap(double display_hz);
// Whether that row turns native_present_pacing off too: only where the
// pacing still holds frames at its cap (frame_pacing.h's PacePublishing), a
// display over 160 Hz (the cap at its refresh) or one that can't be told;
// below, a cap of two refreshes' worth or more turns it off by itself, and
// the setting stays as the player had it for a lower cap later
bool LowestLatencyPacingOff(double display_hz);

// Values

enum class ValueType { kBool, kInt, kFloat, kString };

// as the SDK reads them: true, 1 and yes are true, anything else false
bool AsBool(std::string_view value);
// a leading integer, as the SDK's int setters read it
std::optional<int64_t> AsInt(std::string_view value);
std::optional<double> AsFloat(std::string_view value);

// whether a and b are the same value of `type`: 1.000000 is 1, yes is true
bool SameValue(ValueType type, std::string_view a, std::string_view b);

// A folder as the launcher writes it: relative to the anchor when it's inside
// it, absolute otherwise, always with forward slashes. Empty stays empty.
std::string PathForConfig(std::string_view value, const std::filesystem::path& anchor);
// each of a '|' list's folders as PathForConfig writes it, blanks dropped
std::string FolderListForConfig(std::string_view value, const std::filesystem::path& anchor);

// usb_mic_devices from the mic slots: comma separated, blank slots after the
// last named one dropped (ParseDeviceList splits it again)
std::string JoinMicSlots(std::span<const std::string> slots);

// joypad_lag's editor

struct LagType {
    uint32_t type;
    std::string_view label;
};

// the controller types the editor offers a number for
std::span<const LagType> LagEditorTypes();
// the game lag joypad_lag (`text`) sets for `type`, if it sets one
std::optional<float> LagFor(std::string_view text, uint32_t type);
// `text` with `type`'s game lag set to `ms`, or cleared with nullopt. The
// type's video and audio calibration parts, other types' entries and entries
// it can't read are kept; an entry left with no parts is dropped.
std::string WithLag(std::string_view text, uint32_t type, std::optional<float> ms);

enum class WindowMode { kWindowed, kBorderless, kExclusive };

// Where the settings are edited: on the launcher, before the game starts, or
// in game (F4), a window over the running game.
enum class Where { kLauncher, kInGame };

// What a settings page has, by where it shows.
struct PageFeatures {
    // the controller tester: it reads every device itself, which in game
    // would be reading the game's input system from under it (the Instrument
    // Lab, F6, tests devices in game)
    bool device_tester = true;
    // a level meter beside each mic slot: it records from the microphone,
    // which in game the game is capturing from
    bool mic_meters = true;
    // the generated rows of band3's settings the table doesn't have
    // (generated_rows.h): the Developer settings page
    bool generated_rows = true;
    // a row says when a change waits for the next start (WaitsForNextStart);
    // on the launcher everything applies at Play, or Play restarts band3
    bool next_start_notes = false;
};
PageFeatures FeaturesFor(Where where);

// The model

// where a setting's value came from when the launcher opened, if a saved value
// couldn't change it
enum class Lock { kNone, kCommandLine, kEnvironment };

// "Set on the command line", ...; empty for kNone
const char* LockReason(Lock lock);

// when a change to a cvar takes effect, as the registry says (rex::cvar::Lifecycle)
enum class Lifecycle {
    kHotReload,
    // the game reads it as it starts: a change applies at the next start
    kRequiresRestart,
    // set as band3 starts only (the command line, band3.toml), read-only after
    kInitOnly,
};

// What the model knows about one cvar, besides its value.
struct CvarFacts {
    // registered in this build; the launcher hides a setting whose cvar isn't
    // and leaves its key alone
    bool exists = false;
    ValueType type = ValueType::kString;
    // the registry's, for the detail panel
    std::string description;
    std::optional<double> min;
    std::optional<double> max;
    std::vector<std::string> allowed;

    // The effective default's layers, first that applies wins:
    // band3 sets this at startup whatever else does (input_backend = sdl off Windows)
    std::optional<std::string> startup_forced;
    // the Steam Deck preset (steam_deck::Preset), on a Deck with steam_deck_defaults on
    std::optional<std::string> deck_preset;
    // band3_config.ini's value (LegacyIniValue); ignored if the cvar wouldn't take it
    std::optional<std::string> ini;
    // band3's own default, set at startup when nothing else did (audio_maxqframes = 4)
    std::optional<std::string> startup_default;
    std::string registry_default;
    // a folder setting's default instead of all the above: the folder the game
    // starts with when the setting is empty (OnFinalizePaths' defaults)
    std::optional<std::filesystem::path> path_default;

    // where the value came from when the launcher opened
    Lock lock = Lock::kNone;
    // band3.toml set it: its source was the config file when the settings
    // opened, or the file had its key then (a save by the launcher, or band3
    // setting it while it runs, makes the source runtime)
    bool from_config = false;

    Lifecycle lifecycle = Lifecycle::kHotReload;
    // read once as the game starts though the registry says kHotReload (the
    // emulated GPU's swap_post_effect, input_backend, the folders, what
    // settings::Startup() keeps): a change in game applies at the next start
    bool read_once = false;
    // in game: its value as the game started, when that's known
    std::optional<std::string> started_with;
};

struct Environment {
    std::map<std::string, CvarFacts, std::less<>> cvars;
    bool steam_deck = false;
#ifdef _WIN32
    bool windows = true;
#else
    bool windows = false;
#endif
    // what relative folders are relative to (IniAnchor)
    std::filesystem::path anchor;
    // assets\imports beside band3.exe (GameImportsFolder), read between the
    // user data's game folder and the game data
    std::filesystem::path imports_folder;
    // this run has the emulated GPU (renderer emulated or both at startup),
    // so its own settings exist; with renderer native they don't until a
    // restart (SectionNote)
    bool emulated_gpu_running = true;
    // the build could run renderer native alone (render::RendererState's
    // presentable): with emulated_gpu_running, what RendererNeedsRestart compares
    bool native_presentable = true;
    // the settings are edited in game (Where::kInGame): the game has started
    // with the values in started_with
    bool in_game = false;
    // the game data has Rock Band 3 Deluxe (its dx_version.dtb); true where
    // that couldn't be told, so its rows show
    bool deluxe = true;
};

// the cvars' live values; the game's sets them with SetFlagByName
class CvarStore {
public:
    virtual ~CvarStore() = default;
    virtual std::string Get(std::string_view name) const = 0;
    // false when the cvar refuses the value
    virtual bool Set(std::string_view name, std::string_view value) = 0;
};

class SettingsModel {
public:
    // The current values are taken as saved. Build it when the launcher opens,
    // before it sets anything, so the locks are the startup sources.
    SettingsModel(std::span<const Setting> table, Environment env, CvarStore& store);

    std::span<const Setting> Table() const { return table_; }
    const Setting* Find(std::string_view cvar) const;
    const CvarFacts* Facts(std::string_view cvar) const;
    const Environment& Env() const { return env_; }
    std::string_view Description(std::string_view cvar) const;

    // the cvar exists and the platform has it; an unavailable setting isn't
    // shown and its key is left alone
    bool Available(const Setting& setting) const;
    // Available, drawn (not kNone), on a Deck for a deck_only row, its
    // shown_when holds (and the row that controls it is visible itself),
    // renderer is one it's for, and what it needs imported is there
    bool Visible(const Setting& setting) const;
    // the row's label; with renderer both, a row for one renderer whose label
    // a row of the other's shares says whose it is: "Anti-aliasing (native)"
    std::string Label(const Setting& setting) const;
    // how many of the category's visible rows differ from their defaults, its
    // pages' too, but the SDK's page's
    int ChangedIn(Category category) const;
    // the choice is offered on this platform
    bool Offered(const Choice& choice) const;
    // what a section says under its band, if anything: the emulated GPU's
    // settings, chosen while this run has none, that they show after the
    // restart Play makes
    std::optional<std::string> SectionNote(Category category, std::string_view section) const;
    // the Rock Band 1/2 content in the game folders the settings name (cached a few seconds)
    imported_content::Found ImportedContent() const;

    std::string Value(std::string_view cvar) const;
    // sets the cvar now, so HotReload settings apply at once; false if it's
    // locked or the cvar refused the value. Changing steam_deck_defaults moves
    // every preset setting the player hasn't edited and that's at the old
    // default to the new one.
    bool Set(std::string_view cvar, std::string_view value);

    // what the setting is with no band3.toml key (a folder setting's default
    // folder for kPath)
    std::string EffectiveDefault(std::string_view cvar) const;
    // differs from the effective default, or a companion does: the row
    // shows its changed dot, Reset can take it back, and Save writes it. An
    // SDK row (IsSdkRow) only if band3.toml had its key when the settings
    // opened (from_config) or the player set or reset it this session to
    // other than it was as the model was made: a value band3 or the SDK set
    // while running (the display's refresh rate) isn't the player's change,
    // nor is stepping it away and back. Save writes an SDK row only if the
    // player touched it and it's not as last saved; one back as it was at
    // the start without a key then has its key removed.
    bool IsChanged(std::string_view cvar) const;
    // back to the effective default (empty for a folder), companion too, so
    // Save removes the key; false if locked, or for an SDK row that isn't
    // IsChanged (Reset would undo what band3 set)
    bool Reset(std::string_view cvar);
    // set or reset by the player this session (Set, Reset)
    bool EditedThisSession(std::string_view cvar) const { return touched_.contains(cvar); }

    Lock LockOf(std::string_view cvar) const;
    bool IsLocked(std::string_view cvar) const { return LockOf(cvar) != Lock::kNone; }

    // in game, a kInitOnly setting or a launcher_only folder, and anywhere a
    // command_line_only row: shown, but it can't be changed, and Save leaves
    // its key alone
    bool ReadOnly(std::string_view cvar) const;
    // in game, a change to it applies only from the next start: the registry
    // says kRequiresRestart (or kInitOnly), or the game reads it once as it
    // starts (CvarFacts::read_once). renderer isn't: emulated and both switch
    // at once, and WaitsForNextStart tells by its value.
    bool NextStartOnly(std::string_view cvar) const;
    // renderer, as set now, needs another GPU than this run started with
    // (render::RendererRestartNeeded): native, or the emulated GPU for
    // emulated and both
    bool RendererNeedsRestart() const;
    // in game, it (or its companion) has a value the game didn't start with
    // and won't use until the next start: NextStartOnly and changed from
    // started_with, or renderer needing the other GPU. The row says so.
    bool WaitsForNextStart(std::string_view cvar) const;

    // the index of the choice matching the value by type, or -1 (a typed value)
    int ChoiceIndex(const Setting& setting) const;

    // a kComboPair row's current choice (the first matching both settings),
    // or -1 for a mix none of them is (kCustomLabel)
    int PairIndex(const Setting& setting) const;
    // the choice its settings' effective defaults are, the same way
    int DefaultPairIndex(const Setting& setting) const;
    // its settings' values now, as a choice's value is written (Custom's)
    std::string PairValue(const Setting& setting) const;
    // sets a kComboPair row to a choice's value (SplitPair): the companions,
    // then the row's setting, each unless it's "*" or already so
    bool SetPair(const Setting& setting, std::string_view choice);

    WindowMode GetWindowMode() const;
    bool SetWindowMode(WindowMode mode);

    // a warning for the row, if it needs one (render scale above 1 on a Deck,
    // GoCentral without a name of your own, a game to join that isn't an address)
    std::optional<std::string> Warning(std::string_view cvar) const;
    // what the row says when Set(cvar, value) was refused: "Not accepted:
    // "<value>"", and why when the limits tell (not a number, out of range,
    // not one of the allowed values); a Secret's value isn't repeated
    std::string Refusal(std::string_view cvar, std::string_view value) const;
    // its row is a password (kPassword) or the Last.fm session
    // (kLastfmAccount): its value isn't shown or logged
    bool Secret(std::string_view cvar) const;

    // The "Open the launcher at startup" row (Game > Startup), saved as
    // show_launcher. show_launcher is on by default, so a first run shows the
    // launcher, but the row starts on only when band3.toml has show_launcher =
    // true: the player turned it on before. Off otherwise, so Play then leaves
    // band3 going straight into the game. It's kept apart from the cvar until a
    // save, and every save writes it, true or false: true is the default, and
    // leaving its key out would turn the row off at the next start. Shown as
    // the cvar is when show_launcher is locked.
    bool ShowAtStartup() const { return show_at_startup_; }
    // false if show_launcher is locked or not in this build
    bool SetShowAtStartup(bool on);

    // something differs from what was last saved (or loaded), the startup row
    // too; of the SDK rows, only those edited this session count
    bool HasUnsavedChanges() const;

    // what Save does to band3.toml, in table order: a changed setting's typed
    // value, or removing an unchanged one's key, and show_launcher from
    // ShowAtStartup either way. Locked, read-only and unavailable settings, and keys
    // outside the table, are left as they are, as are the SDK rows the player
    // didn't edit this session: band3.toml gets no SDK key they never touched.
    std::vector<ConfigEdit> Edits() const;
    // writes Edits() into the file (config_file.h); on success show_launcher
    // takes the startup row's value and the values count as saved
    SaveResult Save(const std::filesystem::path& file);
    void MarkSaved();

private:
    // renderer's value is one of `renderers`
    bool ForRenderer(uint8_t renderers) const;
    bool HasImported(Imported what) const;
    bool DeckPresetsOn() const;
    std::string DefaultFor(std::string_view cvar, bool deck_on) const;
    bool Same(std::string_view cvar, std::string_view a, std::string_view b) const;
    std::optional<ConfigValue> TypedValue(const Setting& setting) const;

    std::span<const Setting> table_;
    Environment env_;
    CvarStore& store_;
    // set by the player this session (Reset clears it), for the Deck toggle
    std::set<std::string, std::less<>> edited_;
    // set or reset by the player this session (Reset keeps it), for the SDK
    // rows: what Save writes of theirs
    std::set<std::string, std::less<>> touched_;
    // the SDK rows' values as the model was made: one set back to it is no
    // change of the player's (AtOpen)
    std::map<std::string, std::string, std::less<>> opened_;
    bool AtOpen(std::string_view cvar) const;
    // the values when last saved or loaded
    std::map<std::string, std::string, std::less<>> saved_;
    // the "Open the launcher at startup" row, and its value when last saved or loaded
    bool show_at_startup_ = false;
    bool saved_show_at_startup_ = false;
};

}
