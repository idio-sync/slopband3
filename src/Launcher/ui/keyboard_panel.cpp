#include "keyboard_panel.h"
#include <imgui_internal.h>
#include <cmath>
#include <string>
#include <vector>
#include <SDL3/SDL_misc.h>
#include "src/Launcher/launcher_style.h"
#include "src/steam_deck.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

std::string Utf8(unsigned int c) {
    std::string out;
    if (c < 0x80) {
        out += char(c);
    } else if (c < 0x800) {
        out += char(0xC0 | (c >> 6));
        out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += char(0xE0 | (c >> 12));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    } else {
        out += char(0xF0 | (c >> 18));
        out += char(0x80 | ((c >> 12) & 0x3F));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    }
    return out;
}

bool Continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

constexpr float kKeyGap = 2, kEntryLine = 26;

float KeyWidth(const OnScreenKeyboard& keyboard, const KeyboardPanel& look) {
    return (look.width - kKeyGap * float(keyboard.Columns() - 1)) / float(keyboard.Columns());
}

float KeyHeight(const OnScreenKeyboard& keyboard, const KeyboardPanel& look) {
    return look.key_height > 0 ? look.key_height : KeyWidth(keyboard, look);
}

float EntryHeight(const KeyboardPanel& look) { return 40 + float(look.lines - 1) * kEntryLine; }

}

float KeyboardPanelHeight(const OnScreenKeyboard& keyboard, const KeyboardPanel& look, int hint_lines) {
    return (text::kPanelHeading + 4) + 22 + EntryHeight(look) + 12 +
           float(keyboard.RowCount()) * (KeyHeight(keyboard, look) + kKeyGap) + 10 +
           float(hint_lines) * text::kBodyLine;
}

