#include "profiles_screen.h"
#include <algorithm>
#include <cmath>
#include "keyboard_actions.h"
#include "keyboard_panel.h"
#include "screen_kit.h"
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// the name keyboard's container, as the Rooms menu's (rooms_screen.cpp), at 1280x720
constexpr float kKeysLeft = 470, kKeysWidth = 340, kKeysTop = 110;
constexpr float kHelpTop = 664;

std::string PlayerName(int pad) { return "Player " + std::to_string(pad + 1); }

}  // namespace

ProfilesScreen::ProfilesScreen(Skin& skin, ProfilesHost host) : skin_(skin), host_(std::move(host)) {}

void ProfilesScreen::ShowSignIn() {
    from_game_ = true;
    changed_ = false;
    fade_start_ = -2;
    OpenSignIn(std::nullopt);
}

void ProfilesScreen::ShowPlayers() {
    from_game_ = false;
    changed_ = false;
    fade_start_ = -1;
    OpenPlayers();
}

void ProfilesScreen::Restart() {
    for (auto& p : pad_actions_) p = PadActions{};
    shown_frame_ = ImGui::GetFrameCount();
}

bool ProfilesScreen::Signed(int pad) const { return host_.on_pad && host_.on_pad(pad).has_value(); }

int ProfilesScreen::KeyboardPad() const {
    if (target_) return *target_;
    for (int pad = 0; pad < profiles::kPads; pad++) {
        if (!Signed(pad)) return pad;
    }
    return -1;
}

void ProfilesScreen::OpenSignIn(std::optional<int> pad) {
    mode_ = Mode::kSignIn;
    target_ = pad;
    choices_.clear();
    Box box{.title = "Sign In"};
    box.lines.push_back(pad ? "Pick the profile for " + PlayerName(*pad) + "."
                            : "Pick a profile with the controller it's for.");
    const profiles::Store store = host_.store ? host_.store() : profiles::Store{};
    // free ones first, then those another controller has: ones that can move,
    // then ones whose players are in the band (only in the box the game asked for)
    std::vector<Choice> movable, playing;
    for (const profiles::Profile& p : store.profiles) {
        Choice choice{.xuid = p.xuid, .name = p.name};
        for (int i = 0; i < profiles::kPads; i++) {
            const auto on = host_.on_pad ? host_.on_pad(i) : std::nullopt;
            if (on && on->xuid == p.xuid) choice.held_by = i;
        }
        if (choice.held_by < 0) {
            choices_.push_back(std::move(choice));
        } else if (from_game_ && host_.move) {
            choice.playing = host_.playing && host_.playing(choice.held_by);
            (choice.playing ? playing : movable).push_back(std::move(choice));
        }
    }
    choices_.insert(choices_.end(), movable.begin(), movable.end());
    choices_.insert(choices_.end(), playing.begin(), playing.end());
    const bool any_held = !movable.empty() || !playing.empty();
    for (const Choice& choice : choices_) {
        box.options.push_back(choice.name);
        box.dimmed.push_back(choice.playing);
        // a detailed box only when it has ones on other controllers, to say whose
        if (!any_held) continue;
        if (choice.held_by < 0) {
            box.details.push_back("");
        } else if (choice.playing) {
            box.details.push_back("Playing as " + PlayerName(choice.held_by));
        } else {
            box.details.push_back("On " + PlayerName(choice.held_by) + ", who dropped out: picking it moves it here");
        }
    }
    box.options.push_back("New Profile");
    box.options.push_back("Back");
    if (any_held) {
        box.details.push_back("");
        box.details.push_back("");
    }
    box.cancel = int(box.options.size()) - 1;
    box_ = std::move(box);
    Restart();
}

void ProfilesScreen::OpenPlayers() {
    mode_ = Mode::kPlayers;
    target_.reset();
    Box box{.title = "Profiles"};
    const bool locked = host_.in_song && host_.in_song();
    if (locked) box.lines.push_back("Profiles can't change during a song.");
    for (int pad = 0; pad < profiles::kPads; pad++) {
        const auto on = host_.on_pad ? host_.on_pad(pad) : std::nullopt;
        box.options.push_back(PlayerName(pad));
        box.details.push_back(on ? on->name : "Not signed in");
    }
    box.options.push_back("Back");
    box.details.push_back("");
    box.cancel = profiles::kPads;
    box.selected = std::clamp(pad_, 0, profiles::kPads - 1);
    box_ = std::move(box);
    Restart();
}

