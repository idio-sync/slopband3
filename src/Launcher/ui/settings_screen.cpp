#include "settings_screen.h"
#include "src/Audio/pw_audio_driver.h"
#include "src/Audio/speaker_output.h"
#include "src/Content/game_version.h"
#include "src/Launcher/setup_facts.h"
#include "src/Content/live_content.h"
#include "src/Content/profiles.h"
#include "src/Content/save_import.h"
#include <imgui_internal.h>
#include "src/sdk_compat/filesystem.h"
#include <rex/logging/logger.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "hub_model.h"
#include "keyboard_actions.h"
#include "keyboard_panel.h"
#include "src/Audio/usb_mic.h"
#include "src/Input/input_system.h"
#include "src/Launcher/device_names.h"
#include "src/Launcher/key_capture.h"
#include "src/Launcher/key_names.h"
#include "src/Launcher/launcher_platform.h"
#include "src/Launcher/launcher_style.h"
#include "src/Lights/hotspot.h"
#include "src/Lights/lights.h"
#include "src/Net/gocentral_check.h"
#include "src/Net/liveless_rooms_check.h"
#include "src/Net/liveless_rooms_client.h"
#include "src/Net/scrobble_account.h"
#include "src/build_tag.h"
#include "src/Net/song_requests.h"
#include "src/paths.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// the layout, at 1280x720
constexpr float kRowsLeft = 300, kRowsRight = 890, kRowsTop = 140, kRowsBottom = 652;
constexpr float kBandHeight = 34, kBandGap = 6, kRowHeight = 40, kRowPitch = 41;
constexpr float kSearchHeight = 46;
constexpr float kPanelLeft = 906, kPanelTop = 30, kPanelRight = 1256, kPanelBottom = 650;
constexpr float kBodyLeft = 932, kBodyWidth = 298, kBodyTop = 56, kBodyBottom = 628;
constexpr float kCategoriesLeft = 40, kCategoriesTop = 144, kCategoryPitch = 36;
constexpr float kDropLeft = 560, kDropWidth = 340, kDropItem = 36;
constexpr int kDropVisible = 11;
constexpr float kHelpTop = 664;

// the Last.fm account row's note when there's no API account to sign in with
constexpr std::string_view kNoLastfmApp =
    "This build has no Last.fm API key. Add your own lastfm_api_key and lastfm_api_secret "
    "(from last.fm/api/account/create) in Advanced > Developer settings.";

// a drop list's entry that types a value in instead of picking one
constexpr std::string_view kTypeOne = "\x01" "type";
// the folder list's entries: add one, or remove the one at an index
constexpr std::string_view kAddFolder = "\x01" "add";
constexpr std::string_view kRemoveFolder = "\x01" "remove:";

constexpr ImU32 kBodyText = color::kBody;
constexpr ImU32 kStripText = color::kStripText;

double Now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

std::string Number(double v) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%g", v);
    return buffer;
}

bool MouseMoved(const ImGuiIO& io) { return io.MouseDelta.x != 0 || io.MouseDelta.y != 0; }

bool IsShowLauncher(const Row& row) {
    return row.kind == RowKind::kSetting && row.setting && row.setting->cvar == "show_launcher";
}

// a generated row (Developer settings'): labelled with its name, described by the registry
bool Generated(const Row& row) {
    return row.kind == RowKind::kSetting && row.setting && row.setting->about.empty() &&
           row.setting->label == row.setting->cvar;
}

// the numbers left and right step, which A types instead
bool Slider(const Row& row) {
    if (row.kind != RowKind::kSetting || !row.setting) return false;
    switch (row.setting->widget) {
    case Widget::kFloatSlider:
    case Widget::kPercentSlider:
    case Widget::kIntSlider:
    case Widget::kMidiNote: return true;
    default: return false;
    }
}

// the Lights' test rows' choices
constexpr const char* kFogNames[] = {"Off", "On"};
constexpr const char* kStrobeNames[] = {"Off", "Slow", "Medium", "Fast", "Fastest"};
// the colour check's hold per colour, in ms: the usual 0.6 s, up to long
// enough to place the kits
constexpr std::pair<const char*, int> kHolds[] = {
    {"0.6 s", lights::kColourCheckHoldMs}, {"1 s", 1000}, {"2 s", 2000},     {"5 s", 5000},
    {"10 s", 10000},                       {"30 s", 30000}, {"1 min", 60000}, {"2 min", 120000},
    {"5 min", 300000},                     {"10 min", 600000},
};
constexpr std::pair<const char*, uint8_t> kColours[] = {
    {"Red", lights::kRed}, {"Green", lights::kGreen}, {"Blue", lights::kBlue}, {"Yellow", lights::kYellow}};
constexpr std::pair<const char*, uint8_t> kPatterns[] = {
    {"All", lights::kPatternAll},     {"None", lights::kPatternNone},
    {"Odds", lights::kPatternOdds},   {"Evens", lights::kPatternEvens},
    {"Left", lights::kPatternLeft},   {"Right", lights::kPatternRight}};

// the file dialog's target for the save import, apart from the settings' names
constexpr std::string_view kSaveImportPick = "save_import";
constexpr std::string_view kContentImportPickFolder = "content_import_folder";
constexpr std::string_view kContentImportPickFile = "content_import_file";

int Wrap(int value, int delta, int count) { return ((value + delta) % count + count) % count; }

}

SettingsScreen::SettingsScreen(SettingsModel& model, Skin& skin, SettingsScreenHost host)
    : model_(model),
      skin_(skin),
      host_(std::move(host)),
      options_{.where = host_.where,
               .sdk_settings = true,
               .save_import = bool(host_.user_data_root)},
      devices_(host_.native_window),
      save_import_(SaveImportHost{
          .user_data_root = host_.user_data_root,
          .show_box = [this](Box box) { ShowBox(std::move(box)); },
          .note = [this](std::string text, bool good) { Note(std::move(text), good ? color::kGood : color::kBad); },
          .pick_file = [this] { picker_.StartFile(std::string(kSaveImportPick)); },
          .restart = host_.where == Where::kInGame && host_.restart
                         ? std::function<void()>([this] {
                               // the settings changed meanwhile, as leaving would
                               if (model_.HasUnsavedChanges() && host_.save) host_.save();
                               host_.restart();
                           })
                         : std::function<void()>(),
          .profiles = [] { return profiles::Live().Snapshot(); },
      }),
      content_import_(ContentImportHost{
          .where = host_.where,
          .user_data_root = host_.user_data_root,
          .game_data_root =
              [this] {
                  std::string v = model_.Value("game_data_root");
                  if (v.empty()) v = model_.EffectiveDefault("game_data_root");
                  return v.empty() ? std::filesystem::path() : paths::Resolve(v, model_.Env().anchor);
              },
          .legacy_imports_folder = [this] { return model_.Env().imports_folder; },
          .content_folders =
              [this] {
                  std::vector<std::filesystem::path> out;
                  std::vector<std::string> entries = paths::SplitList(model_.Value("content_folders"));
                  if (entries.empty()) entries.push_back("songs");
                  for (const auto& entry : entries) {
                      out.push_back(paths::Resolve(entry, model_.Env().anchor));
                  }
                  return out;
              },
          .show_box = [this](Box box) { ShowBox(std::move(box)); },
          .current_box = [this] { return CurrentBox(); },
          .close_box = [this] { CloseBox(); },
          .note = [this](std::string text, bool good) { Note(std::move(text), good ? color::kGood : color::kBad); },
          .pick_folder = [this] { picker_.Start(std::string(kContentImportPickFolder), ""); },
          .pick_file = [this] { picker_.StartFile(std::string(kContentImportPickFile)); },
          .open_log = [](const std::filesystem::path& p) { OpenFolder(p); },
          .restart = host_.where == Where::kInGame && host_.restart
                         ? std::function<void()>([this] {
                               if (model_.HasUnsavedChanges() && host_.save) host_.save();
                               host_.restart();
                           })
                         : std::function<void()>(),
          .on_songs_added = host_.on_songs_added,
      }) {}

SettingsScreen::~SettingsScreen() {
    if (capture_) EndKeyCapture();
}

void SettingsScreen::Open(Category category) {
    CloseSearch();
    SetCategory(category);
    focus_ = Focus::kCategories;
}

void SettingsScreen::Show() {
    pads_ = PadActions{};
    shown_frame_ = ImGui::GetFrameCount();
    if (capture_) EndCapture();
    // a page behind a warning is never shown again without it: left open (Play,
    // Rooms), the screen comes back on the row that leads there
    if (CategoryOnShow(category_) != category_) LeavePage();
}

void SettingsScreen::ShowBox(Box box) {
    drop_.reset();
    if (capture_) EndCapture();
    box_ = std::move(box);
    opened_frame_ = ImGui::GetFrameCount();
}

ImVec2 SettingsScreen::At(float x, float y) const {
    return ImVec2(origin_.x + x * scale_, origin_.y + y * scale_);
}

const GameDataCheck& SettingsScreen::GameData(bool now) {
    using Clock = std::chrono::steady_clock;
    const std::filesystem::path root = host_.game_data_root ? host_.game_data_root() : std::filesystem::path();
    const uint64_t versions = content::VersionRevision();
    if (now || !check_done_ || root != checked_root_ || versions != checked_versions_ || Clock::now() >= next_check_) {
        // read only as they change: it opens the archive for Deluxe's version
        if (!check_done_ || root != checked_root_ || versions != checked_versions_) {
            version_text_ = InUseText(ReadVersionFacts(root, content::CurrentVersionSettings()));
        }
        checked_root_ = root;
        checked_versions_ = versions;
        check_ = CheckGameData(root);
        check_done_ = true;
        next_check_ = Clock::now() + std::chrono::seconds(1);
    }
    return check_;
}

// State

int SettingsScreen::RowCount() const {
    int count = 0;
    for (const Section& s : sections_) count += int(s.rows.size());
    return count;
}

const Row* SettingsScreen::SelectedRow() const {
    int i = 0;
    for (const Section& s : sections_) {
        for (const Row& r : s.rows) {
            if (i++ == row_) return &r;
        }
    }
    return nullptr;
}

bool SettingsScreen::Locked(const Row& row) const {
    if (!row.setting || row.kind == RowKind::kControl) return false;
    const Setting& s = *row.setting;
    return model_.ReadOnly(s.cvar) || std::ranges::any_of(CvarsOf(s), [&](std::string_view cvar) {
               return model_.IsLocked(cvar);
           });
}

std::string SettingsScreen::LockedWhy(const Row& row) const {
    if (!row.setting) return {};
    const Setting& s = *row.setting;
    if (s.command_line_only) return "Set on the command line only";
    if (model_.ReadOnly(s.cvar)) return "Change this from the launcher";
    for (const std::string_view cvar : CvarsOf(s)) {
        if (model_.IsLocked(cvar)) return LockReason(model_.LockOf(cvar));
    }
    return {};
}

std::string SettingsScreen::RowValue(const Row& row) const {
    if (typing_ && !typing_->search && typing_->row.setting == row.setting &&
        typing_->row.index == row.index && typing_->row.kind == row.kind) {
        if (!typing_->secret) return keyboard_.Text();
        std::string dots;
        for (size_t i = 0; i < keyboard_.Text().size(); i++) {
            if ((static_cast<unsigned char>(keyboard_.Text()[i]) & 0xC0) != 0x80) dots += "\xE2\x80\xA2";
        }
        return dots;
    }
    if (Capturing(row)) return "Press a key...";
    if (IsShowLauncher(row)) return model_.ShowAtStartup() ? "On" : "Off";
    if (IsGameVersion(row)) return version_text_;
    if (row.kind == RowKind::kControl) {
        switch (row.control) {
        case Control::kSettingsFile: {
            const auto path = host_.config_path ? host_.config_path() : std::filesystem::path();
            return path.empty() ? "band3.toml" : rex::string::PathToUTF8(path.filename());
        }
        case Control::kSongsFolder: return "Open folder";
        case Control::kLowestDelay: return "Apply";
        case Control::kResetMix: return "Reset";
        case Control::kImportSave: return save_import_.ImportValue();
        case Control::kRestoreSave: return save_import_.RestoreValue();
        case Control::kImportAddCopy: return content_import_.AddCopyValue();
        case Control::kImportGameType: return content_import_.TypeValue(row.index);
        case Control::kImportGameAction: return content_import_.ActionValue(row.index);
        case Control::kImportAll: return content_import_.ImportAllValue();
        case Control::kImportShadowed: return content_import_.ShadowedValue();
        case Control::kCloneHeroSongs: return content_import_.CloneHeroValue();
        case Control::kCloneHeroPause: return content_import_.CloneHeroPauseValue();
        case Control::kCloneHeroRebuild: return content_import_.CloneHeroRebuildValue();
        case Control::kProfile: {
            auto& live = profiles::Live();
            const profiles::Store store = live.Snapshot();
            if (row.index < 0 || size_t(row.index) >= store.profiles.size()) return "";
            const uint64_t xuid = store.profiles[size_t(row.index)].xuid;
            if (live.IsStarted()) {
                const int pad = live.PadOf(xuid);
                return pad >= 0 ? "Player " + std::to_string(pad + 1) : "";
            }
            return xuid == store.last_used ? "Player 1" : "";
        }
        case Control::kNewProfile: return "Add";
        case Control::kGoBack: return "Restart";
        case Control::kAddToSteam: return options_.add_to_steam;
        case Control::kTestControllers:
        case Control::kVideosList:
        case Control::kCharactersList:
        case Control::kPartyItems: return "Open";
        case Control::kPage: {
            const SettingsPage* page = FindSettingsPage(Category(row.index));
            return page && !page->shows.empty() && AsBool(model_.Value(page->shows)) ? "On" : "Open";
        }
        case Control::kLightsDevice: {
            if (!lights_target_) return "All kits";
            for (const lights::DeviceRow& d : lights::Devices()) {
                if (d.key == *lights_target_) return d.name;
            }
            return "All kits";
        }
        case Control::kLightsCheck:
        case Control::kChase: return "Play";
        case Control::kFog: return kFogNames[lights_fog_];
        case Control::kStrobe: return kStrobeNames[lights_strobe_];
        case Control::kLightsColour: return kColours[lights_colour_].first;
        case Control::kLightsHold: return kHolds[lights_hold_].first;
        case Control::kLeds: return std::to_string(lights_led_ + 1);
        case Control::kPattern: return kPatterns[lights_pattern_].first;
        case Control::kLightsOff: return "Send";
        case Control::kRequestsBot: return RequestsBotValue();
        case Control::kSpeakers: return audio::SpeakerValue(audio::CurrentSpeakerOutput());
        case Control::kRoomsCheck: {
            const rooms::ServerCheck check = rooms::CurrentServerCheck();
            // a test of another server says nothing of this one
            if (check.server != model_.Value("liveless_rooms_server")) return "Test";
            return rooms::ServerCheckValue(check);
        }
        case Control::kGoCentralCheck: {
            const gocentral::ServerCheck check = gocentral::CurrentServerCheck();
            if (check.server != model_.Value("gocentral_address")) return "Test";
            return gocentral::ServerCheckValue(check);
        }
        case Control::kListenBrainzCheck: {
            using State = scrobble::TokenCheck::State;
            const scrobble::TokenCheck check = scrobble::CurrentTokenCheck();
            // a check of another token says nothing of this one
            if (check.token != model_.Value("listenbrainz_token")) return "Check";
            switch (check.state) {
            case State::kChecking: return "Checking...";
            case State::kValid: return check.user.empty() ? "Valid" : "Valid: " + check.user;
            case State::kInvalid: return "Not accepted";
            case State::kFailed: return "No answer";
            case State::kIdle: break;
            }
            return "Check";
        }
        }
    }
    if (row.kind == RowKind::kSetting && row.setting && row.setting->widget == Widget::kLastfmAccount) {
        using State = scrobble::LastfmSignIn::State;
        const State state = scrobble::CurrentLastfmSignIn().state;
        if (state == State::kStarting) return "Opening Last.fm...";
        if (state == State::kWaiting) return "Waiting for you in the browser";
    }
    return ValueText(model_, row, devices_.Lists());
}