OnScreenKeyboard::Result DrawKeyboardPanel(ImDrawList* dl, const Page& page, OnScreenKeyboard& keyboard,
                                           const KeyboardPanel& look, const Skin& skin, bool clicks) {
    const ImGuiIO& io = ImGui::GetIO();
    float y = look.y;
    const float x = look.x, width = look.width;
    for (const std::string& line : WrapText(kCaps(text::kPanelHeading), look.heading, Px(width))) {
        PaintText(dl, page.At(x, y), kCaps(text::kPanelHeading), color::kText, line);
        y += text::kPanelHeading + 4;
    }
    DrawRule(dl, page.At(x, y + 6), page.At(x + width, y + 10), skin);
    y += 22;

    // the entry, its end in sight where the typing is
    const float entry_height = EntryHeight(look);
    const ImVec2 emin = page.At(x, y), emax = page.At(x + width, y + entry_height);
    dl->AddRectFilled(emin, emax, IM_COL32(0, 0, 0, 140));
    dl->AddLine(emin, ImVec2(emax.x, emin.y), IM_COL32(255, 255, 255, 178), Px(2));
    dl->AddLine(ImVec2(emin.x, emax.y), emax, IM_COL32(255, 255, 255, 178), Px(2));
    std::string shown = keyboard.Text();
    if (look.secret) {
        shown.clear();
        for (const char c : keyboard.Text()) {
            if (!Continuation(c)) shown += "\xE2\x80\xA2";
        }
    }
    const TextStyle entry = kPlain(22);
    float line_y = y + 9;
    if (look.lines > 1) {
        const std::vector<std::string> wrapped = WrapText(entry, shown, Px(width - 24));
        const size_t first = wrapped.size() > size_t(look.lines) ? wrapped.size() - size_t(look.lines) : 0;
        for (size_t i = first; i + 1 < wrapped.size(); i++) {
            PaintText(dl, page.At(x + 10, line_y), entry, color::kText, wrapped[i]);
            line_y += kEntryLine;
        }
        shown = wrapped.empty() ? std::string() : wrapped.back();
    }
    while (!shown.empty() && TextWidth(entry, shown) > Px(width - 24)) {
        size_t cut = 1;
        while (cut < shown.size() && Continuation(shown[cut])) cut++;
        shown.erase(0, cut);
    }
    // selected: on the yellow bar, as the key the controller is on
    const bool selected_text = keyboard.AllSelected();
    if (selected_text) {
        const ImVec2 at = page.At(x + 10, line_y);
        dl->AddRectFilled(ImVec2(at.x - Px(3), at.y - Px(2)),
                          ImVec2(at.x + TextWidth(entry, shown) + Px(3), at.y + Px(24)), color::kYellow, Px(2));
    }
    const float tw = PaintText(dl, page.At(x + 10, line_y), entry, selected_text ? color::kOnYellow : color::kText,
                               shown);
    if (std::fmod(NowSeconds(), 1.0) < 0.6) {
        const ImVec2 c = page.At(x + 12, line_y);
        dl->AddRectFilled(ImVec2(c.x + tw, c.y), ImVec2(c.x + tw + Px(2), c.y + Px(22)), color::kYellow);
    }
    y += entry_height + 12;

    // the keys
    OnScreenKeyboard::Result result = OnScreenKeyboard::Result::kNone;
    const float gap = kKeyGap;
    const float key = KeyWidth(keyboard, look), key_height = KeyHeight(keyboard, look);
    const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    for (int i = 0; i < keyboard.KeyCount(); i++) {
        const OnScreenKeyboard::KeyInfo k = keyboard.Key(i);
        const float kx = x + float(k.column) * (key + gap);
        const float ky = y + float(k.row) * (key_height + gap);
        const ImVec2 min = page.At(kx, ky);
        const ImVec2 max = page.At(kx + key * float(k.span) + gap * float(k.span - 1), ky + key_height);
        const bool selected = i == keyboard.Selected();
        if (selected) {
            DrawHighlight(dl, min, max, skin, Px(3));
        } else {
            dl->AddRectFilled(min, max, IM_COL32(255, 255, 255, 16), Px(3));
            dl->AddRect(min, max, IM_COL32(255, 255, 255, 30), Px(3), 0, std::max(1.0f, Px(1)));
        }
        std::string label = k.label;
        // the case key says what it switches to
        if (k.span > 1 && label == "abc/ABC") label = keyboard.Upper() ? "abc" : "ABC";
        const TextStyle style =
            k.span > 1 ? kCaps(text::kChip + 2) : (keyboard.Upper() ? kCaps(22) : kPlain(22));
        const float lw = TextWidth(style, label);
        const float lh = k.span > 1 ? text::kChip + 2 : 22;
        PaintText(dl, ImVec2((min.x + max.x - lw) * 0.5f, (min.y + max.y) * 0.5f - Px(lh) * 0.5f), style,
                  selected ? color::kOnYellow : color::kText, label);
        if (ImGui::IsMouseHoveringRect(min, max)) {
            if (moved) keyboard.Select(i);
            if (clicks && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) result = keyboard.Press(i);
        }
    }
    y += float(keyboard.RowCount()) * (key_height + gap) + 10;
    for (const std::string& line : WrapText(kPlain(text::kBody), look.hint, Px(width))) {
        PaintText(dl, page.At(x, y), kPlain(text::kBody), color::kMuted, line);
        y += text::kBodyLine;
    }
    return result;
}

OnScreenKeyboard::Result TypeIntoKeyboard(OnScreenKeyboard& keyboard, ImGuiIO& io, bool& edited) {
    // the SDK starts the system's text input for the frame that asks for it
    ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
    edited = false;
    for (const ImWchar c : io.InputQueueCharacters) {
        if (c >= 0x20 && c != 0x7F) {
            keyboard.Type(Utf8(c));
            edited = true;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace, true)) {
        keyboard.Backspace();
        edited = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        return OnScreenKeyboard::Result::kDone;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return OnScreenKeyboard::Result::kCancelled;
    return OnScreenKeyboard::Result::kNone;
}

void ShowSteamKeyboard() {
    if (steam_deck::IsSteamDeck()) SDL_OpenURL("steam://open/keyboard");
}

}