void ProfilesScreen::OpenPlayer(int pad) {
    mode_ = Mode::kPlayer;
    pad_ = pad;
    const auto on = host_.on_pad ? host_.on_pad(pad) : std::nullopt;
    Box box{.title = PlayerName(pad)};
    if (on) {
        box.lines.push_back("Signed in as " + on->name + ".");
        box.options = {"Switch Profile", "Sign Out", "Cancel"};
    } else {
        box.lines.push_back("Not signed in.");
        box.options = {"Sign In", "Cancel"};
    }
    box.cancel = int(box.options.size()) - 1;
    box_ = std::move(box);
    Restart();
}

void ProfilesScreen::OpenName(int pad) {
    mode_ = Mode::kName;
    pad_ = pad;
    box_.reset();
    keyboard_.Open("", profiles::kMaxNameLength);
    Restart();
    ShowSteamKeyboard();
}

void ProfilesScreen::Back() { Act(-1, Action::kBack); }

void ProfilesScreen::Close() {
    box_.reset();
    mode_ = Mode::kSignIn;
    if (host_.closed) host_.closed(std::exchange(changed_, false));
}

void ProfilesScreen::Act(int pad, Action action) {
    if (mode_ == Mode::kName) {
        Typed(keyboard_.Handle(action));
        return;
    }
    if (!box_) return;
    // the pause menu's Profiles: Start or B goes back from the first box
    if (action == Action::kPlay) action = Action::kBack;
    if (const auto picked = StepBox(*box_, action)) Picked(pad, *picked);
}

void ProfilesScreen::Picked(int pad, int choice) {
    switch (mode_) {
    case Mode::kSignIn: {
        const int back = int(choices_.size()) + 1;
        if (choice == back) {
            // from the pause menu's player: back to the players; else to the game
            if (target_) {
                OpenPlayers();
            } else {
                Close();
            }
            return;
        }
        int for_pad = target_ ? *target_ : (pad < 0 ? KeyboardPad() : pad);
        if (!target_ && for_pad >= 0 && Signed(for_pad)) {
            box_->lines = {PlayerName(for_pad) + " is signed in already: pick with the controller "
                           "you're signing in."};
            return;
        }
        if (for_pad < 0) {
            box_->lines = {"Every player is signed in already."};
            return;
        }
        if (choice == int(choices_.size())) {
            OpenName(for_pad);
            return;
        }
        const Choice& picked = choices_[size_t(choice)];
        if (picked.playing) {
            box_->lines = {picked.name + " is playing as " + PlayerName(picked.held_by) + ". To use it here, " +
                           PlayerName(picked.held_by) + " drops out first, or signs it out in the pause menu's "
                           "Profiles."};
            return;
        }
        std::string error;
        if (picked.held_by >= 0) {
            error = host_.move ? host_.move(for_pad, picked.xuid) : "Profiles can't move here";
        } else if (host_.sign_in) {
            error = host_.sign_in(for_pad, picked.xuid);
        }
        if (!error.empty()) {
            box_->lines = {error + "."};
            return;
        }
        changed_ = true;
        if (target_) {
            pad_ = for_pad;
            OpenPlayers();
        } else {
            Close();
        }
        return;
    }
    case Mode::kPlayers:
        if (choice >= profiles::kPads) {
            Close();
            return;
        }
        if (host_.in_song && host_.in_song()) return;
        pad_ = choice;
        OpenPlayer(choice);
        return;
    case Mode::kPlayer: {
        const bool on = Signed(pad_);
        const int cancel = int(box_->options.size()) - 1;
        if (choice == cancel) {
            OpenPlayers();
            return;
        }
        if (choice == 0) {
            OpenSignIn(pad_);
            return;
        }
        // Sign Out
        if (on) {
            const std::string error = host_.sign_out ? host_.sign_out(pad_) : "";
            if (!error.empty()) {
                box_->lines = {error + "."};
                return;
            }
            changed_ = true;
        }
        OpenPlayers();
        return;
    }
    case Mode::kName: break;
    }
}