std::string SettingsScreen::OpenSongs() {
    const auto folders = content::ContentFolders(model_.Value("content_folders"));
    if (folders.empty()) return "Choose a folder in Song folders first";
    std::error_code ec;
    std::filesystem::create_directories(folders.front(), ec);
    if (!std::filesystem::is_directory(folders.front(), ec)) {
        return "Couldn't open " + rex::string::PathToUTF8(folders.front());
    }
    OpenFolder(folders.front());
    return "";
}

void SettingsScreen::OpenSongsFolder() {
    if (std::string problem = OpenSongs(); !problem.empty()) Note(std::move(problem), color::kBad);
}

void SettingsScreen::Note(std::string text, ImU32 color) {
    note_ = std::move(text);
    note_color_ = color;
    note_until_ = std::chrono::steady_clock::now() + std::chrono::seconds(4);
}

// Input

void SettingsScreen::Handle(Action action) {
    if (box_) {
        HandleBox(action);
        return;
    }
    // waiting for a key, which only the keyboard gives: B cancels
    if (capture_) {
        if (action == Action::kBack) {
            EndCapture();
            Note("No key changed", color::kInfo);
        }
        return;
    }
    if (typing_) {
        HandleTyping(keyboard_.Handle(action));
        return;
    }
    if (drop_) {
        HandleDrop(action);
        return;
    }
    switch (action) {
    case Action::kPreviousCategory:
    case Action::kNextCategory: {
        const int next = Wrap(CategoryListIndex(category_), action == Action::kNextCategory ? 1 : -1,
                              CategoryListCount(category_));
        if (search_) CloseSearch();
        SetCategory(CategoryListEntry(category_, next));
        return;
    }
    case Action::kPlay: Leave(After::kPlay); return;
    case Action::kSecondary: OpenSearch(); return;
    default: break;
    }
    if (focus_ == Focus::kRows) {
        HandleRows(action);
    } else {
        HandleCategories(action);
    }
}

void SettingsScreen::HandleCategories(Action action) {
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        SetCategory(CategoryListEntry(category_,
                                      MoveSelection(CategoryListIndex(category_), action == Action::kUp ? -1 : 1,
                                                    CategoryListCount(category_), true)));
        break;
    case Action::kSelect:
        if (RowCount() > 0) {
            focus_ = Focus::kRows;
            row_ = 0;
            reveal_ = true;
        }
        break;
    case Action::kBack:
        // a page goes back to the row that opened it, not out of the settings
        if (FindSettingsPage(category_)) {
            LeavePage();
        } else {
            Leave(After::kLeave);
        }
        break;
    default: break;
    }
}

void SettingsScreen::HandleRows(Action action) {
    const Row* row = SelectedRow();
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        row_ = std::max(0, MoveSelection(row_, action == Action::kUp ? -1 : 1, RowCount(), false));
        reveal_ = true;
        break;
    case Action::kLeft:
    case Action::kRight:
        if (row) {
            NudgeArrow(action == Action::kLeft ? -1 : 1, ImGui::GetTime());
            Step(*row, action == Action::kLeft ? -1 : 1);
        }
        break;
    case Action::kSelect:
        if (row) Activate(*row);
        break;
    case Action::kReset:
        if (row) ResetRow(*row);
        break;
    case Action::kBack:
        if (search_) {
            CloseSearch();
        } else if (FindSettingsPage(category_)) {
            // to the row that opened the page, not the category list
            LeavePage();
        } else {
            focus_ = Focus::kCategories;
        }
        break;
    default: break;
    }
}

void SettingsScreen::HandleDrop(Action action) {
    DropList& drop = *drop_;
    const int count = int(drop.items.size());
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        drop.selected = MoveSelection(drop.selected, action == Action::kUp ? -1 : 1, count, true);
        drop.scroll = std::clamp(drop.scroll, drop.selected - kDropVisible + 1, drop.selected);
        break;
    case Action::kSelect: PickDrop(drop.selected); break;
    case Action::kBack: drop_.reset(); break;
    default: break;
    }
}

void SettingsScreen::HandleBox(Action action) {
    if (const auto picked = StepBox(*box_, action)) {
        const auto chosen = std::move(box_->chosen);
        box_.reset();
        if (chosen) chosen(*picked);
    }
}

void SettingsScreen::HandleTyping(OnScreenKeyboard::Result result) {
    if (!typing_) return;
    if (typing_->search) {
        search_ = keyboard_.Text();
        if (result == OnScreenKeyboard::Result::kNone) {
            row_ = 0;
            scroll_ = 0;
            return;
        }
        typing_.reset();
        // nothing typed: back where the search started
        if (search_->empty()) {
            CloseSearch();
        } else {
            focus_ = Focus::kRows;
            row_ = 0;
            reveal_ = true;
        }
        return;
    }
    if (result == OnScreenKeyboard::Result::kNone) return;
    const Typing typing = *typing_;
    typing_.reset();
    if (result != OnScreenKeyboard::Result::kDone) return;
    if (typing.profile) {
        ProfileTyped(*typing.profile, keyboard_.Text());
        return;
    }
    std::string value = keyboard_.Text();
    // a percent typed as one (15, not 0.15)
    if (typing.row.setting && typing.row.setting->widget == Widget::kPercentSlider) {
        if (const auto v = AsFloat(value)) value = Number(*v / 100);
    }
    Apply(typing.row, value);
}

void SettingsScreen::TypeFromKeyboard(ImGuiIO& io) {
    bool edited = false;
    const OnScreenKeyboard::Result result = TypeIntoKeyboard(keyboard_, io, edited);
    if (edited) {
        keyboard_hints_ = true;
        HandleTyping(OnScreenKeyboard::Result::kNone);
    }
    if (result != OnScreenKeyboard::Result::kNone) HandleTyping(result);
}
// What the rows do

void SettingsScreen::Activate(const Row& row) {
    if (row.kind == RowKind::kControl) {
        RunControl(row, 0);
        return;
    }
    if (Locked(row)) {
        Note(LockedWhy(row), color::kWarn);
        return;
    }
    if (IsShowLauncher(row)) {
        model_.SetShowAtStartup(!model_.ShowAtStartup());
        return;
    }
    const Setting& s = *row.setting;
    if (row.kind == RowKind::kSetting && s.widget == Widget::kLastfmAccount) {
        LastfmAccount(row);
        return;
    }
    if (row.kind == RowKind::kSetting && (s.widget == Widget::kKey || s.widget == Widget::kKeyList)) {
        StartCapture(row);
        return;
    }
    if (s.cvar == "game_data_root" && host_.find_game) {
        host_.find_game();
        return;
    }
    if (IsGameVersion(row)) {
        if (host_.game_version) host_.game_version();
        return;
    }
    if (row.kind == RowKind::kSetting && s.widget == Widget::kPath) {
        std::string from = model_.Value(s.cvar);
        from = from.empty() ? model_.EffectiveDefault(s.cvar)
                            : rex::string::PathToUTF8(paths::Resolve(from, model_.Env().anchor));
        picker_.Start(std::string(s.cvar), from);
        Note("Pick the folder in the window that opened", color::kInfo);
        return;
    }
    if (OpensList(row)) {
        OpenDrop(row, 0);
        return;
    }
    if (TypesText(row) || Slider(row)) {
        OpenTyping(row);
        return;
    }
    const std::vector<ChoiceItem> choices = Choices(model_, row, devices_.Lists());
    if (choices.empty()) return;
    // A goes round a short list
    const auto current = std::ranges::find_if(choices, &ChoiceItem::current);
    const int at = current == choices.end() ? -1 : int(current - choices.begin());
    Apply(row, choices[size_t(Wrap(at, 1, int(choices.size())))].value);
}

void SettingsScreen::Step(const Row& row, int delta) {
    if (row.kind == RowKind::kControl) {
        RunControl(row, delta);
        return;
    }
    if (Locked(row)) {
        Note(LockedWhy(row), color::kWarn);
        return;
    }
    if (IsShowLauncher(row)) {
        model_.SetShowAtStartup(delta > 0);
        return;
    }
    if (IsGameVersion(row)) return;
    if (const auto value = Stepped(model_, row, delta, devices_.Lists())) Apply(row, *value);
}

void SettingsScreen::Apply(const Row& row, const std::string& value) {
    if (!row.setting) return;
    const std::string cvar(row.setting->cvar);
    if (ApplyValue(model_, row, value)) {
        problems_.erase(cvar);
        if (cvar == "frame_cap" || cvar == "native_present_pacing") undo_.clear();
    } else {
        problems_[cvar] = model_.Refusal(cvar, value);
    }
}

void SettingsScreen::ResetRow(const Row& row) {
    if (row.kind == RowKind::kControl) {
        if (row.control == Control::kLowestDelay && !undo_.empty()) {
            for (const auto& [cvar, value] : undo_) model_.Set(cvar, value);
            undo_.clear();
            Note("Lowest delay undone", color::kGood);
        }
        return;
    }
    if (Locked(row) || IsShowLauncher(row) || !RowChanged(model_, row)) return;
    if (ui::ResetRow(model_, row)) {
        if (row.setting) problems_.erase(std::string(row.setting->cvar));
        // signed out: the scrobbler stops using the session now
        if (row.setting && row.setting->widget == Widget::kLastfmAccount) scrobble::SetLastfmSession("");
        // which version that leaves in use is known a frame later
        Note("Reset " + row.label + (IsGameVersion(row) ? "" : " to " + RowValue(row)), color::kGood);
    }
}

