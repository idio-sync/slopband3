#include "ready_screen.h"
#include <utility>
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

constexpr const char* kPlayCard = "play";

}

ReadyScreen::ReadyScreen(Skin& skin, ReadyHost host) : skin_(skin), host_(std::move(host)) {}

void ReadyScreen::Show() {
    input_.Show();
    rows_ = host_.rows ? host_.rows() : std::vector<ReadyRow>();
    problem_ = host_.problem ? host_.problem() : std::string();
    board_.Reset(kPlayCard);
}

// the rows, then Play and Main menu
std::vector<Card> ReadyScreen::Cards() const {
    constexpr float kLeft = 40, kRight = 1240, kTop = 168, kRow = 64;
    std::vector<Card> cards;
    float y = kTop;
    for (const ReadyRow& r : rows_) {
        cards.push_back({.id = r.name,
                         .look = Card::Look::kRow,
                         .at = {kLeft, y, kRight, y + kRow},
                         .title = r.name,
                         .text = r.value,
                         .action = r.action});
        y += kRow;
    }
    y += 28;
    cards.push_back({.id = kPlayCard, .look = Card::Look::kBig, .at = {kLeft, y, 620, y + 88}, .title = "Play"});
    cards.push_back(
        {.id = "menu", .look = Card::Look::kButton, .at = {640, y, kRight, y + 88}, .title = "Main menu"});
    return cards;
}

void ReadyScreen::Activate(int card) {
    if (card < 0) return;
    if (size_t(card) < rows_.size()) {
        // picking may show another screen, and these rows again after it
        const auto pick = rows_[size_t(card)].pick;
        if (pick) pick();
        return;
    }
    const auto& then = size_t(card) == rows_.size() ? host_.play : host_.menu;
    if (then) then();
}

void ReadyScreen::Handle(Action action) {
    const std::vector<Card> cards = Cards();
    switch (action) {
    case Action::kUp:
    case Action::kDown:
    case Action::kLeft:
    case Action::kRight: board_.Move(cards, action); break;
    case Action::kSelect: Activate(board_.Selected(cards)); break;
    case Action::kPlay:
        if (host_.play) host_.play();
        break;
    case Action::kBack:
        if (host_.menu) host_.menu();
        break;
    default: break;
    }
}

void ReadyScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    for (const Action a : input_.Read(pads)) Handle(a);
    const std::vector<Card> cards = Cards();
    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##ready", io, skin_);
    DrawSetupHeader(dl, page, skin_, "Ready to play", host_.steps ? host_.steps() : std::nullopt);
    const int clicked = board_.Draw(dl, page, io, input_, skin_, cards, true);
    float y = cards.back().at.y1 + 24;
    if (!problem_.empty()) y += DrawPageText(dl, page, 40, y, 1200, problem_, color::kBad) + 8;
    DrawPageText(dl, page, 40, y, 1200,
                 "To open the settings during the game, press Escape or click both sticks and hold them.", color::kMuted);

    const int at = board_.Selected(cards);
    const HelpItem help[] = {
        {HelpButton::kA, at >= 0 && size_t(at) < rows_.size() ? rows_[size_t(at)].action : std::string("Select")},
        {HelpButton::kB, "Main menu"}};
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false,
                                    skin_);
    if (clicked >= 0) {
        Activate(clicked);
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

}