void ProfilesScreen::Typed(OnScreenKeyboard::Result result) {
    if (result == OnScreenKeyboard::Result::kCancelled) {
        OpenSignIn(target_);
        return;
    }
    if (result != OnScreenKeyboard::Result::kDone) return;
    uint64_t xuid = 0;
    const std::string name = keyboard_.Text();
    std::string error = host_.create ? host_.create(name, &xuid) : "Profiles can't be made here";
    if (error.empty() && host_.sign_in) error = host_.sign_in(pad_, xuid);
    if (!error.empty()) {
        // back to the profiles, the box saying why
        OpenSignIn(target_);
        box_->lines = {error + "."};
        return;
    }
    changed_ = true;
    if (target_) {
        OpenPlayers();
    } else {
        Close();
    }
}

void ProfilesScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads, std::span<const int> pad_users) {
    const bool first = ImGui::GetFrameCount() <= shown_frame_ + 1;
    const double now = NowSeconds();
    // each controller's own actions, so a pick knows whose it was
    std::vector<std::pair<int, Action>> actions;
    for (size_t i = 0; i < pads.size() && i < pad_users.size(); i++) {
        const int pad = pad_users[i];
        if (pad < 0 || pad >= profiles::kPads) continue;
        for (const Action a : pad_actions_[size_t(pad)].Step(pads[i], now)) actions.emplace_back(pad, a);
    }
    if (!actions.empty()) keyboard_hints_ = false;
    if (!first) {
        if (mode_ == Mode::kName) {
            bool edited = false;
            const OnScreenKeyboard::Result r = TypeIntoKeyboard(keyboard_, io, edited);
            if (edited) keyboard_hints_ = true;
            if (r != OnScreenKeyboard::Result::kNone) {
                Typed(r);
            } else {
                for (const Action a : KeyboardActions()) {
                    if (a == Action::kUp || a == Action::kDown || a == Action::kLeft || a == Action::kRight ||
                        a == Action::kPlay) {
                        actions.emplace_back(-1, a);
                    }
                }
            }
        } else {
            const std::vector<Action> keys = KeyboardActions();
            if (!keys.empty()) keyboard_hints_ = true;
            for (const Action a : keys) actions.emplace_back(-1, a);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) actions.emplace_back(-1, Action::kBack);
        }
    }
    for (const auto& [pad, action] : actions) {
        Act(pad, action);
        // closed by it
        if (!box_ && mode_ != Mode::kName) return;
    }

    const Page page = PageFor(io);
    const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !first;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin("band3##profiles_screen", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // the game, darkened, fading in when it opens over the game
        const double t = ImGui::GetTime();
        if (fade_start_ == -2) fade_start_ = t;
        const float dark = fade_start_ < 0 ? 1.0f : FadeIn(fade_start_, t);
        dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, int(158 * dark)));
        if (mode_ == Mode::kName) {
            const float inner = kKeysWidth - 60;
            const float key = (inner - 2.0f * float(keyboard_.Columns() - 1)) / float(keyboard_.Columns());
            const float height = 30 + (text::kPanelHeading + 4) + 22 + 52 +
                                 float(keyboard_.RowCount()) * (key + 2) + 10 + 2 * text::kBodyLine + 26;
            DrawPanel(dl, page.At(kKeysLeft, kKeysTop), page.At(kKeysLeft + kKeysWidth, kKeysTop + height), skin_);
            const OnScreenKeyboard::Result r = DrawKeyboardPanel(
                dl, page, keyboard_,
                KeyboardPanel{.heading = "New Profile",
                              .hint = "Up to 15 letters, digits and spaces.",
                              .x = kKeysLeft + 30,
                              .y = kKeysTop + 30,
                              .width = inner},
                skin_, clicked);
            if (r != OnScreenKeyboard::Result::kNone) Typed(r);
            const HelpItem help[] = {{HelpButton::kA, keyboard_hints_ ? "Done" : "Type"}, {HelpButton::kB, "Cancel"}};
            DrawHelpBar(dl, ImVec2(0, page.At(0, kHelpTop).y), io.DisplaySize, help, keyboard_hints_, false, skin_);
        } else if (box_) {
            const int option = DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin_);
            if (option >= 0 && moved) box_->selected = option;
            const HelpItem help[] = {{HelpButton::kA, "Select"}, {HelpButton::kB, "Back"}};
            const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, kHelpTop).y), io.DisplaySize, help,
                                            keyboard_hints_, false, skin_);
            if (option >= 0 && clicked) {
                box_->selected = option;
                Act(-1, Action::kSelect);
            } else if (hovered >= 0 && clicked) {
                Act(-1, hovered == 0 ? Action::kSelect : Action::kBack);
            }
        }
    }
    ImGui::End();
}

}  // namespace band3::launcher::ui