void SettingsScreen::RunControl(const Row& row, int delta) {
    using namespace band3::lights;
    switch (row.control) {
    case Control::kSettingsFile:
        if (delta == 0 && host_.config_path) OpenFolder(host_.config_path().parent_path());
        break;
    case Control::kSongsFolder:
        if (delta == 0) OpenSongsFolder();
        break;
    case Control::kLowestDelay: {
        if (delta != 0) break;
        const double hz = DisplayRefreshRate(host_.native_window ? host_.native_window() : nullptr);
        undo_.clear();
        undo_.push_back({"frame_cap", model_.Value("frame_cap")});
        model_.Set("frame_cap", LowestLatencyCap(hz));
        const Setting* pacing = model_.Find("native_present_pacing");
        if (LowestLatencyPacingOff(hz) && pacing && model_.Available(*pacing)) {
            undo_.push_back({"native_present_pacing", model_.Value("native_present_pacing")});
            model_.Set("native_present_pacing", "false");
        }
        Note(keyboard_hints_ ? "Lowest delay set - R undoes it" : "Lowest delay set - Y undoes it",
             color::kGood);
        break;
    }
    case Control::kResetMix:
        if (delta != 0) break;
        if (ResetMix(model_)) Note("Every part is back to its default", color::kGood);
        break;
    case Control::kTestControllers:
        if (delta == 0 && host_.test_controllers) host_.test_controllers();
        break;
    case Control::kVideosList:
        if (delta == 0 && host_.videos_list) host_.videos_list();
        break;
    case Control::kCharactersList:
        if (delta == 0 && host_.characters_list) host_.characters_list();
        break;
    case Control::kPartyItems:
        if (delta == 0 && host_.party_items) host_.party_items();
        break;
    case Control::kPage:
        if (delta == 0) OpenPage(Category(row.index));
        break;
    case Control::kImportSave:
        if (delta == 0) save_import_.Import();
        break;
    case Control::kRestoreSave:
        if (delta == 0) save_import_.Restore();
        break;
    case Control::kImportAddCopy:
        if (delta == 0) content_import_.AddCopy();
        break;
    case Control::kImportGameType:
        content_import_.ToggleType(row.index);
        break;
    case Control::kImportGameAction:
        if (delta == 0) content_import_.ActivateGameAction(row.index);
        break;
    case Control::kImportAll:
        if (delta == 0) content_import_.ImportAll();
        break;
    case Control::kImportShadowed:
        if (delta == 0) content_import_.ResolveShadowed();
        break;
    case Control::kCloneHeroSongs:
        if (delta == 0) content_import_.ActivateCloneHero();
        break;
    case Control::kCloneHeroPause:
        content_import_.ToggleCloneHeroPause();
        break;
    case Control::kCloneHeroRebuild:
        if (delta == 0) content_import_.CloneHeroRebuild();
        break;
    case Control::kProfile:
        if (delta == 0) ProfileBox(row.index);
        break;
    case Control::kNewProfile:
        if (delta == 0) OpenProfileTyping(row, 0, "");
        break;
    case Control::kGoBack:
        if (delta == 0 && host_.go_back) host_.go_back();
        break;
    case Control::kAddToSteam:
        if (delta == 0 && host_.add_to_steam) host_.add_to_steam();
        break;
    case Control::kLightsDevice: {
        const std::vector<DeviceRow> devices = Devices();
        if (delta == 0) {
            OpenDrop(row, 0);
            break;
        }
        int at = -1;
        for (size_t i = 0; i < devices.size(); i++) {
            if (lights_target_ && devices[i].key == *lights_target_) at = int(i);
        }
        const int next = Wrap(at + 1, delta, int(devices.size()) + 1) - 1;
        lights_target_ = next < 0 ? std::nullopt : std::optional<std::string>(devices[size_t(next)].key);
        break;
    }
    case Control::kLightsCheck:
        if (delta == 0) PlayScene(ColourCheck(kHolds[lights_hold_].second), lights_target_);
        break;
    case Control::kLightsHold:
        lights_hold_ = delta == 0 ? Wrap(lights_hold_, 1, int(std::size(kHolds)))
                                  : std::clamp(lights_hold_ + delta, 0, int(std::size(kHolds)) - 1);
        break;
    case Control::kFog:
        lights_fog_ = delta == 0 ? 1 - lights_fog_ : std::clamp(lights_fog_ + delta, 0, 1);
        SendTest({0, lights_fog_ ? kFogOn : kFogOff}, lights_target_);
        break;
    case Control::kStrobe:
        if (delta != 0) lights_strobe_ = std::clamp(lights_strobe_ + delta, 0, int(std::size(kStrobeNames)) - 1);
        SendTest({0, uint8_t(lights_strobe_ ? kStrobeSlow + lights_strobe_ - 1 : kStrobeOff)}, lights_target_);
        break;
    case Control::kLightsColour:
        lights_colour_ = Wrap(lights_colour_, delta == 0 ? 1 : delta, int(std::size(kColours)));
        break;
    case Control::kLeds:
        if (delta != 0) lights_led_ = std::clamp(lights_led_ + delta, 0, 7);
        SendTest({uint8_t(1 << lights_led_), kColours[lights_colour_].second}, lights_target_);
        break;
    case Control::kPattern:
        if (delta != 0) lights_pattern_ = std::clamp(lights_pattern_ + delta, 0, int(std::size(kPatterns)) - 1);
        SendTest({kPatterns[lights_pattern_].second, kColours[lights_colour_].second}, lights_target_);
        break;
    case Control::kChase:
        if (delta == 0) PlayScene(Chase(), lights_target_);
        break;
    case Control::kLightsOff:
        if (delta == 0) {
            // a colour check still playing stops too
            lights::StopPlaying();
            SendTest(kAllOffCommand, lights_target_);
        }
        break;
    case Control::kRequestsBot:
        if (delta == 0) RequestsBot();
        break;
    // only tells: the PC's speaker setup decides it
    case Control::kSpeakers: break;
    case Control::kRoomsCheck: {
        if (delta != 0) break;
        const std::string server = model_.Value("liveless_rooms_server");
        if (server.empty()) {
            Note("Enter a Rooms server first", color::kWarn);
            break;
        }
        REXLOG_INFO("Settings: testing the connection to the Rooms server {}", server);
        rooms::StartServerCheck(server, rooms::HelloVersion(BuildTag()));
        break;
    }
    case Control::kGoCentralCheck: {
        if (delta != 0) break;
        const std::string server = model_.Value("gocentral_address");
        if (server.empty()) {
            Note("Enter a GoCentral server first", color::kWarn);
            break;
        }
        REXLOG_INFO("Settings: testing the connection to the GoCentral server {}", server);
        gocentral::StartServerCheck(server);
        break;
    }
    case Control::kListenBrainzCheck: {
        if (delta != 0) break;
        const std::string token = model_.Value("listenbrainz_token");
        if (token.empty()) {
            Note("Enter your token first", color::kWarn);
            break;
        }
        scrobble::CheckListenBrainzToken(token, model_.Value("listenbrainz_api_url"));
        break;
    }
    }
}

void SettingsScreen::LastfmAccount(const Row& row) {
    using State = scrobble::LastfmSignIn::State;
    const State state = scrobble::CurrentLastfmSignIn().state;
    if (state == State::kStarting || state == State::kWaiting) {
        scrobble::CancelLastfmSignIn();
        Note("Last.fm sign-in stopped", color::kInfo);
        return;
    }
    const Setting& s = *row.setting;
    if (!model_.Value(s.cvar).empty()) {
        const std::string user = model_.Value(s.companion);
        ShowBox({.title = "Sign out of Last.fm?",
                 .lines = {"band3 stops scrobbling to " + (user.empty() ? std::string("this account") : user) + ".",
                           "Last.fm's settings, under Applications, can take its access away too."},
                 .options = {"Sign out", "Cancel"},
                 .cancel = 1,
                 .chosen = [this](int choice) {
                     if (choice == 0) SignOutOfLastfm();
                 }});
        return;
    }
    const scrobble::LastfmApp app = scrobble::SignInApp();
    if (app.empty()) {
        lastfm_problem_ = std::string(kNoLastfmApp);
        Note("No Last.fm API key to sign in with", color::kWarn);
        return;
    }
    lastfm_problem_.reset();
    scrobble::StartLastfmSignIn(app, model_.Value("lastfm_api_url"));
    Note("Allow band3 in the browser that opens", color::kInfo);
}

void SettingsScreen::SignOutOfLastfm() {
    model_.Set("lastfm_session", "");
    model_.Set("lastfm_user", "");
    scrobble::SetLastfmSession("");
    Note("Signed out of Last.fm", color::kGood);
    REXLOG_INFO("Scrobbling: signed out of Last.fm from the settings");
}

void SettingsScreen::TakeLastfmSignIn() {
    // the page to allow band3 on, in the log in case no browser opened
    const scrobble::LastfmSignIn current = scrobble::CurrentLastfmSignIn();
    if (current.state == scrobble::LastfmSignIn::State::kWaiting && current.url != lastfm_url_logged_) {
        lastfm_url_logged_ = current.url;
        REXLOG_INFO("Scrobbling: allow band3 to scrobble to your Last.fm account at {}", current.url);
    }
    const std::optional<scrobble::LastfmSignIn> done = scrobble::TakeFinishedLastfmSignIn();
    if (!done) return;
    if (done->state == scrobble::LastfmSignIn::State::kSignedIn) {
        model_.Set("lastfm_session", done->session);
        model_.Set("lastfm_user", done->user);
        scrobble::SetLastfmSession(done->session);
        lastfm_problem_.reset();
        const std::string as = done->user.empty() ? std::string() : " as " + done->user;
        Note("Signed in to Last.fm" + as, color::kGood);
        REXLOG_INFO("Scrobbling: signed in to Last.fm{} from the settings", as);
    } else {
        lastfm_problem_ = done->message;
        Note("Last.fm sign-in failed", color::kBad);
        REXLOG_WARN("Scrobbling: Last.fm sign-in failed: {}", done->message);
    }
}

std::string SettingsScreen::RequestsBotValue() const {
    using Pairing = requests::Status::Pairing;
    const requests::Status s = requests::Current();
    if (s.pairing == Pairing::kStarting) return "Asking for a code...";
    if (s.pairing == Pairing::kWaiting) return "Code " + s.code;
    if (s.paired) return s.bot_name.empty() ? std::string("Paired") : "Paired: " + s.bot_name;
    if (s.bots.empty() && !model_.Value("requests_server").empty()) return "Pair with the bot address";
    if (s.bots.empty()) return s.running ? "None found" : "Looking...";
    if (s.bots.size() == 1) return "Pair with " + s.bots.front().bot.name;
    return std::to_string(s.bots.size()) + " bots found";
}

void SettingsScreen::RequestsBot() {
    using Pairing = requests::Status::Pairing;
    const requests::Status s = requests::Current();
    if (s.pairing == Pairing::kStarting || s.pairing == Pairing::kWaiting) {
        requests::CancelPairing();
        Note("Pairing stopped", color::kInfo);
        return;
    }
    if (s.paired) {
        const std::string name = s.bot_name.empty() ? std::string("the bot") : s.bot_name;
        ShowBox({.title = "Unpair from " + name + "?",
                 .lines = {"band3 stops taking its song requests.",
                           "In Discord, /games lists the games the bot knows, and /unpair removes one."},
                 .options = {"Unpair", "Cancel"},
                 .cancel = 1,
                 .chosen = [this](int choice) {
                     if (choice != 0) return;
                     requests::Unpair();
                     model_.Set("requests_server", "");
                     Note("Unpaired", color::kGood);
                 }});
        return;
    }
    if (s.bots.empty()) {
        // one typed in, which broadcasts may not reach
        if (const std::string typed = model_.Value("requests_server"); !typed.empty()) {
            if (std::string error = requests::Pair("", typed); !error.empty()) {
                Note(error, color::kBad);
            } else {
                Note("Asking the bot for a code", color::kInfo);
            }
            return;
        }
        requests::Look();
        Note("No request bots found yet", color::kWarn);
        return;
    }
    if (s.bots.size() == 1) {
        PairWithBot(s.bots.front().bot.bot_id);
        return;
    }
    Box box{.title = "Pair with which bot?", .cancel = static_cast<int>(s.bots.size())};
    std::vector<std::string> ids;
    for (const requests::FoundBot& found : s.bots) {
        box.options.push_back(found.bot.name);
        box.details.push_back(found.bot.url);
        ids.push_back(found.bot.bot_id);
    }
    box.options.push_back("Cancel");
    box.details.push_back("");
    box.chosen = [this, ids](int choice) {
        if (choice >= 0 && choice < static_cast<int>(ids.size())) PairWithBot(ids[size_t(choice)]);
    };
    ShowBox(std::move(box));
}

void SettingsScreen::PairWithBot(const std::string& bot_id) {
    if (std::string error = requests::Pair(bot_id); !error.empty()) {
        Note(error, color::kBad);
        return;
    }
    Note("Asking the bot for a code", color::kInfo);
}

void SettingsScreen::TakeRequests() {
    bool showing = false;
    for (const Section& section : sections_) {
        for (const Row& row : section.rows) {
            showing |= row.kind == RowKind::kControl && row.control == Control::kRequestsBot;
        }
    }
    if (showing) {
        // on the launcher, nothing has started it yet
        if (host_.config_path) requests::Start(host_.config_path());
        requests::Look();
    }
    const requests::Saved saved = requests::SavedSettings();
    if (saved.generation == requests_generation_) return;
    requests_generation_ = saved.generation;
    // pairing's address, or unpairing's none, into what the settings save
    if (model_.Value("requests_server") != saved.server) model_.Set("requests_server", saved.server);
}

void SettingsScreen::OpenDrop(const Row& row, float top) {
    DropList drop{.row = row, .top = top};
    if (row.kind == RowKind::kControl && row.control == Control::kLightsDevice) {
        drop.items.push_back({.label = "All kits", .value = "", .current = !lights_target_});
        for (const lights::DeviceRow& d : lights::Devices()) {
            drop.items.push_back({.label = d.kind + "  " + d.name, .value = d.key,
                                  .current = lights_target_ == d.key});
        }
    } else if (row.setting && row.setting->widget == Widget::kFolderList) {
        const auto folders = paths::SplitList(model_.Value(row.setting->cvar));
        for (size_t i = 0; i < folders.size(); i++) {
            drop.items.push_back({.label = folders[i],
                                  .value = std::string(kRemoveFolder) + std::to_string(i)});
        }
        drop.items.push_back({.label = "Add a folder...", .value = std::string(kAddFolder)});
    } else {
        drop.items = Choices(model_, row, devices_.Lists());
        // where the list has room for a value typed in
        const bool typed = row.kind == RowKind::kMicSlot ||
                           (row.setting && (row.setting->widget == Widget::kComboText ||
                                            row.setting->widget == Widget::kMidiPort ||
                                            row.setting->widget == Widget::kResolution));
        if (typed) drop.items.push_back({.label = "Type one...", .value = std::string(kTypeOne)});
    }
    if (drop.items.empty()) return;
    for (size_t i = 0; i < drop.items.size(); i++) {
        if (drop.items[i].current) drop.selected = int(i);
    }
    drop.scroll = std::max(0, drop.selected - kDropVisible + 1);
    drop_ = std::move(drop);
    opened_frame_ = ImGui::GetFrameCount();
}

void SettingsScreen::PickDrop(int index) {
    if (!drop_ || index < 0 || index >= int(drop_->items.size())) return;
    const DropList drop = std::move(*drop_);
    drop_.reset();
    const std::string& value = drop.items[size_t(index)].value;
    if (drop.row.kind == RowKind::kControl) {
        lights_target_ = value.empty() ? std::nullopt : std::optional<std::string>(value);
        return;
    }
    if (value == kTypeOne) {
        OpenTyping(drop.row);
        return;
    }
    const Setting& s = *drop.row.setting;
    if (value == kAddFolder) {
        picker_.Start(std::string(s.cvar), rex::string::PathToUTF8(model_.Env().anchor));
        Note("Pick the folder in the window that opened", color::kInfo);
        return;
    }
    if (value.starts_with(kRemoveFolder)) {
        auto folders = paths::SplitList(model_.Value(s.cvar));
        const size_t at = size_t(std::stoul(value.substr(kRemoveFolder.size())));
        if (at < folders.size()) {
            const std::string removed = folders[at];
            folders.erase(folders.begin() + std::ptrdiff_t(at));
            std::string list;
            for (const std::string& f : folders) list += (list.empty() ? "" : "|") + f;
            Apply(drop.row, list);
            Note("Removed " + removed, color::kGood);
        }
        return;
    }
    Apply(drop.row, value);
}

