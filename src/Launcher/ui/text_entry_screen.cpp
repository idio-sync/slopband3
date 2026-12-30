#include "text_entry_screen.h"
#include <algorithm>
#include <utility>
#include <vector>
#include "keyboard_actions.h"
#include "keyboard_panel.h"
#include "screen_kit.h"
#include "src/Launcher/launcher_style.h"
#include "theme.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// at 1280x720: as wide as the other name entries (profiles_screen.cpp), in the
// middle of the space over the help bar
constexpr float kWidth = 340, kPad = 30;
constexpr float kLeft = (1280 - kWidth) * 0.5f;
constexpr float kHelpTop = 664;

}

TextEntryScreen::TextEntryScreen(Skin& skin, std::function<void(const std::optional<std::string>&)> finished)
    : skin_(skin), finished_(std::move(finished)) {}

void TextEntryScreen::Show(TextEntry entry) {
    entry_ = std::move(entry);
    if (entry_.title.empty()) entry_.title = "Enter Text";
    keyboard_.Open(entry_.text, entry_.max_length);
    if (entry_.selected) keyboard_.SelectAll();
    pads_ = PadActions{};
    open_ = true;
    shown_frame_ = ImGui::GetFrameCount();
    fade_start_ = ImGui::GetTime();
    ShowSteamKeyboard();
}

void TextEntryScreen::Back() { Handle(OnScreenKeyboard::Result::kCancelled); }

void TextEntryScreen::Handle(OnScreenKeyboard::Result result) {
    if (!open_ || result == OnScreenKeyboard::Result::kNone) return;
    open_ = false;
    std::optional<std::string> text;
    if (result == OnScreenKeyboard::Result::kDone) text = keyboard_.Text();
    if (finished_) finished_(text);
}

void TextEntryScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    const bool first = ImGui::GetFrameCount() <= shown_frame_ + 1;
    std::vector<Action> actions = pads_.Step(pads, NowSeconds());
    if (!actions.empty()) keyboard_hints_ = false;
    if (!first) {
        // a plugged-in keyboard types; the arrows still move over the keys
        bool edited = false;
        const OnScreenKeyboard::Result typed = TypeIntoKeyboard(keyboard_, io, edited);
        if (edited) keyboard_hints_ = true;
        Handle(typed);
        for (const Action a : KeyboardActions()) {
            if (a == Action::kUp || a == Action::kDown || a == Action::kLeft || a == Action::kRight) {
                actions.push_back(a);
            }
        }
    }
    for (const Action a : actions) {
        if (open_) Handle(keyboard_.Handle(a));
    }
    if (!open_) return;

    const Page page = PageFor(io);
    const bool clicked = !first && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin("band3##text_entry_screen", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float dark = FadeIn(fade_start_, ImGui::GetTime());
        dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, int(158 * dark)));

        // as tall as DrawKeyboardPanel's lines and keys
        const float inner = kWidth - 2 * kPad;
        const float key = (inner - 2.0f * float(keyboard_.Columns() - 1)) / float(keyboard_.Columns());
        const size_t heading = WrapText(kCaps(text::kPanelHeading), entry_.title, Px(inner)).size();
        const size_t hint =
            entry_.description.empty() ? 0 : WrapText(kPlain(text::kBody), entry_.description, Px(inner)).size();
        const float height = kPad + float(heading) * (text::kPanelHeading + 4) + 22 + 52 +
                             float(keyboard_.RowCount()) * (key + 2) + (hint ? 10.0f : 0.0f) +
                             float(hint) * text::kBodyLine + kPad - 4;
        const float top = std::max(16.0f, (kHelpTop - height) * 0.5f);
        DrawPanel(dl, page.At(kLeft, top), page.At(kLeft + kWidth, top + height), skin_);
        const OnScreenKeyboard::Result pressed =
            DrawKeyboardPanel(dl, page, keyboard_,
                              KeyboardPanel{.heading = entry_.title,
                                            .hint = entry_.description,
                                            .x = kLeft + kPad,
                                            .y = top + kPad,
                                            .width = inner},
                              skin_, clicked);

        std::vector<HelpItem> help;
        if (keyboard_hints_) {
            help = {{HelpButton::kA, "Done"}, {HelpButton::kB, "Cancel"}};
        } else {
            help = {{HelpButton::kA, "Type"}, {HelpButton::kX, "Delete"}, {HelpButton::kB, "Cancel"},
                    {HelpButton::kStart, "Done"}};
        }
        const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, kHelpTop).y), io.DisplaySize, help,
                                        keyboard_hints_, false, skin_);
        OnScreenKeyboard::Result result = pressed;
        if (hovered >= 0 && clicked) {
            const HelpButton button = help[size_t(hovered)].button;
            result = keyboard_.Handle(button == HelpButton::kB                           ? Action::kBack
                                      : button == HelpButton::kX                         ? Action::kSecondary
                                      : button == HelpButton::kStart || keyboard_hints_ ? Action::kPlay
                                                                                         : Action::kSelect);
        }
        Handle(result);
    }
    ImGui::End();
}

}
