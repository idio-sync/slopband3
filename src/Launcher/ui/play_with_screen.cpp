#include "play_with_screen.h"
#include <algorithm>
#include <utility>
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

constexpr const char* kAutoStrum = "auto_strum";
constexpr const char* kContinue = "continue";

}

PlayWithScreen::PlayWithScreen(Skin& skin, PlayWithHost host) : skin_(skin), host_(std::move(host)) {}

void PlayWithScreen::Show() {
    input_.Show();
    const bool gamepad = host_.gamepad && host_.gamepad();
    chosen_ = host_.first && host_.first() ? PlayWithAtFirst(host_.settings, gamepad)
                                           : PlayWithNow(host_.settings, gamepad);
    auto_strum_ = host_.settings.value("gamepad_auto_strum") == "true";
    // what's chosen will do for most: one press goes on
    board_.Reset(kContinue);
}

std::vector<Card> PlayWithScreen::Cards() const {
    constexpr float kTop = 196, kTall = 190, kGap = 20, kLeft = 40, kWide = 1200;
    std::vector<Card> cards;
    const std::vector<PlayWith> ways = PlayWithChoices(host_.settings);
    const float width = (kWide - kGap * float(ways.size() - 1)) / float(ways.size());
    for (size_t i = 0; i < ways.size(); i++) {
        const PlayWith way = ways[i];
        const bool keyboard = way == PlayWith::kKeyboard;
        // the buttons as they'd be with it
        const auto settings = SettingsFor(way, host_.settings);
        const auto label = [&](std::string_view setting) {
            const auto it = std::ranges::find(settings, setting, &std::pair<std::string, std::string>::first);
            const std::string value = it != settings.end() ? it->second : host_.settings.value(setting);
            std::string text = host_.label ? host_.label(setting, value) : value;
            // a key that's also a menu's ("1, Space"): the one to play with
            if (keyboard) text = text.substr(0, text.find(','));
            return text;
        };
        const float x = kLeft + float(i) * (width + kGap);
        Card c{.id = "way" + std::to_string(int(way)),
               .at = {x, kTop, x + width, kTop + kTall},
               .title = std::string(PlayWithName(way)),
               .text = keyboard ? "Strum with " + label("keybind_dpad_up") + " and " + label("keybind_dpad_down") + "."
                                : "Gamepad frets. Strum with " + label("gamepad_strum_up") + " / down.",
               .mark = way == chosen_ ? "Chosen" : "",
               .chosen = way == chosen_};
        for (const std::string_view fret : keyboard ? kKeyboardFrets : kGamepadFrets) c.frets.push_back(label(fret));
        cards.push_back(std::move(c));
    }
    const float y = kTop + kTall + kGap, middle = kLeft + (kWide - kGap) / 2;
    cards.push_back({.id = kAutoStrum,
                     .at = {kLeft, y, middle, y + 84},
                     .title = "Auto-strum",
                     .text = "Press frets to hit notes automatically -- no strumming needed.",
                     .mark = auto_strum_ ? "On" : "Off",
                     .mark_off = !auto_strum_});
    cards.push_back({.id = kContinue,
                     .look = Card::Look::kButton,
                     .at = {middle + kGap, y, kLeft + kWide, y + 84},
                     .title = "Continue"});
    return cards;
}

void PlayWithScreen::Activate(const std::string& id) {
    if (id == kContinue) {
        Continue();
    } else if (id == kAutoStrum) {
        auto_strum_ = !auto_strum_;
    } else {
        for (const PlayWith way : PlayWithChoices(host_.settings)) {
            if (id == "way" + std::to_string(int(way))) chosen_ = way;
        }
    }
}

void PlayWithScreen::Continue() {
    auto settings = SettingsFor(chosen_, host_.settings);
    settings.emplace_back("gamepad_auto_strum", auto_strum_ ? "true" : "false");
    if (host_.done) host_.done(settings);
}

void PlayWithScreen::Handle(Action action) {
    const std::vector<Card> cards = Cards();
    switch (action) {
    case Action::kUp:
    case Action::kDown:
    case Action::kLeft:
    case Action::kRight: board_.Move(cards, action); break;
    case Action::kSelect:
        if (const int at = board_.Selected(cards); at >= 0) Activate(cards[size_t(at)].id);
        break;
    case Action::kPlay: Continue(); break;
    case Action::kBack:
        if (host_.back) host_.back();
        break;
    default: break;
    }
}

void PlayWithScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    for (const Action a : input_.Read(pads)) Handle(a);
    const std::vector<Card> cards = Cards();
    const int at = board_.Selected(cards);

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##play_with", io, skin_);
    DrawSetupHeader(dl, page, skin_, "Your controls", host_.steps ? host_.steps() : std::nullopt);
    DrawPageText(dl, page, 40, 152, 1200, "No instrument detected. How do you want to play guitar and bass?",
                 color::kBody);
    const int clicked = board_.Draw(dl, page, io, input_, skin_, cards, true);
    DrawPageText(dl, page, 40, 508, 1200,
                 "Rock Band guitars, drums, and keyboards work automatically. Customize individual buttons in "
                 "Settings > Controllers.",
                 color::kMuted);

    const std::string id = at < 0 ? "" : cards[size_t(at)].id;
    const HelpItem help[] = {{HelpButton::kA, id == kContinue ? "Continue" : id == kAutoStrum ? "Change" : "Choose"},
                             {HelpButton::kB, host_.back_label ? host_.back_label() : std::string("Back")}};
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false,
                                    skin_);
    if (clicked >= 0) {
        Activate(cards[size_t(clicked)].id);
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

}