void SettingsScreen::OpenTyping(const Row& row) {
    if (!row.setting) return;
    const Setting& s = *row.setting;
    Typing typing{.row = row, .secret = s.widget == Widget::kPassword};
    std::string text;
    if (s.widget == Widget::kPercentSlider) {
        text = std::to_string(std::lround(AsFloat(model_.Value(s.cvar)).value_or(0) * 100));
    } else if (row.kind == RowKind::kMicSlot) {
        text = "";
    } else if (!typing.secret) {
        text = model_.Value(s.cvar);
    }
    keyboard_.Open(text, s.cvar == "username" ? 15 : 0);
    ShowSteamKeyboard();
    typing_ = typing;
    opened_frame_ = ImGui::GetFrameCount();
}

void SettingsScreen::EnsureProfiles() {
    if (!host_.user_data_root) {
        options_.profiles_shown = false;
        return;
    }
    auto& live = profiles::Live();
    if (!live.IsStarted()) {
        // the launcher: the list in the user data folder Play would start with
        const std::filesystem::path root = host_.user_data_root();
        if (!root.empty() && (!live.IsOpen() || live.UserData() != root)) {
            live.Open(root, model_.Value("username"), save_import::NowStamp(), false);
        }
    }
    options_.profiles_shown = live.IsOpen();
    options_.profiles.clear();
    for (const profiles::Profile& p : live.Snapshot().profiles) options_.profiles.push_back(p.name);
}

void SettingsScreen::ProfileBox(int index) {
    auto& live = profiles::Live();
    const profiles::Store store = live.Snapshot();
    if (index < 0 || size_t(index) >= store.profiles.size()) return;
    const profiles::Profile profile = store.profiles[size_t(index)];
    const int pad = live.PadOf(profile.xuid);
    Box box{.title = profile.name};
    if (pad >= 0) box.lines.push_back("Signed in as Player " + std::to_string(pad + 1) + ".");
    box.options.push_back("Rename");
    // the first profile always stays; one signed in signs out first
    const bool deletable = profile.xuid != profiles::kSdkXuid && pad < 0;
    if (deletable) box.options.push_back("Delete");
    box.options.push_back("Cancel");
    box.cancel = int(box.options.size()) - 1;
    Row row{.kind = RowKind::kControl, .index = index, .control = Control::kProfile, .label = profile.name};
    box.chosen = [this, profile, deletable, row](int choice) {
        if (choice == 0) {
            OpenProfileTyping(row, profile.xuid, profile.name);
            return;
        }
        if (!deletable || choice != 1) return;
        ShowBox(Box{.title = "Delete " + profile.name + "?",
                    .lines = {"Its save goes to save_backups in the user data folder, so it isn't lost."},
                    .options = {"Delete", "Cancel"},
                    .selected = 1,
                    .cancel = 1,
                    .chosen = [this, profile](int answer) {
                        if (answer != 0) return;
                        const std::string error =
                            profiles::Live().Delete(profile.xuid, save_import::NowStamp());
                        if (!error.empty()) {
                            ShowBox(Box{.title = "Couldn't delete it",
                                        .lines = {error + "."},
                                        .options = {"OK"},
                                        .cancel = 0});
                            return;
                        }
                        REXLOG_INFO("profiles: deleted {} ({})", profile.name, profiles::XuidText(profile.xuid));
                        // an import waiting for it would make its folder again
                        const auto root = profiles::Live().UserData();
                        if (const auto pending = save_import::FindPending(root);
                            pending && pending->xuid == profile.xuid) {
                            save_import::CancelPending(root);
                            REXLOG_INFO("Save import: cancelled, as its profile was deleted");
                        }
                        Note("Deleted " + profile.name + ": its save is in save_backups", color::kGood);
                    }});
    };
    ShowBox(std::move(box));
}

void SettingsScreen::OpenProfileTyping(const Row& row, std::optional<uint64_t> profile, std::string text) {
    drop_.reset();
    keyboard_.Open(std::move(text), profiles::kMaxNameLength);
    ShowSteamKeyboard();
    typing_ = Typing{.row = row, .profile = profile};
    opened_frame_ = ImGui::GetFrameCount();
}

void SettingsScreen::ProfileTyped(uint64_t profile, const std::string& name) {
    auto& live = profiles::Live();
    std::string error;
    if (profile) {
        error = live.Rename(profile, name);
        if (error.empty()) REXLOG_INFO("profiles: renamed {} to {}", profiles::XuidText(profile), name);
    } else {
        uint64_t xuid = 0;
        error = live.Create(name, &xuid);
        if (error.empty()) REXLOG_INFO("profiles: made {} ({})", name, profiles::XuidText(xuid));
    }
    if (!error.empty()) {
        ShowBox(Box{.title = profile ? "Couldn't rename profile" : "Couldn't create profile",
                    .lines = {error + "."},
                    .options = {"OK"},
                    .cancel = 0});
        return;
    }
    Note(profile ? "Renamed to " + name : "Created " + name, color::kGood);
}

void SettingsScreen::OpenSearch() {
    drop_.reset();
    if (!search_) search_ = "";
    keyboard_.Open(*search_);
    ShowSteamKeyboard();
    typing_ = Typing{.search = true};
    opened_frame_ = ImGui::GetFrameCount();
    focus_ = Focus::kRows;
    row_ = 0;
    scroll_ = 0;
}

void SettingsScreen::CloseSearch() {
    if (typing_ && typing_->search) typing_.reset();
    if (!search_) return;
    search_.reset();
    focus_ = Focus::kCategories;
    row_ = 0;
    scroll_ = 0;
}

void SettingsScreen::SetCategory(Category category) {
    if (category != category_) {
        row_ = 0;
        scroll_ = 0;
    }
    category_ = category;
    drop_.reset();
}

void SettingsScreen::OpenPage(Category category) {
    const SettingsPage* page = FindSettingsPage(category);
    if (!page) return;
    if (!page->Warns()) {
        ShowPage(category);
        return;
    }
    // every time: nothing leads there without it
    ShowBox(Box{.title = std::string(page->warning_title),
                .lines = {std::string(page->warning)},
                .options = {"Show them", "Back"},
                .cancel = 1,
                .chosen = [this, category](int choice) {
                    if (choice == 0) ShowPage(category);
                }});
}

void SettingsScreen::ShowPage(Category category) {
    // from a search's result too: the page is its parent's whatever led there
    CloseSearch();
    SetCategory(category);
    sections_ = CategoryRows(model_, category_, options_);
    // on its rows; one behind a warning on its entry in the list, as a category
    // is opened: its panel repeats the warning and counts its sections
    const bool warned = CategoryOnShow(category) != category;
    focus_ = warned || RowCount() == 0 ? Focus::kCategories : Focus::kRows;
    row_ = 0;
    scroll_ = 0;
    if (warned) REXLOG_INFO("Settings: showing {}", CategoryName(category));
}

void SettingsScreen::LeavePage() {
    const Category page = category_;
    SetCategory(ParentOf(page));
    sections_ = CategoryRows(model_, category_, options_);
    const int at = PageRowIndex(sections_, page);
    focus_ = at >= 0 ? Focus::kRows : Focus::kCategories;
    row_ = std::max(at, 0);
    reveal_ = true;
}

bool SettingsScreen::Capturing(const Row& row) const {
    return capture_ && capture_->setting == row.setting && capture_->kind == row.kind && capture_->index == row.index;
}

void SettingsScreen::StartCapture(const Row& row) {
    drop_.reset();
    capture_ = row;
    // the click or press that started it isn't its key, nor cancels it
    opened_frame_ = ImGui::GetFrameCount();
    NoteKeyCapture(ImGui::GetFrameCount());
}

void SettingsScreen::EndCapture() {
    capture_.reset();
    capture_ended_frame_ = ImGui::GetFrameCount();
    EndKeyCapture();
}

void SettingsScreen::TakeCapturedKey() {
    if (!capture_) return;
    std::vector<ImGuiKey> pressed;
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; key++) {
        if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(key), false)) pressed.push_back(static_cast<ImGuiKey>(key));
    }
    const Row row = *capture_;
    // a controller key's row toggles the chord pressed: the key and the
    // modifiers held with it, which alone are no answer
    if (row.setting && row.setting->widget == Widget::kKeyList) {
        const ImGuiIO& io = ImGui::GetIO();
        const uint8_t mods = uint8_t((io.KeyShift ? kModShift : 0) | (io.KeyCtrl ? kModCtrl : 0) |
                                     (io.KeyAlt ? kModAlt : 0));
        const std::string chord = CapturedKeyChord(pressed, mods);
        if (chord.empty()) return;
        EndCapture();
        const std::string cvar(row.setting->cvar);
        const std::string before = model_.Value(cvar);
        const std::string after = ToggleKeyChord(before, chord);
        const bool removed = SplitKeyList(after).size() < SplitKeyList(before).size();
        Apply(row, after);
        if (model_.Value(cvar) == after) {
            Note(row.label + (removed ? ": took out " : ": added ") + chord, color::kGood);
        }
        return;
    }
    // a key it can't name (the Windows key) is no answer: it waits on
    const std::string_view name = CapturedKeyName(pressed);
    if (name.empty()) return;
    EndCapture();
    Apply(row, std::string(name));
    if (row.setting && model_.Value(row.setting->cvar) == name) Note(row.label + " is now " + std::string(name), color::kGood);
}

void SettingsScreen::RequestLeave() { Leave(After::kLeave); }

void SettingsScreen::Leave(After after) {
    drop_.reset();
    typing_.reset();
    if (capture_) EndCapture();
    if (content_import_.IsRunning()) {
        content_import_.ConfirmLeaveWhileRunning([this, after] {
            if (!model_.HasUnsavedChanges()) {
                Finish(after);
                return;
            }
            if (host_.save) host_.save();
            Finish(after);
        });
        return;
    }
    if (!model_.HasUnsavedChanges()) {
        Finish(after);
        return;
    }
    const SaveResult result = host_.save ? host_.save() : SaveResult{.ok = true};
    if (!result.ok) {
        // the system's messages end in a full stop of their own ("Access is denied.")
        std::string reason = result.error;
        while (!reason.empty() && (reason.back() == '.' || reason.back() == ' ')) reason.pop_back();
        ShowBox(Box{.title = "Couldn't save your settings",
                    .lines = {reason + ".", "Your changes still apply until band3 closes."},
                    .options = {"Try again", "Keep for this session", "Cancel"},
                    .cancel = 2,
                    .chosen = [this, after, reason](int choice) {
                        if (choice == 0) Leave(after);
                        if (choice == 1) {
                            kept_unsaved_ = reason;
                            Finish(after);
                        }
                    }});
        return;
    }
    kept_unsaved_.reset();
    // in game: what the game took as it started waits for the next start
    std::vector<std::string> waiting;
    if (host_.where == Where::kInGame) {
        for (const Setting& s : model_.Table()) {
            if (model_.Available(s) && s.widget != Widget::kNone && model_.WaitsForNextStart(s.cvar)) {
                waiting.push_back(model_.Label(s));
            }
        }
    }
    if (waiting.empty()) {
        Finish(after);
        return;
    }
    std::string list;
    for (size_t i = 0; i < waiting.size() && i < 6; i++) list += (i ? ", " : "") + waiting[i];
    if (waiting.size() > 6) list += " and " + std::to_string(waiting.size() - 6) + " more";
    Box box{.title = waiting.size() == 1 ? "1 change needs a restart"
                                         : std::to_string(waiting.size()) + " changes need a restart",
            .lines = {list + ".", "They're saved, and apply when band3 starts again."},
            .options = {"Later, at the next start"},
            .cancel = 0,
            .chosen = [this, after](int choice) {
                if (choice == 1 && host_.restart) {
                    host_.restart();
                } else {
                    Finish(after);
                }
            }};
    if (host_.restart) box.options.push_back("Restart band3 now");
    ShowBox(std::move(box));
}

void SettingsScreen::Finish(After after) {
    lights::hotspot::Follow();
    if (after == After::kPlay) {
        if (host_.play) host_.play();
    } else if (host_.left) {
        host_.left();
    }
}

void SettingsScreen::TakeFolderPick() {
    const auto answer = picker_.Take();
    if (!answer) return;
    if (answer->target == kSaveImportPick) {
        if (!answer->error.empty()) {
            REXLOG_WARN("Launcher: the file dialog failed: {}", answer->error);
            Note("The file window didn't open: " + answer->error, color::kBad);
        } else if (answer->folder) {
            save_import_.Picked(rex::string::to_path(*answer->folder));
        }
        return;
    }
    if (answer->target == kContentImportPickFolder || answer->target == kContentImportPickFile) {
        if (!answer->error.empty()) {
            REXLOG_WARN("Content import: picker failed: {}", answer->error);
            Note("The picker window didn't open: " + answer->error, color::kBad);
        } else if (answer->folder) {
            content_import_.Picked(rex::string::to_path(*answer->folder));
        }
        return;
    }
    if (!answer->error.empty()) {
        REXLOG_WARN("Launcher: the folder dialog failed: {}", answer->error);
        problems_[answer->target] = "The folder window didn't open: " + answer->error;
        return;
    }
    if (!answer->folder) return;
    const Setting* s = model_.Find(answer->target);
    if (!s) return;
    const Row row{.kind = RowKind::kSetting, .setting = s, .label = std::string(s->label)};
    if (s->widget == Widget::kFolderList) {
        std::string list = model_.Value(s->cvar);
        if (!paths::SplitList(list).empty()) list += '|';
        Apply(row, list + *answer->folder);
    } else {
        Apply(row, *answer->folder);
    }
}

// Drawing

void SettingsScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game) {
    // the hotspot follows its rows as they change
    lights::hotspot::Follow();
    over_game_ = over_game;
    now_ = Now();
    scale_ = Scale();
    origin_ = ImVec2(std::round((io.DisplaySize.x - 1280 * scale_) * 0.5f),
                     std::round((io.DisplaySize.y - 720 * scale_) * 0.5f));
    TakeFolderPick();
    TakeLastfmSignIn();
    TakeRequests();
    GameData(false);
    if (options_.save_import) {
        save_import_.Refresh();
        options_.save_backups = save_import_.HasBackups();
    }
    content_import_.Refresh();
    if (category_ == Category::kImport && !search_) content_import_.AskCloneHeroOnce();
    content_import_.FillRowOptions(options_);
    EnsureProfiles();
    options_.go_back = host_.go_back && host_.go_back_commit ? host_.go_back_commit() : "";
    options_.add_to_steam = host_.add_to_steam && host_.steam_value ? host_.steam_value() : "";
    devices_.Refresh(model_, category_);

    // the rows showing, before the input moves over them
    sections_ = search_ ? SearchRows(model_, *search_, options_) : CategoryRows(model_, category_, options_);
    row_ = std::clamp(row_, 0, std::max(0, RowCount() - 1));

    // a key bind's row waiting for a key: the binds (Band3App's guard) let it be
    if (capture_) NoteKeyCapture(ImGui::GetFrameCount());

    // input: the controllers, then the keyboard; whichever was used last picks the hints
    const std::vector<Action> from_pads = pads_.Step(pads, now_);
    if (!from_pads.empty()) keyboard_hints_ = false;
    std::vector<Action> from_keys;
    if (ImGui::GetFrameCount() <= shown_frame_ + 1) {
        // the keys that opened it
    } else if (capture_) {
        // the key is the row's, Escape and the arrows too: no keys move
        TakeCapturedKey();
    } else if (typing_) {
        TypeFromKeyboard(io);
        // the arrows still move over the keys
        for (const Action a : KeyboardActions()) {
            if (a == Action::kUp || a == Action::kDown || a == Action::kLeft || a == Action::kRight ||
                a == Action::kPlay) {
                from_keys.push_back(a);
            }
        }
    } else {
        from_keys = KeyboardActions();
    }
    if (!from_keys.empty()) keyboard_hints_ = true;
    for (const Action a : from_pads) Handle(a);
    for (const Action a : from_keys) Handle(a);
    // a click cancels waiting for a key (and does nothing else)
    if (capture_ && !box_ && Clicked()) {
        EndCapture();
        Note("No key changed", color::kInfo);
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) Handle(Action::kBack);
    // what the input changed
    sections_ = search_ ? SearchRows(model_, *search_, options_) : CategoryRows(model_, category_, options_);
    row_ = std::clamp(row_, 0, std::max(0, RowCount() - 1));

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin("band3##settings_screen", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (over_game_) {
            DrawGameDim(dl, ImVec2(0, 0), io.DisplaySize, skin_);
        } else {
            DrawBackground(dl, ImVec2(0, 0), io.DisplaySize, skin_);
        }
        DrawTitle(dl, At(70, 14), "Settings");
        DrawStrip(dl);
        DrawCategories(dl);
        DrawRows(dl, io);
        DrawPanel(dl);
        DrawHelp(dl, io);
        if (drop_) DrawDrop(dl);
        // a click away from the keyboard is done with it: a search keeps
        // what's typed, a row's value is left as it was
        if (typing_ && !box_ && Clicked() &&
            !ImGui::IsMouseHoveringRect(At(kPanelLeft, kPanelTop), At(kPanelRight, kPanelBottom)) &&
            !ImGui::IsMouseHoveringRect(ImVec2(0, At(0, kHelpTop).y), io.DisplaySize)) {
            HandleTyping(typing_->search ? OnScreenKeyboard::Result::kDone
                                         : OnScreenKeyboard::Result::kCancelled);
        }
        if (box_) {
            const int hovered = ui::DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin_);
            if (hovered >= 0 && MouseMoved(io)) box_->selected = hovered;
            if (hovered >= 0 && Clicked()) {
                box_->selected = hovered;
                HandleBox(Action::kSelect);
            }
        }
    }
    ImGui::End();
    devices_.EndFrame();
}

void SettingsScreen::DrawStrip(ImDrawList* dl) {
    ui::DrawStrip(dl, At(0, 96), At(890, 132), skin_);
    const ImGuiIO& io = ImGui::GetIO();
    const bool free = Free();
    float x = 40;
    const float cy = 114;
    if (search_) {
        x += PaintText(dl, At(x, cy - text::kStrip * 0.5f), kCaps(text::kStrip), kStripText, "Search") /
                 scale_ + 14;
        const int n = RowCount();
        PaintText(dl, At(x, cy - text::kHelp * 0.5f), kCaps(text::kHelp), color::kMuted,
                  std::to_string(n) + (n == 1 ? " result" : " results"));
    } else {
        const char* prev = keyboard_hints_ ? "Shift Tab" : "LB";
        const char* next = keyboard_hints_ ? "Tab" : "RB";
        const ImVec2 pmin = At(x, cy - 11);
        const float pw = DrawKeyCap(dl, pmin, prev, Px(22), true) / scale_;
        if (free && ImGui::IsMouseHoveringRect(pmin, At(x + pw, cy + 11)) &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            Handle(Action::kPreviousCategory);
        }
        x += pw + 12;
        x += PaintText(dl, At(x, cy - text::kStrip * 0.5f), kCaps(text::kStrip), kStripText,
                       CategoryName(category_)) /
                 scale_ + 12;
        const ImVec2 nmin = At(x, cy - 11);
        const float nw = DrawKeyCap(dl, nmin, next, Px(22), true) / scale_;
        if (free && ImGui::IsMouseHoveringRect(nmin, At(x + nw, cy + 11)) &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            Handle(Action::kNextCategory);
        }
    }
    (void)io;

    // how the changes stand, or what was just done
    std::string status;
    ImU32 status_color = color::kGood;
    if (!note_.empty() && std::chrono::steady_clock::now() < note_until_) {
        status = note_;
        status_color = note_color_;
    } else if (kept_unsaved_) {
        status = "Not saved: " + *kept_unsaved_;
        status_color = color::kBad;
    } else if (model_.HasUnsavedChanges()) {
        status = "Saves as you leave";
        status_color = IM_COL32(233, 227, 160, 255);
    } else {
        status = "All changes saved";
        status_color = IM_COL32(191, 231, 191, 255);
    }
    const TextStyle style = kCaps(text::kHelp);
    const float room = Px(880 - 420);
    const float w = std::min(TextWidth(style, status), room);
    PaintText(dl, ImVec2(At(880, 0).x - w, At(0, cy - text::kHelp * 0.5f).y), style, status_color, status,
              room);
}

void SettingsScreen::DrawCategories(ImDrawList* dl) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool free = Free();
    const auto item_min = [&](size_t i) { return At(kCategoriesLeft - 10, kCategoriesTop + float(i) * kCategoryPitch + 1); };
    const auto item_max = [&](size_t i) {
        return At(kCategoriesLeft + 236, kCategoriesTop + float(i) * kCategoryPitch + kCategoryPitch - 1);
    };
    // the bar: yellow with the focus here, faint while it's on the rows
    const bool focused = focus_ == Focus::kCategories;
    const size_t at = size_t(CategoryListIndex(category_));
    const size_t count = size_t(CategoryListCount(category_));
    Rect bar;
    if (search_ || at >= count) {
        category_glide_.Reset();
    } else {
        bar = category_glide_.Follow(ToRect(item_min(at), item_max(at)), ImGui::GetTime());
        DrawHighlight(dl, RectMin(bar), RectMax(bar), skin_, Px(4), focused ? 1.0f : 0.26f);
        // the text only turns dark on the yellow one
        if (!focused) bar = Rect{};
    }
    // a page, while it's open, is one more entry: under its parent and set in
    // from it
    for (size_t i = 0; i < count; i++) {
        const Category c = CategoryListEntry(category_, int(i));
        const bool sub_page = FindSettingsPage(c) != nullptr;
        const float indent = sub_page ? 22 : 0;
        const float y = kCategoriesTop + float(i) * kCategoryPitch;
        const ImVec2 min = item_min(i), max = item_max(i);
        // the parent reads as open while its page is
        const bool current = !search_ && (c == category_ || c == ParentOf(category_));
        const ImU32 col = !current && (focus_ == Focus::kRows || search_) ? IM_COL32(242, 242, 242, 140) : color::kText;
        const int changed = model_.ChangedIn(c);
        float count_w = 0;
        if (changed > 0) count_w = DrawCount(dl, max.x - Px(8), (min.y + max.y) * 0.5f, changed) + Px(8);
        if (sub_page) {
            // the line from its parent down to it
            const float lx = kCategoriesLeft + 8;
            dl->AddLine(At(lx, y - 4), At(lx, y + kCategoryPitch * 0.5f), IM_COL32(242, 242, 242, 90), Px(2));
            dl->AddLine(At(lx, y + kCategoryPitch * 0.5f), At(lx + 8, y + kCategoryPitch * 0.5f),
                        IM_COL32(242, 242, 242, 90), Px(2));
        }
        SplitByBar(dl, min, max, bar, [&](bool lit) {
            PaintText(dl, At(kCategoriesLeft + 2 + indent, y + (kCategoryPitch - text::kCategory) * 0.5f),
                      kCaps(text::kCategory), lit ? color::kOnYellow : col, CategoryName(c),
                      max.x - min.x - Px(14 + indent) - count_w);
        });
        if (free && ImGui::IsMouseHoveringRect(min, max) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (search_) CloseSearch();
            SetCategory(c);
            focus_ = Focus::kCategories;
        }
    }
    (void)io;
}

void SettingsScreen::SetLevelAt(const Row& row, float level) {
    const Range& range = *row.setting->range;
    const double steps = std::round(level * (range.max - range.min) / range.step);
    const std::string value = std::to_string(int(range.min + steps * range.step));
    if (value != model_.Value(row.setting->cvar)) Apply(row, value);
}

void SettingsScreen::DrawRows(ImDrawList* dl, ImGuiIO& io) {
    const bool free = Free();
    if (!free || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) level_drag_ = nullptr;
    // the layout: a band per section, its rows under it
    struct Placed {
        float y;
        const Section* section;
        const Row* row;
        int index;
    };
    std::vector<Placed> placed;
    float y = search_ ? kSearchHeight + 8 : 0;
    int index = 0;
    for (const Section& s : sections_) {
        if (!placed.empty() || y > 0) y += kBandGap;
        placed.push_back({y, &s, nullptr, -1});
        y += kBandHeight;
        if (s.note) {
            const auto lines = WrapText(kPlain(text::kBody), *s.note, Px(kRowsRight - kRowsLeft - 28));
            y += float(lines.size()) * text::kBodyLine + 8;
        }
        for (const Row& r : s.rows) {
            placed.push_back({y, &s, &r, index++});
            y += kRowPitch;
        }
    }
    const float content = y;
    const float area = kRowsBottom - kRowsTop;

    // the selected row in sight, its band too when it's the first
    if (reveal_) {
        for (size_t i = 0; i < placed.size(); i++) {
            if (placed[i].index != row_) continue;
            float top = placed[i].y;
            if (i > 0 && placed[i - 1].row == nullptr) top = placed[i - 1].y;
            if (row_ == 0) top = 0;
            if (top < scroll_) scroll_ = top;
            if (placed[i].y + kRowHeight > scroll_ + area) scroll_ = placed[i].y + kRowHeight - area;
        }
        reveal_ = false;
    }
    const ImVec2 area_min = At(kRowsLeft, kRowsTop), area_max = At(kRowsRight, kRowsBottom);
    if (free && ImGui::IsMouseHoveringRect(area_min, area_max) && io.MouseWheel != 0) {
        scroll_ -= io.MouseWheel * kRowPitch * 3;
    }
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, content - area));

    // the selection bar, placed in the list's own space so it scrolls with the rows
    Rect bar;
    const auto chosen = std::ranges::find_if(placed, [&](const Placed& p) { return p.row && p.index == row_; });
    if (focus_ == Focus::kRows && !(typing_ && typing_->search) && chosen != placed.end()) {
        bar = row_glide_.Follow(ToRect(At(kRowsLeft, kRowsTop + chosen->y), At(kRowsRight, kRowsTop + chosen->y + kRowHeight)),
                                ImGui::GetTime(), At(0, -scroll_).y - At(0, 0).y);
    } else {
        row_glide_.Reset();
    }

    dl->PushClipRect(area_min, area_max, true);
    const float top = kRowsTop - scroll_;
    if (search_) {
        // the search's own line: what's typed, with a caret while it is
        const ImVec2 min = At(kRowsLeft, top), max = At(kRowsRight, top + kSearchHeight);
        dl->AddRectFilled(min, max, IM_COL32(0, 0, 0, 153));
        dl->AddLine(min, ImVec2(max.x, min.y), IM_COL32(255, 255, 255, 178), Px(2));
        dl->AddLine(ImVec2(min.x, max.y), max, IM_COL32(255, 255, 255, 178), Px(2));
        const float ty = top + (kSearchHeight - 24) * 0.5f;
        PaintText(dl, At(kRowsLeft + 16, ty + 1), kCaps(text::kValue), color::kMuted, "Find");
        const float tw = PaintText(dl, At(kRowsLeft + 84, ty), kPlain(24), color::kText, *search_,
                                   Px(kRowsRight - kRowsLeft - 110));
        if (typing_ && typing_->search && std::fmod(now_, 1.0) < 0.6) {
            const ImVec2 c = At(kRowsLeft + 86, ty + 2);
            dl->AddRectFilled(ImVec2(c.x + tw, c.y), ImVec2(c.x + tw + Px(2), c.y + Px(22)), color::kYellow);
        }
        if (sections_.empty()) {
            float py = top + kSearchHeight + 18;
            Paragraph(dl,
                      search_->empty() ? "Type part of a setting's name or description."
                                       : "No matches. Try another word like \"delay\" or \"video\". "
                                         "Developer and SDK settings aren't included in search.",
                      kRowsLeft + 20, py, kRowsRight - kRowsLeft - 40, color::kMuted);
        }
    }
    for (const Placed& p : placed) {
        const float py = top + p.y;
        if (py > kRowsBottom || py + kBandHeight < kRowsTop - kBandHeight) continue;
        if (!p.row) {
            const ImVec2 min = At(kRowsLeft, py), max = At(kRowsRight, py + kBandHeight);
            // a search's band counts its matches
            const std::string right = search_ ? std::to_string(p.section->rows.size()) : std::string();
            DrawBand(dl, min, max, p.section->name, BandKind::kSection, skin_, false, right);
            if (p.section->note) {
                float ny = py + kBandHeight + 4;
                Paragraph(dl, *p.section->note, kRowsLeft + 14, ny, kRowsRight - kRowsLeft - 28,
                          color::kMuted);
            }
            continue;
        }
        const Row& r = *p.row;
        const bool selected = focus_ == Focus::kRows && p.index == row_ && !(typing_ && typing_->search);
        const bool locked = Locked(r);
        const std::string value = RowValue(r);
        const bool typing_here = typing_ && !typing_->search && typing_->row.setting == r.setting &&
                                 typing_->row.index == r.index && typing_->row.kind == r.kind;
        RowLook look;
        look.label = r.label;
        look.value = value;
        look.selected = selected;
        look.bar = &bar;
        look.locked = locked;
        look.changed = RowChanged(model_, r);
        look.error = r.setting && r.kind != RowKind::kControl && problems_.contains(r.setting->cvar);
        // on and off read as a toggle, however the setting stores them
        const bool toggle = value == "On" || value == "Off";
        look.on = toggle && value == "On";
        // caps for on and off and for what a row does (Open, Play); a value
        // as it is (a file's name, a colour)
        const bool action = r.kind == RowKind::kControl &&
                            (r.control == Control::kSongsFolder ||
                             r.control == Control::kLowestDelay || r.control == Control::kResetMix ||
                             r.control == Control::kTestControllers ||
                             r.control == Control::kVideosList || r.control == Control::kCharactersList ||
                             r.control == Control::kPartyItems ||
                             r.control == Control::kPage || r.control == Control::kGoBack ||
                             r.control == Control::kAddToSteam ||
                             r.control == Control::kImportAddCopy || r.control == Control::kImportGameAction ||
                             r.control == Control::kImportAll || r.control == Control::kImportShadowed ||
                             r.control == Control::kCloneHeroSongs || r.control == Control::kCloneHeroRebuild ||
                             r.control == Control::kLightsCheck || r.control == Control::kChase ||
                             r.control == Control::kLightsOff);
        look.value_caps = toggle || action;
        look.action = action;
        const bool steps = r.kind == RowKind::kControl
                               ? (r.control == Control::kLightsDevice || r.control == Control::kLightsHold || r.control == Control::kFog ||
                                  r.control == Control::kStrobe || r.control == Control::kLightsColour ||
                                  r.control == Control::kLeds || r.control == Control::kPattern)
                               : !IsGameVersion(r) &&
                                  (!Choices(model_, r, devices_.Lists()).empty() || Slider(r) ||
                                  r.kind == RowKind::kLagType ||
                                  (r.setting && (r.setting->widget == Widget::kIntStepper ||
                                                 r.setting->widget == Widget::kFloatInput)));
        look.arrows = selected && steps && !locked && !typing_here;
        const bool level = r.kind == RowKind::kSetting && r.setting && r.setting->level_bar && r.setting->range;
        if (level) {
            const Range& range = *r.setting->range;
            const double now = AsFloat(model_.Value(r.setting->cvar)).value_or(range.min);
            look.level = float(std::clamp((now - range.min) / (range.max - range.min), 0.0, 1.0));
        }
        const ImVec2 min = At(kRowsLeft, py), max = At(kRowsRight, py + kRowHeight);
        // a path too long for the row keeps its drive and its last folders
        std::string short_path;
        if (!look.value_caps && !typing_here && value.find_first_of("\\/") != std::string::npos) {
            const TextStyle vs = kPlain(text::kValue);
            // a Windows path with Windows' separators, as the launcher writes them
            std::string shown = value;
            if (shown.size() > 2 && shown[1] == ':') std::ranges::replace(shown, '/', '\\');
            short_path = ShortPath(shown, (max.x - min.x) * 0.48f, [&](std::string_view s) { return TextWidth(vs, s); });
            look.value = short_path;
        }
        DrawRow(dl, min, max, look, skin_);
        if (typing_here && std::fmod(now_, 1.0) < 0.6) {
            // the caret after the text being typed
            const float x = max.x - Px(20);
            dl->AddRectFilled(ImVec2(x, min.y + Px(9)), ImVec2(x + Px(2), max.y - Px(9)),
                              selected ? color::kOnYellow : color::kYellow);
        }
        if (selected && drop_) drop_->top = py;
        // the knob follows the mouse until the button is let go, wherever the
        // pointer has gone meanwhile
        if (level && level_drag_ == r.setting) SetLevelAt(r, LevelAt(LevelTrack(min, max), io.MousePos.x));
        if (level_drag_) continue;
        if (!free || !ImGui::IsMouseHoveringRect(min, max) || !ImGui::IsMouseHoveringRect(area_min, area_max)) {
            continue;
        }
        if (MouseMoved(io)) {
            focus_ = Focus::kRows;
            row_ = p.index;
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            focus_ = Focus::kRows;
            row_ = p.index;
            // the arrows either side of the value step it; elsewhere it's A
            const float mx = io.MousePos.x;
            const TextStyle vs = look.value_caps ? kCaps(text::kValue) : kPlain(text::kValue);
            const float vw = std::min(TextWidth(vs, value), (max.x - min.x) * 0.48f);
            const float right = max.x - Px(22 + 10 + 8);
            const Rect track = LevelTrack(min, max);
            if (level && !locked && mx > track.x0 - Px(8) && mx < track.x1 + Px(8)) {
                level_drag_ = r.setting;
                SetLevelAt(r, LevelAt(track, mx));
            } else if (look.arrows && mx > right) {
                NudgeArrow(1, ImGui::GetTime());
                Step(r, 1);
            } else if (look.arrows && mx > right - vw - Px(30) && mx < right - vw) {
                NudgeArrow(-1, ImGui::GetTime());
                Step(r, -1);
            } else {
                Activate(r);
                if (drop_) drop_->top = py;
            }
        }
    }
    dl->PopClipRect();

    // a scrollbar, when the rows don't fit
    if (content > area) {
        const ImVec2 tmin = At(893, kRowsTop), tmax = At(897, kRowsBottom);
        dl->AddRectFilled(tmin, tmax, IM_COL32(255, 255, 255, 20));
        const float h = std::max(area * area / content, 30.0f);
        const float t = kRowsTop + (area - h) * (scroll_ / (content - area));
        dl->AddRectFilled(At(893, t), At(897, t + h), IM_COL32(255, 255, 255, 120), Px(2));
    }
}

void SettingsScreen::Paragraph(ImDrawList* dl, std::string_view text, float x, float& y, float width,
                               ImU32 color) {
    for (const std::string& line : WrapText(kPlain(text::kBody), text, Px(width))) {
        PaintText(dl, At(x, y), kPlain(text::kBody), color, line);
        y += text::kBodyLine;
    }
}

void SettingsScreen::DrawPanel(ImDrawList* dl) {
    // over the game, nothing of it shows through the panel's text
    if (over_game_) dl->AddRectFilled(At(kPanelLeft, kPanelTop), At(kPanelRight, kPanelBottom), IM_COL32(3, 6, 20, 235));
    ui::DrawPanel(dl, At(kPanelLeft, kPanelTop), At(kPanelRight, kPanelBottom), skin_);
    float y = kBodyTop;
    dl->PushClipRect(At(kPanelLeft, kPanelTop), At(kPanelRight, kBodyBottom + 10), true);
    if (typing_) {
        DrawKeyboard(dl, kBodyLeft, y, kBodyWidth);
    } else if (focus_ == Focus::kCategories && !search_) {
        DrawCategoryDetail(dl, kBodyLeft, y, kBodyWidth);
    } else if (const Row* row = SelectedRow()) {
        DrawRowDetail(dl, *row, kBodyLeft, y, kBodyWidth);
    } else if (search_) {
        Paragraph(dl, "Search finds settings across all categories by name or description.", kBodyLeft, y,
                  kBodyWidth, kBodyText);
    }
    dl->PopClipRect();
}

int SettingsScreen::ChangedOn(const Row& page) const { return model_.ChangedIn(Category(page.index)); }

void SettingsScreen::DrawCategoryDetail(ImDrawList* dl, float x, float& y, float width) {
    const TextStyle heading = kCaps(text::kPanelHeading + 4);
    for (const std::string& line : WrapText(heading, CategoryName(category_), Px(width))) {
        PaintText(dl, At(x, y), heading, color::kText, line);
        y += text::kPanelHeading + 6;
    }
    DrawRule(dl, At(x, y + 6), At(x + width, y + 10), skin_);
    y += 20;
    Paragraph(dl, CategoryAbout(category_), x, y, width, color::kBody);
    y += 10;
    // each section: its name, how many settings it holds and how many of
    // them are changed (the changed ones are listed below)
    for (const Section& s : sections_) {
        int changed_here = 0;
        size_t settings = 0;
        size_t pages = 0;
        for (const Row& r : s.rows) {
            if (r.kind == RowKind::kControl && r.control == Control::kPage) pages++;
            // a page's changes, which the category's count has too
            if (r.kind == RowKind::kControl && RowChanged(model_, r)) changed_here += ChangedOn(r);
            if (r.kind == RowKind::kControl) continue;
            settings++;
            if (RowChanged(model_, r)) changed_here++;
        }
        // the rows that hold a setting, not the ones that do something; a
        // section of page rows alone says how many
        const std::string count =
            settings > 0 ? std::to_string(settings) + (settings == 1 ? " setting" : " settings")
            : pages > 0  ? std::to_string(pages) + (pages == 1 ? " page" : " pages")
                         : std::string();
        const std::string changed_text = changed_here > 0 ? std::to_string(changed_here) + " changed" : "";
        const TextStyle count_style = kPlain(20);
        float right = TextWidth(count_style, count);
        if (!changed_text.empty()) right += TextWidth(kCaps(text::kChip), changed_text) + Px(10);
        PaintText(dl, At(x, y + 5), kCaps(text::kBody), color::kText, s.name, Px(width) - right - Px(12));
        float rx = At(x + width, 0).x - TextWidth(count_style, count);
        PaintText(dl, ImVec2(rx, At(0, y + 5).y), count_style, color::kMuted, count);
        if (!changed_text.empty()) {
            rx -= TextWidth(kCaps(text::kChip), changed_text) + Px(10);
            PaintText(dl, ImVec2(rx, At(0, y + 7).y), kCaps(text::kChip), color::kChanged, changed_text);
        }
        y += 30;
        dl->AddLine(At(x, y), At(x + width, y), color::kHairline);
        y += 2;
    }    y += 14;
    std::vector<const Row*> changed;
    int total = 0;
    for (const Section& s : sections_) {
        for (const Row& r : s.rows) {
            if (!RowChanged(model_, r)) continue;
            changed.push_back(&r);
            total += r.kind == RowKind::kControl ? ChangedOn(r) : 1;
        }
    }
    if (changed.empty()) {
        Paragraph(dl, "Everything here is at its default.", x, y, width, color::kMuted);
        return;
    }
    PaintText(dl, At(x, y), kCaps(text::kBody), color::kChanged,
              std::to_string(total) + " changed from default");
    y += 30;
    for (const Row* r : changed) {
        if (y > kBodyBottom - 28) break;
        const std::string value = r->kind == RowKind::kControl
                                      ? std::to_string(ChangedOn(*r)) + " changed"
                                      : RowValue(*r);
        const TextStyle style = kPlain(20);
        const float vw = std::min(TextWidth(style, value), Px(width * 0.45f));
        PaintText(dl, ImVec2(At(x + width, 0).x - vw, At(0, y + 5).y), style, color::kText, value, Px(width * 0.45f));
        PaintText(dl, At(x, y + 5), style, color::kMuted, r->label, Px(width) - vw - Px(12));
        dl->AddLine(At(x, y + 30), At(x + width, y + 30), color::kHairline);
        y += 30;
    }
}

void SettingsScreen::DrawRowDetail(ImDrawList* dl, const Row& row, float x, float& y, float width) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool generated = Generated(row);
    const TextStyle heading = generated ? kPlain(text::kPanelHeading) : kCaps(text::kPanelHeading);
    const auto title = WrapText(heading, row.label, Px(width));
    for (size_t i = 0; i < title.size() && i < 3; i++) {
        PaintText(dl, At(x, y), heading, color::kText, title[i], Px(width));
        y += text::kPanelHeading + 4;
    }
    DrawRule(dl, At(x, y + 6), At(x + width, y + 10), skin_);
    y += 22;

    // what it does
    std::string about;
    switch (row.kind) {
    case RowKind::kSetting:
        about = row.setting->about.empty() ? std::string(model_.Description(row.setting->cvar))
                                           : std::string(row.setting->about);
        break;
    case RowKind::kMicSlot:
        about = "Microphone for singer " + std::to_string(row.index + 1) +
                ". Select to choose from connected PC microphones.";
        break;
    case RowKind::kLagType:
        about = "Extra input delay for " + row.label +
                " controllers (in ms), for instruments that lag behind the rest. Default uses "
                "the game's built-in delay.";
        break;
    case RowKind::kControl:
        switch (row.control) {
        case Control::kSettingsFile:
            about = "All settings are saved to " +
                    (host_.config_path ? rex::string::PathToUTF8(host_.config_path()) : std::string("band3.toml")) +
                    ". Select to open its folder.";
            break;
        case Control::kSongsFolder:
            about = "Opens your first song folder. Drop in DLC or custom songs (Xbox 360 packages, "
                    "Clone Hero, or YARG folders) -- no installation needed. They appear in the "
                    "Music Library on next launch.";
            break;
        case Control::kLowestDelay: {
            const double hz = DisplayRefreshRate(host_.native_window ? host_.native_window() : nullptr);
            about = "Sets the lowest delay your display supports: Frame rate cap to " +
                    LowestLatencyCap(hz) +
                    (LowestLatencyPacingOff(hz) ? " and Smooth frame pacing (Advanced) off." : ".") +
                    " Lower the cap if the FPS counter shows drops.";
            break;
        }
        case Control::kTestControllers:
            about = "Lists connected controllers, instruments, and MIDI devices with a live button "
                    "tester.";
            break;
        case Control::kVideosList:
            about = "Manage music videos for each song: find, sync, or adjust offsets.";
            break;
        case Control::kResetMix: about = "Resets all parts to 100%."; break;
        case Control::kCharactersList:
            about = "Hide custom characters from Rock Band 3 Deluxe or your custom folders.";
            break;
        case Control::kPartyItems:
            about = "Choose which menu items Party mode hides (main menu, Start menu, and song "
                    "pause options). Saved between sessions.";
            break;
        case Control::kProfile:
            about = row.label + "'s band, career, and characters have their own save. Select to "
                    "rename or delete it. Switch profiles at Sign In or from the pause menu's "
                    "Profiles.";
            break;
        case Control::kNewProfile:
            about = "Creates a new profile with its own save for another player's band and career. "
                    "Players can also create one at Sign In.";
            break;
        case Control::kGoBack:
            about = "Restores the previous band3 build and restarts into it. Your current build is "
                    "kept so you can switch back.";
            break;
        case Control::kAddToSteam:
            about = "Adds band3 to your Steam library as Rock Band 3 with SteamGridDB artwork. "
                    "Prompts before restarting Steam if it's running.";
            break;
        case Control::kImportSave: about = save_import_.ImportAbout(); break;
        case Control::kRestoreSave: about = save_import_.RestoreAbout(); break;
        case Control::kImportAddCopy: about = content_import_.AddCopyAbout(); break;
        case Control::kImportGameType: about = content_import_.TypeAbout(row.index); break;
        case Control::kImportGameAction: about = content_import_.ActionAbout(row.index); break;
        case Control::kImportAll: about = content_import_.ImportAllAbout(); break;
        case Control::kImportShadowed: about = content_import_.ShadowedAbout(); break;
        case Control::kCloneHeroSongs: about = content_import_.CloneHeroAbout(); break;
        case Control::kCloneHeroPause: about = content_import_.CloneHeroPauseAbout(); break;
        case Control::kCloneHeroRebuild: about = content_import_.CloneHeroRebuildAbout(); break;
        case Control::kPage:
            if (const SettingsPage* page = FindSettingsPage(Category(row.index))) about = page->about;
            break;
        case Control::kLightsDevice: about = "Stage Kit targeted by the tests below. All kits tests every connected kit."; break;
        case Control::kLightsCheck: about = "Cycles through each color in turn, then turns lights off."; break;
        case Control::kLightsHold:
            about = "How long Color check holds each color. All off stops it early.";
            break;
        case Control::kFog: about = "Turns the fog machine on or off."; break;
        case Control::kStrobe: about = "Tests the strobe light at the selected speed."; break;
        case Control::kLightsColour: about = "Color used by the Which LED and Pattern tests."; break;
        case Control::kLeds: about = "Lights a single LED in the selected color. Use Left and Right to step."; break;
        case Control::kPattern: about = "Lights a pattern of LEDs in the selected color."; break;
        case Control::kChase: about = "Alternates odd and even LEDs in red, green, and blue, then turns off."; break;
        case Control::kLightsOff: about = "Turns off all lights, strobe, and fog."; break;
        case Control::kListenBrainzCheck:
            about = "Checks whether the token above is valid and shows the linked account.";
            break;
        case Control::kSpeakers:
            about = audio::SpeakerAbout(audio::CurrentSpeakerOutput());
            break;
        case Control::kRoomsCheck:
            about = "Pings the Rooms server above without logging in and reports latency and server "
                    "version. Tests Rooms only (GoCentral has its own test).";
            break;
        case Control::kGoCentralCheck:
            about = "Tests connectivity and latency to the GoCentral server above without logging "
                    "in. In game, Rock Central signs in with Player 1's profile name (can't be "
                    "\"User\").";
            break;
        case Control::kRequestsBot:
            about = "Paired band3-bot for Discord song requests. Select to pair with a bot on your "
                    "network (type /pair <code> in Discord), or select again to unpair.";
            break;
        }
        break;
    }
    Paragraph(dl, about, x, y, width, kBodyText);
    if (row.kind == RowKind::kSetting && row.setting->category == Category::kSongMix) {
        y += 10;
        Paragraph(dl,
                  host_.where == Where::kInGame
                      ? "Changes apply when the song resumes. Rock Band 3's in-game volume "
                        "sliders still apply."
                      : "Rock Band 3's in-game volume sliders still apply.",
                  x, y, width, color::kMuted);
    }

    // its notes
    auto chip = [&](std::string_view text, ChipKind kind) {
        y += 10;
        y += DrawChip(dl, At(x, y), text, kind, Px(width)).y / scale_;
    };
    auto note = [&](std::string_view text, ImU32 color) {
        y += 10;
        const float start = y;
        Paragraph(dl, text, x + 14, y, width - 14, color);
        dl->AddRectFilled(At(x, start + 4), At(x + 4, y - 4), color);
    };
    if (row.kind == RowKind::kControl && row.control == Control::kRoomsCheck) {
        const rooms::ServerCheck check = rooms::CurrentServerCheck();
        if (check.server == model_.Value("liveless_rooms_server")) {
            switch (check.state) {
            case rooms::ServerCheck::State::kChecking:
                chip(rooms::ServerCheckDetail(check), ChipKind::kInfo);
                break;
            case rooms::ServerCheck::State::kReachable:
                note(rooms::ServerCheckDetail(check), color::kGood);
                break;
            case rooms::ServerCheck::State::kFailed: note(rooms::ServerCheckDetail(check), color::kBad); break;
            case rooms::ServerCheck::State::kIdle: break;
            }
        }
    }
    if (row.kind == RowKind::kControl && row.control == Control::kGoCentralCheck) {
        using State = gocentral::ServerCheck::State;
        const gocentral::ServerCheck check = gocentral::CurrentServerCheck();
        if (check.server == model_.Value("gocentral_address")) {
            switch (check.state) {
            case State::kChecking: chip(gocentral::ServerCheckDetail(check), ChipKind::kInfo); break;
            case State::kReachable: note(gocentral::ServerCheckDetail(check), color::kGood); break;
            case State::kFailed: note(gocentral::ServerCheckDetail(check), color::kBad); break;
            case State::kIdle: break;
            }
        }
    }
    if (row.kind == RowKind::kControl && row.control == Control::kRequestsBot) {
        using Pairing = requests::Status::Pairing;
        const requests::Status s = requests::Current();
        switch (s.pairing) {
        case Pairing::kStarting: chip("Asking " + s.pairing_bot + " for a code", ChipKind::kInfo); break;
        case Pairing::kWaiting:
            chip("Code " + s.code, ChipKind::kInfo);
            note("Type /pair " + s.code + " in Discord to pair with " + s.pairing_bot +
                     ". This updates by itself; the code lasts 5 minutes. Select the row to stop.",
                 color::kInfo);
            break;
        case Pairing::kPaired: chip("Paired with " + s.pairing_bot, ChipKind::kGood); break;
        case Pairing::kExpired:
            note("The code ran out, or was typed wrong too many times. Select the row for a new one.",
                 color::kWarn);
            break;
        case Pairing::kFailed: note(s.pairing_error, color::kBad); break;
        case Pairing::kIdle: break;
        }
        if (s.paired) {
            std::string line = "Takes requests from " + (s.bot_name.empty() ? std::string("the bot") : s.bot_name) +
                               " at " + s.server + ". ";
            if (s.last_contact) {
                const int64_t ago = std::chrono::duration_cast<std::chrono::seconds>(
                                        std::chrono::system_clock::now().time_since_epoch())
                                        .count() -
                                    s.last_contact;
                line += ago < 90 ? "Last heard from " + std::to_string(std::max<int64_t>(ago, 0)) + " s ago."
                                 : "Last heard from " + std::to_string(ago / 60) + " min ago.";
            } else {
                line += "Not heard from yet: band3 asks once the game is running.";
            }
            y += 8;
            Paragraph(dl, line, x, y, width, color::kMuted);
        }
        if (!s.last_error.empty()) note(s.last_error, s.dropped ? color::kBad : color::kWarn);
        if (!s.bots.empty()) {
            y += 8;
            Paragraph(dl, "Found on your network:", x, y, width, color::kMuted);
            for (const requests::FoundBot& found : s.bots) {
                const bool ours = s.paired && found.bot.bot_id == s.bot_id;
                Paragraph(dl, found.bot.name + " (" + found.bot.url + ")" + (ours ? ", paired" : ""), x + 14, y,
                          width - 14, color::kMuted);
            }
        } else if (!s.paired) {
            note("No request bots found yet. band3 scans while this page is open; if a bot isn't "
                 "discovered, enter its URL under Request bot address.",
                 color::kMuted);
        }
    }
    if (row.setting && row.kind != RowKind::kControl) {
        const Setting& s = *row.setting;
        const std::string cvar(s.cvar);
        if (Locked(row)) chip(LockedWhy(row), ChipKind::kWarn);
        if (const auto it = problems_.find(cvar); it != problems_.end()) note(it->second, color::kBad);
        if (const auto warning = model_.Warning(cvar)) note(*warning, color::kWarn);
        if (!s.note.empty()) note(s.note, color::kWarn);
        if (host_.where == Where::kInGame && !model_.ReadOnly(cvar) &&
            (model_.NextStartOnly(cvar) || model_.WaitsForNextStart(cvar))) {
            chip("Applies when band3 restarts", ChipKind::kInfo);
        }
        // the SDK's settings read only as band3 starts: the launcher's Play
        // doesn't start it again, so they wait for the next time it does
        if (host_.where == Where::kLauncher && IsSdkRow(s) && !model_.ReadOnly(cvar)) {
            if (const CvarFacts* facts = model_.Facts(cvar); facts && facts->lifecycle == Lifecycle::kInitOnly) {
                chip("Applies the next time band3 starts", ChipKind::kInfo);
            }
        }
        const bool list = s.widget == Widget::kKeyList;
        if ((s.widget == Widget::kKey || list) && row.kind == RowKind::kSetting) {
            if (Capturing(row) && list) {
                chip("Press a key to add or remove it", ChipKind::kInfo);
                note(std::string("Any key, Escape too, with Shift, Ctrl or Alt held if it's for them: one in the "
                                 "list comes out, one that isn't goes in. ") +
                         (keyboard_hints_ ? "A click cancels." : "B or a click cancels."),
                     color::kInfo);
            } else if (Capturing(row)) {
                chip("Press the key for it", ChipKind::kInfo);
                note(keyboard_hints_ ? "Any key, Escape too. A click cancels."
                                     : "Any key on the keyboard, Escape too. B or a click cancels.",
                     color::kInfo);
            } else if (!Locked(row)) {
                y += 8;
                Paragraph(dl,
                          list ? (keyboard_hints_ ? "Enter waits for a key to add to the list or take out of it."
                                                  : "A waits for a key to add to the list or take out of it.")
                               : (keyboard_hints_ ? "Enter waits for the key to use." : "A waits for the key to use."),
                          x, y, width, color::kMuted);
            }
            // allowed, but both happen on it: a sentence per key shared
            const std::vector<SharedKey> same = SameKeyBinds(model_, s);
            for (size_t first = 0; first < same.size();) {
                size_t end = first;
                while (end < same.size() && same[end].key == same[first].key) end++;
                std::string names;
                for (size_t i = first; i < end; i++) {
                    names += (i == first ? "" : i + 1 == end ? " and " : ", ") + model_.Label(*same[i].setting);
                }
                note(same[first].key + " is also " + names + "'s key: pressing it does both.", color::kWarn);
                first = end;
            }
        }
        if (host_.where == Where::kLauncher &&
            ((cvar == "input_backend" && input::InputBackendChanged()) ||
             (cvar == "renderer" && model_.RendererNeedsRestart()) ||
             ((cvar == "pipewire_audio" || cvar == "pipewire_audio_frames") && audio::OutputChanged()))) {
            chip("Play restarts band3 for this", ChipKind::kInfo);
        }
        if (cvar == "game_data_root" && !model_.ReadOnly(cvar)) {
            if (check_.ok) {
                chip("Rock Band 3 found here", ChipKind::kGood);
            } else {
                note(checked_root_.empty() ? std::string("No copy chosen yet: select this row to find Rock Band 3.")
                                           : DescribeCheck(check_),
                     color::kBad);
            }
        }
        if (s.widget == Widget::kLastfmAccount) {
            using State = scrobble::LastfmSignIn::State;
            if (scrobble::CurrentLastfmSignIn().state == State::kWaiting) {
                note("Allow band3 on the page that opened in your browser; this updates by itself. If no "
                     "page opened, its address is in band3's log. Select the row to stop.",
                     color::kInfo);
            }
            if (lastfm_problem_) {
                note(*lastfm_problem_, color::kBad);
            } else if (model_.Value(cvar).empty() && scrobble::SignInApp().empty()) {
                note(kNoLastfmApp, color::kWarn);
            }
        }
        if (cvar.starts_with("wifi_hotspot")) {
            using State = lights::hotspot::Status::State;
            const lights::hotspot::Status hotspot = lights::hotspot::Current();
            switch (hotspot.state) {
            case State::kOff: break;
            case State::kStarting: chip("Starting the hotspot", ChipKind::kInfo); break;
            case State::kOn:
#ifdef _WIN32
                chip("On: " + hotspot.name + (hotspot.address.empty() ? "" : ", this PC at " + hotspot.address),
                     ChipKind::kGood);
                if (hotspot.link_local) {
                    note("Windows hands out no addresses on it, so a kit that joins picks its own: Pico W "
                         "firmware with link-local (AutoIP) addressing does. Phones may not stay on it.",
                         color::kWarn);
                }
#else
                chip("On: " + hotspot.name + (hotspot.address.empty() ? "" : ", this Deck at " + hotspot.address),
                     ChipKind::kGood);
                if (hotspot.link_local) {
                    note("SteamOS has no DHCP server for it (dnsmasq), so a kit that joins picks its own "
                         "address: Pico W firmware with link-local (AutoIP) addressing does.",
                         color::kWarn);
                }
#endif
                break;
            case State::kProblem: note(hotspot.problem, color::kWarn); break;
            }
        }
        if ((s.widget == Widget::kPath || s.widget == Widget::kFolderList) && row.kind == RowKind::kSetting) {
            const std::string value = model_.Value(cvar);
            const std::string shown = value.empty()
                                          ? rex::string::PathToUTF8(std::filesystem::path(model_.EffectiveDefault(cvar)).make_preferred())
                                          : value;
            if (!shown.empty() && s.widget == Widget::kPath) {
                y += 8;
                Paragraph(dl, shown, x, y, width, color::kMuted);
            }
        }
        if (RowChanged(model_, row) && !IsShowLauncher(row) && !Locked(row)) {
            chip(keyboard_hints_ ? "Changed: R resets it" : "Changed: Y resets it", ChipKind::kChanged);
        }
        // the mic's level, on the launcher
        if (row.kind == RowKind::kMicSlot && FeaturesFor(host_.where).mic_meters) {
            std::vector<std::string> slots = audio::usb_mic::ParseDeviceList(model_.Value(cvar));
            slots.resize(audio::usb_mic::kSingers);
            const std::string& slot = slots[size_t(row.index)];
            const bool all_empty = std::ranges::all_of(slots, &std::string::empty);
            std::optional<std::string> device;
            if (row.index == 0 && all_empty && !devices_.Lists().mics.empty()) device = "";
            else if (!slot.empty() && FindSavedDevice(devices_.Lists().mics, slot)) device = slot;
            if (const auto meter = devices_.MeterFor(row.index, device)) {
                y += 14;
                if (!meter->recording) {
                    note("Can't record: " + meter->error, color::kBad);
                } else {
                    const float floor = -60;
                    auto pos = [&](float amplitude) {
                        return (MicLevel::ToDecibels(amplitude, floor) - floor) / -floor;
                    };
                    const ImVec2 bmin = At(x, y), bmax = At(x + width, y + 10);
                    dl->AddRectFilled(bmin, bmax, IM_COL32(255, 255, 255, 26), Px(5));
                    const float rms = pos(meter->level.rms);
                    if (rms > 0) {
                        const float db = MicLevel::ToDecibels(meter->level.rms, floor);
                        const ImU32 c = db > -6 ? color::kBad : db > -18 ? color::kWarn : color::kGood;
                        dl->AddRectFilled(bmin, ImVec2(bmin.x + std::max((bmax.x - bmin.x) * rms, Px(10)), bmax.y), c,
                                          Px(5));
                    }
                    const float peak = pos(meter->level.peak);
                    if (peak > 0) {
                        const float px = bmin.x + std::clamp((bmax.x - bmin.x) * peak, Px(1), bmax.x - bmin.x - Px(1));
                        dl->AddLine(ImVec2(px, bmin.y - Px(3)), ImVec2(px, bmax.y + Px(3)), color::kText, Px(2));
                    }
                    y += 16;
                    PaintText(dl, At(x, y), kCaps(text::kChip), color::kMuted, "Level now");
                    y += 22;
                }
            }
        }
        if (generated) {
            y += 10;
            PaintText(dl, At(x, y), kPlain(20), color::kMuted, cvar + " in band3.toml", Px(width));
            y += 22;
        }
    } else if (row.kind == RowKind::kControl) {
        if (row.control == Control::kLowestDelay && !undo_.empty()) {
            y += 12;
            PaintText(dl, At(x, y), kCaps(20), color::kGood, "Just changed");
            y += 28;
            for (const auto& [cvar, old] : undo_) {
                const Setting* s = model_.Find(cvar);
                if (!s) continue;
                const Row r{.kind = RowKind::kSetting, .setting = s, .label = std::string(s->label)};
                PaintText(dl, At(x, y), kPlain(20), color::kMuted, r.label, Px(width * 0.55f));
                const std::string now = RowValue(r);
                const float vw = TextWidth(kPlain(20), now);
                PaintText(dl, ImVec2(At(x + width, 0).x - vw, At(0, y).y), kPlain(20), color::kText, now);
                y += 26;
            }
        }
        if (row.control >= Control::kLightsDevice && row.control <= Control::kLightsOff) {
            if (const std::string problem = lights::PicoProblem(); !problem.empty()) note(problem, color::kWarn);
            const std::vector<lights::DeviceRow> devices = lights::Devices();
            y += 12;
            if (devices.empty()) {
                Paragraph(dl, "No Stage Kits found yet. Plug one in via USB or power on a Pico W kit on your "
                              "network.",
                          x, y, width, color::kMuted);
            }
            for (const lights::DeviceRow& d : devices) {
                if (y > kBodyBottom - 40) break;
                PaintText(dl, At(x, y), kPlain(20), color::kText, d.kind + "  " + d.name, Px(width));
                y += 23;
                PaintText(dl, At(x, y), kPlain(20), d.online ? color::kMuted : color::kWarn, d.detail, Px(width));
                y += 26;
            }
            if (const std::string last = lights::LastSent(); !last.empty()) {
                y += 6;
                Paragraph(dl, "Sent: " + last, x, y, width, color::kMuted);
            }
        }
    }

    // the choices, the current one marked; each can be clicked
    if (Locked(row) || OpensList(row) || row.kind == RowKind::kControl) return;
    const std::vector<ChoiceItem> choices = Choices(model_, row, devices_.Lists());
    if (choices.size() < 2 || IsShowLauncher(row) || IsGameVersion(row)) return;
    y += 14;
    const bool free = Free();
    for (const ChoiceItem& c : choices) {
        if (y + 28 > kBodyBottom) break;
        const ImVec2 min = At(x, y), max = At(x + width, y + 28);
        if (c.current) {
            dl->AddRectFilledMultiColor(min, max, IM_COL32(230, 220, 31, 56), IM_COL32(230, 220, 31, 0),
                                        IM_COL32(230, 220, 31, 0), IM_COL32(230, 220, 31, 56));
            dl->AddRectFilled(ImVec2(min.x, min.y + Px(4)), ImVec2(min.x + Px(4), max.y - Px(4)), color::kYellow);
        }
        const bool hovered = free && ImGui::IsMouseHoveringRect(min, max);
        float tag_w = 0;
        if (c.is_default) {
            tag_w = TextWidth(kCaps(text::kChip), "Default");
            PaintText(dl, ImVec2(max.x - Px(8) - tag_w, min.y + Px(6)), kCaps(text::kChip),
                      IM_COL32(138, 144, 161, 255), "Default");
        }
        PaintText(dl, ImVec2(min.x + Px(12), min.y + Px(4)), kPlain(text::kBody),
                  c.current || hovered ? color::kText : IM_COL32(195, 199, 210, 255), c.label,
                  max.x - min.x - Px(24) - tag_w);
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) Apply(row, c.value);
        y += 28;
    }
    (void)io;
}

void SettingsScreen::DrawKeyboard(ImDrawList* dl, float x, float& y, float width) {
    const std::string heading = typing_->search ? "Search settings" : typing_->row.label;
    const OnScreenKeyboard::Result result = DrawKeyboardPanel(
        dl, Page{origin_, scale_}, keyboard_,
        KeyboardPanel{.heading = heading,
                      .hint = typing_->search ? "Results update as you type. Done goes to them."
                                              : "A keyboard plugged in types too.",
                      .secret = typing_->secret,
                      .x = x,
                      .y = y,
                      .width = width},
        skin_, !box_ && Clicked());
    if (result != OnScreenKeyboard::Result::kNone || (typing_->search && Clicked())) HandleTyping(result);
}
void SettingsScreen::DrawDrop(ImDrawList* dl) {
    const ImGuiIO& io = ImGui::GetIO();
    DropList& drop = *drop_;
    const int count = int(drop.items.size());
    const int shown = std::min(count, kDropVisible);
    const float h = float(shown) * kDropItem + 50;
    float top = std::clamp(drop.top - 14, 40.0f, kBodyBottom + 22 - h);
    const ImVec2 min = At(kDropLeft, top), max = At(kDropLeft + kDropWidth, top + h);
    ui::DrawPanel(dl, min, max, skin_);
    const bool free = !box_;
    if (free && ImGui::IsMouseHoveringRect(min, max) && io.MouseWheel != 0) {
        drop.scroll = std::clamp(drop.scroll - int(io.MouseWheel), 0, std::max(0, count - shown));
    }
    float y = top + 26;
    // the bar, in the list's own space so it scrolls with the choices
    const float sel_y = top + 26 + float(drop.selected) * kDropItem;
    const Rect bar = drop.glide.Follow(ToRect(At(kDropLeft + 22, sel_y), At(kDropLeft + kDropWidth - 22, sel_y + kDropItem)),
                                       ImGui::GetTime(), At(0, -float(drop.scroll) * kDropItem).y - At(0, 0).y);
    dl->PushClipRect(At(kDropLeft, top + 26), At(kDropLeft + kDropWidth, top + 26 + float(shown) * kDropItem), true);
    DrawHighlight(dl, RectMin(bar), RectMax(bar), skin_, Px(3));
    dl->PopClipRect();
    for (int i = drop.scroll; i < drop.scroll + shown && i < count; i++) {
        const ChoiceItem& item = drop.items[size_t(i)];
        const ImVec2 imin = At(kDropLeft + 22, y), imax = At(kDropLeft + kDropWidth - 22, y + kDropItem);
        SplitByBar(dl, imin, imax, bar, [&](bool lit) {
            if (item.current) dl->AddRectFilled(ImVec2(imin.x, imin.y + Px(6)), ImVec2(imin.x + Px(4), imax.y - Px(6)),
                                                lit ? color::kOnYellow : color::kYellow);
            float tag_w = 0;
            if (item.is_default) {
                tag_w = TextWidth(kCaps(text::kChip), "Default") + Px(12);
                PaintText(dl, ImVec2(imax.x - tag_w, imin.y + Px(9)), kCaps(text::kChip),
                          lit ? color::kOnYellow : IM_COL32(159, 166, 184, 255), "Default");
            }
            PaintText(dl, ImVec2(imin.x + Px(14), imin.y + Px(6)), kPlain(22), lit ? color::kOnYellow : color::kText,
                      item.label, imax.x - imin.x - Px(20) - tag_w);
        });
        if (free && ImGui::IsMouseHoveringRect(imin, imax)) {
            if (MouseMoved(io)) drop.selected = i;
            if (Clicked()) {
                PickDrop(i);
                return;
            }
        }
        y += kDropItem;
    }
    if (count > shown) {
        // where the list is
        const float track = float(shown) * kDropItem;
        const float th = std::max(track * float(shown) / float(count), 20.0f);
        const float ty = top + 26 + (track - th) * float(drop.scroll) / float(count - shown);
        dl->AddRectFilled(At(kDropLeft + kDropWidth - 16, ty), At(kDropLeft + kDropWidth - 13, ty + th),
                          IM_COL32(255, 255, 255, 120), Px(2));
    }
    // a click outside closes it
    if (free && Clicked() && !ImGui::IsMouseHoveringRect(min, max)) {
        drop_.reset();
    }
}

void SettingsScreen::DrawHelp(ImDrawList* dl, ImGuiIO& io) {
    const Row* row = SelectedRow();
    std::vector<HelpItem> items;
    const std::string back_to_parent = "Back to " + std::string(CategoryName(ParentOf(category_)));
    if (box_) {
        items = {{HelpButton::kA, "Select"}};
        if (box_->cancel >= 0) items.push_back({HelpButton::kB, "Back"});
    } else if (typing_) {
        items = {{HelpButton::kA, "Type"}, {HelpButton::kB, "Cancel"}, {HelpButton::kX, "Delete"},
                 {HelpButton::kY, "Space"}};
    } else if (drop_) {
        items = {{HelpButton::kA, "Pick"}, {HelpButton::kB, "Cancel"}};
    } else if (capture_) {
        items = {{HelpButton::kB, "Cancel"}};
    } else if (focus_ == Focus::kCategories && !search_) {
        items = {{HelpButton::kA, "Open"},
                 {HelpButton::kB, FindSettingsPage(category_)     ? back_to_parent
                                  : host_.where == Where::kInGame ? std::string("Back to pause")
                                  : host_.back_label                ? host_.back_label()
                                                                    : std::string("Back to menu")},
                 {HelpButton::kX, "Search"}};
    } else {
        const bool undo = row && row->kind == RowKind::kControl && row->control == Control::kLowestDelay &&
                          !undo_.empty();
        items = {{HelpButton::kA, "Change"},
                 {HelpButton::kB, search_                         ? "Close search"
                                  : FindSettingsPage(category_) ? back_to_parent
                                                                : "Back"},
                 {HelpButton::kY, undo ? "Undo" : "Reset"},
                 {HelpButton::kX, search_ ? "Type more" : "Search"}};
        // a row that only tells has nothing to change or reset
        if (row && row->kind == RowKind::kControl && row->control == Control::kSpeakers) {
            std::erase_if(items, [](const auto& item) {
                return item.button == HelpButton::kA || item.button == HelpButton::kY;
            });
        }
    }
    const bool play = host_.where == Where::kLauncher && !typing_ && !box_ && !capture_;
    const int hovered = DrawHelpBar(dl, ImVec2(0, At(0, kHelpTop).y), ImVec2(io.DisplaySize.x, io.DisplaySize.y),
                                    items, keyboard_hints_, play, skin_);
    if (host_.where == Where::kInGame && !typing_ && !box_ && !capture_) {
        // in game, Start (F5) is back to the game from anywhere in here
        const char* hint = keyboard_hints_ ? "F5 returns to the game" : "Start returns to the game";
        const TextStyle style = kCaps(20);
        const float bar_top = At(0, kHelpTop).y;
        PaintText(dl,
                  ImVec2(io.DisplaySize.x - Px(28) - TextWidth(style, hint),
                         (bar_top + io.DisplaySize.y) * 0.5f - Px(20) * 0.5f),
                  style, color::kSoft, hint);
    }
    // the click that cancelled waiting for a key did only that
    if (hovered < 0 || !ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
        ImGui::GetFrameCount() == capture_ended_frame_) {
        return;
    }
    if (hovered == kHelpPlay) {
        Handle(Action::kPlay);
        return;
    }
    switch (items[size_t(hovered)].button) {
    case HelpButton::kA: Handle(Action::kSelect); break;
    case HelpButton::kB:
    case HelpButton::kBack: Handle(Action::kBack); break;
    case HelpButton::kX: Handle(Action::kSecondary); break;
    case HelpButton::kY: Handle(Action::kReset); break;
    case HelpButton::kBumpers: Handle(Action::kNextCategory); break;
    case HelpButton::kStart: Handle(Action::kPlay); break;
    }
}

}
