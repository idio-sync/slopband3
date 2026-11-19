#include "rooms_screen.h"
#include <algorithm>
#include <cmath>
#include "keyboard_actions.h"
#include "keyboard_panel.h"
#include "src/Input/instruments.h"
#include "src/Launcher/launcher_style.h"
#include "src/Net/liveless_rooms_protocol.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// the pause container's place and its items' (pause_screen.cpp's), at 1280x720
constexpr float kLeft = 450, kRight = 830;
constexpr float kTop = 150;
constexpr float kItemHeight = 44;
constexpr float kHelpTop = 664;
// the keyboard's container
constexpr float kKeysLeft = 470, kKeysWidth = 340, kKeysTop = 110;
// LAN GAMES' rows: a name over its players and address; the rows shown at once
constexpr float kLanRowHeight = 56;
constexpr int kLanRowsShown = 7;

}  // namespace

RoomsScreen::RoomsScreen(Skin& skin, RoomsHost host) : skin_(skin), host_(std::move(host)) {}

void RoomsScreen::Show(bool from_game) {
    fade_start_ = from_game ? -2 : -1;
    selected_ = 0;
    typing_ = false;
    lan_ = false;
    lan_only_ = false;
    wait_release_ = false;
    going_online_until_ = -1;
    note_.clear();
    glide_.Reset();
    Restart();
}

void RoomsScreen::ShowLan(bool from_game, bool going_online) {
    Show(from_game);
    if (going_online) going_online_until_ = ImGui::GetTime() + kGoingOnlineFor;
    OpenLan();
    lan_only_ = true;
    wait_release_ = true;
}

void RoomsScreen::Restart() {
    pads_ = PadActions{};
    shown_frame_ = ImGui::GetFrameCount();
}

bool RoomsScreen::Clicked() const {
    return ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::GetFrameCount() > shown_frame_;
}

void RoomsScreen::Back() { Handle(Action::kBack); }

void RoomsScreen::Handle(Action action) {
    if (typing_) {
        HandleTyping(keyboard_.Handle(action));
        return;
    }
    if (lan_) {
        HandleLan(action);
        return;
    }
    const int count = int(items_.size());
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        selected_ = MoveSelection(selected_, action == Action::kUp ? -1 : 1, count, true);
        break;
    case Action::kSelect:
        if (selected_ >= 0 && selected_ < count) Pick(items_[selected_]);
        break;
    case Action::kBack:
        if (host_.back) host_.back();
        break;
    default: break;
    }
}

void RoomsScreen::Pick(RoomsItem item) {
    switch (item) {
    case RoomsItem::kJoin:
        keyboard_.Open("", rooms::kMaxCodeLength, OnScreenKeyboard::Mode::kCode);
        typing_ = true;
        note_.clear();
        Restart();
        ShowSteamKeyboard();
        break;
    case RoomsItem::kLanGames: OpenLan(); break;
    case RoomsItem::kCheckPort:
        note_ = host_.check_port ? host_.check_port() : std::string();
        break;
    case RoomsItem::kReconnect:
        note_ = host_.reconnect ? host_.reconnect() : std::string();
        break;
    case RoomsItem::kClose:
        if (host_.back) host_.back();
        break;
    }
}

void RoomsScreen::OpenLan() {
    lan_ = true;
    lan_selected_ = 0;
    lan_session_ = 0;
    lan_first_ = 0;
    lan_glide_.Reset();
    // this frame's help and list draw from the rows
    RefreshLan();
    note_.clear();
    Restart();
}

void RoomsScreen::RefreshLan() {
    const lan::Status status = host_.lan_status ? host_.lan_status() : lan::Status{};
    lan_rows_ = LanRows(status);
    lan_line_ = LanShownLine(status, going_online_until_ >= 0 && ImGui::GetTime() < going_online_until_);
    // the host selected keeps the bar as others come and go above it
    const int count = int(lan_rows_.size());
    for (int i = 0; lan_session_ != 0 && i < count; i++) {
        if (lan_rows_[size_t(i)].session == lan_session_) lan_selected_ = i;
    }
    lan_selected_ = std::clamp(lan_selected_, 0, count - 1);
    lan_session_ = lan_rows_[size_t(lan_selected_)].session;
}

void RoomsScreen::HandleLan(Action action) {
    const int count = int(lan_rows_.size());
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        lan_selected_ = MoveSelection(lan_selected_, action == Action::kUp ? -1 : 1, count, true);
        if (lan_selected_ >= 0 && lan_selected_ < count) lan_session_ = lan_rows_[lan_selected_].session;
        break;
    case Action::kSelect: PickLan(lan_selected_); break;
    case Action::kBack:
        // opened on the list (the overshell's LAN Play): back where that was
        if (lan_only_) {
            if (host_.back) host_.back();
            break;
        }
        // back to the menu, LAN GAMES still selected
        lan_ = false;
        Restart();
        break;
    default: break;
    }
}

void RoomsScreen::PickLan(int row) {
    if (row < 0 || row >= int(lan_rows_.size())) return;
    const LanRow& picked = lan_rows_[size_t(row)];
    // "Looking...": nothing to join
    if (picked.session == 0) return;
    if (host_.lan_join) host_.lan_join(picked.session, picked.name);
}

void RoomsScreen::HandleTyping(OnScreenKeyboard::Result result) {
    if (result == OnScreenKeyboard::Result::kCancelled) {
        typing_ = false;
        Restart();
        return;
    }
    // nothing typed: nothing to ask for
    if (result != OnScreenKeyboard::Result::kDone || keyboard_.Text().empty()) return;
    typing_ = false;
    if (host_.join) host_.join(keyboard_.Text());
}

void RoomsScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    const rooms::Status status = host_.status ? host_.status() : rooms::Status{};
    const bool rooms_on = host_.rooms_on && host_.rooms_on();
    const bool lan_on = host_.lan_on && host_.lan_on();
    items_ = RoomsItems(status, rooms_on, lan_on);
    // a check that started or finished: what the last pick said is old news
    if (status.port_check != port_check_) note_.clear();
    port_check_ = status.port_check;
    if (selected_ >= int(items_.size())) selected_ = int(items_.size()) - 1;
    if (!lan_on) lan_ = false;
    if (lan_) RefreshLan();

    // input: the controllers, then the keyboard; whichever was used last picks the hints
    const bool first = ImGui::GetFrameCount() <= shown_frame_ + 1;
    const NavPad pad = CombinedPads(pads);
    std::vector<Action> actions = pads_.Step(pad, NowSeconds());
    // opened by the overshell's pick: its A may still be down, and a frame
    // that read no pads (the game had the input lock) primed PadActions with
    // nothing held, so it would pick a game here; nothing from the pads
    // counts until a reading has A up
    if (wait_release_) {
        if (!pads.empty() && !(pad.buttons & input::xbox::kButtonA)) {
            wait_release_ = false;
        } else {
            actions.clear();
        }
    }
    if (!actions.empty()) keyboard_hints_ = false;
    if (first) {
        // the keys that opened it
    } else if (typing_) {
        // a plugged-in keyboard types (Enter is Done, Escape gives up); the
        // arrows still move over the keys
        bool edited = false;
        const OnScreenKeyboard::Result r = TypeIntoKeyboard(keyboard_, io, edited);
        if (edited) keyboard_hints_ = true;
        if (r != OnScreenKeyboard::Result::kNone) HandleTyping(r);
        for (const Action a : KeyboardActions()) {
            if (a == Action::kUp || a == Action::kDown || a == Action::kLeft || a == Action::kRight ||
                a == Action::kPlay) {
                actions.push_back(a);
            }
        }
    } else {
        const std::vector<Action> keys = KeyboardActions();
        if (!keys.empty()) keyboard_hints_ = true;
        actions.insert(actions.end(), keys.begin(), keys.end());
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) actions.push_back(Action::kBack);
    }
    for (const Action a : actions) Handle(a);

    const Page page = PageFor(io);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin("band3##rooms_screen", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // the game, darkened, fading in as the menu opens over it
        const double now = ImGui::GetTime();
        if (fade_start_ == -2) fade_start_ = now;
        const float dark = fade_start_ < 0 ? 1.0f : FadeIn(fade_start_, now);
        dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, int(158 * dark)));
        if (typing_) {
            DrawKeyboard(dl, page);
        } else if (lan_) {
            DrawLan(dl, page, io);
        } else {
            DrawMenu(dl, page, io, status, rooms_on, lan_on);
        }
        std::vector<HelpItem> help;
        if (typing_ && keyboard_hints_) {
            // typing on a keyboard: Enter is Done, Escape gives up
            help = {{HelpButton::kA, "Done"}, {HelpButton::kB, "Cancel"}};
        } else if (typing_) {
            help = {{HelpButton::kA, "Type"}, {HelpButton::kX, "Delete"}, {HelpButton::kB, "Cancel"},
                    {HelpButton::kStart, "Done"}};
        } else if (lan_) {
            // "Looking...": nothing to join yet
            if (lan_rows_[size_t(lan_selected_)].session != 0) help = {{HelpButton::kA, "Join"}};
            help.push_back({HelpButton::kB, "Back"});
        } else {
            help = {{HelpButton::kA, "Select"}, {HelpButton::kB, "Back"}};
        }
        const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, kHelpTop).y), io.DisplaySize, help,
                                        keyboard_hints_, false, skin_);
        if (hovered >= 0 && Clicked()) {
            const bool typed_done = typing_ && keyboard_hints_ && help[size_t(hovered)].button == HelpButton::kA;
            const Action a = typed_done                                         ? Action::kPlay
                             : help[size_t(hovered)].button == HelpButton::kA     ? Action::kSelect
                             : help[size_t(hovered)].button == HelpButton::kX   ? Action::kSecondary
                             : help[size_t(hovered)].button == HelpButton::kStart ? Action::kPlay
                                                                                  : Action::kBack;
            Handle(a);
        }
    }
    ImGui::End();
}

void RoomsScreen::DrawMenu(ImDrawList* dl, const Page& page, const ImGuiIO& io, const rooms::Status& status,
                           bool rooms_on, bool lan_on) {
    const RoomsHeading heading = RoomsHeadingFor(status, rooms_on, lan_on);
    const float inner = Px(kRight - kLeft - 60);
    const TextStyle label_style = kCaps(24);
    const TextStyle code_style = kCaps(64);
    const TextStyle detail_style = kPlain(text::kBody);
    const TextStyle footer_style = kPlain(text::kChip);
    const TextStyle item_style = kCaps(34);
    const std::vector<std::string> detail = WrapText(detail_style, heading.detail, inner);
    const int liveless_port = host_.liveless_port ? host_.liveless_port() : 9103;
    // the server's lines are Rooms': the LAN's menu alone has none
    std::vector<std::string> footer;
    if (rooms_on || !lan_on) footer = WrapText(footer_style, RoomsFooter(status, liveless_port), inner);
    if (const std::string port = RoomsPortLine(status, liveless_port); !port.empty()) {
        for (std::string& line : WrapText(footer_style, port, inner)) footer.push_back(std::move(line));
    }
    if (!note_.empty()) {
        for (std::string& line : WrapText(footer_style, note_, inner)) footer.push_back(std::move(line));
    }

    // heights at 1280x720
    float head_h = 40 + 30;
    if (!heading.code.empty()) head_h += 70;
    head_h += float(detail.size()) * text::kBodyLine;
    const int count = int(items_.size());
    const float items_top = kTop + head_h + 14;
    const float footer_top = items_top + kItemHeight * float(count) + 12;
    const float bottom = footer_top + float(footer.size()) * (text::kChip + 5) + 24;
    DrawPanel(dl, page.At(kLeft, kTop), page.At(kRight, bottom), skin_);

    const float cx = page.At((kLeft + kRight) * 0.5f, 0).x;
    float y = kTop + 40;
    PaintText(dl, ImVec2(cx - TextWidth(label_style, heading.label) * 0.5f, page.At(0, y).y), label_style,
              heading.code.empty() ? color::kText : color::kMuted, heading.label);
    y += 30;
    if (!heading.code.empty()) {
        PaintText(dl, ImVec2(cx - TextWidth(code_style, heading.code) * 0.5f, page.At(0, y).y), code_style,
                  color::kYellow, heading.code);
        y += 70;
    }
    for (const std::string& line : detail) {
        PaintText(dl, ImVec2(cx - TextWidth(detail_style, line) * 0.5f, page.At(0, y).y), detail_style,
                  heading.error ? color::kWarn : color::kBody, line);
        y += text::kBodyLine;
    }

    const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    const bool clicked = Clicked();
    const Rect bar = glide_.Follow(ToRect(page.At(kLeft + 12, items_top + kItemHeight * float(selected_)),
                                          page.At(kRight - 12, items_top + kItemHeight * float(selected_) + 42)),
                                   ImGui::GetTime());
    DrawHighlight(dl, RectMin(bar), RectMax(bar), skin_);
    for (int i = 0; i < count; i++) {
        const ImVec2 imin = page.At(kLeft + 12, items_top + kItemHeight * float(i));
        const ImVec2 imax = page.At(kRight - 12, items_top + kItemHeight * float(i) + 42);
        const std::string_view label = RoomsItemLabel(items_[i]);
        const float w = TextWidth(item_style, label);
        SplitByBar(dl, imin, imax, bar, [&](bool lit) {
            PaintText(dl, ImVec2((imin.x + imax.x - w) * 0.5f, imin.y + (imax.y - imin.y - Px(34)) * 0.5f),
                      item_style, lit ? color::kOnYellow : color::kText, label);
        });
        if (ImGui::IsMouseHoveringRect(imin, imax)) {
            if (moved) selected_ = i;
            if (clicked) Pick(items_[i]);
        }
    }
    y = footer_top;
    for (const std::string& line : footer) {
        PaintText(dl, ImVec2(cx - TextWidth(footer_style, line) * 0.5f, page.At(0, y).y), footer_style,
                  color::kMuted, line);
        y += text::kChip + 5;
    }
}

void RoomsScreen::DrawLan(ImDrawList* dl, const Page& page, const ImGuiIO& io) {
    const float inner = Px(kRight - kLeft - 60);
    const TextStyle label_style = kCaps(24);
    const TextStyle name_style = kPlain(text::kRow);
    const TextStyle detail_style = kPlain(text::kChip);
    const int count = int(lan_rows_.size());
    // the selected row in view, scrolled as little as can be
    if (lan_selected_ < lan_first_) lan_first_ = lan_selected_;
    if (lan_selected_ >= lan_first_ + kLanRowsShown) lan_first_ = lan_selected_ - kLanRowsShown + 1;
    lan_first_ = std::clamp(lan_first_, 0, (std::max)(0, count - kLanRowsShown));
    const int shown = (std::min)(count, kLanRowsShown);
    // the row that can't be picked is alone, and why it can't look may wrap
    const bool waiting = count == 1 && lan_rows_[0].session == 0;
    const std::vector<std::string> waiting_detail =
        waiting ? WrapText(detail_style, lan_rows_[0].detail, inner) : std::vector<std::string>{};
    const float row_h = waiting ? 34 + (text::kChip + 5) * float((std::max)(size_t(1), waiting_detail.size())) + 4
                                : kLanRowHeight;
    // whether others can join this game, under the heading as the menu's detail
    const std::vector<std::string> shown_line = WrapText(detail_style, lan_line_, inner);

    // heights at 1280x720, as the menu's
    const float line_top = kTop + 40 + 30;
    const float rows_top = line_top + (text::kChip + 5) * float(shown_line.size()) + 14;
    const float bottom = rows_top + row_h * float(shown) + 24;
    DrawPanel(dl, page.At(kLeft, kTop), page.At(kRight, bottom), skin_);
    const float cx = page.At((kLeft + kRight) * 0.5f, 0).x;
    const std::string_view label = RoomsItemLabel(RoomsItem::kLanGames);
    PaintText(dl, ImVec2(cx - TextWidth(label_style, label) * 0.5f, page.At(0, kTop + 40).y), label_style,
              color::kText, label);
    float line_y = line_top;
    for (const std::string& line : shown_line) {
        PaintText(dl, ImVec2(cx - TextWidth(detail_style, line) * 0.5f, page.At(0, line_y).y), detail_style,
                  color::kBody, line);
        line_y += text::kChip + 5;
    }

    const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    const bool clicked = Clicked();
    // the bar in the list's own space, the rows scrolled up past lan_first_
    const float shift = page.At(0, row_h * float(lan_first_)).y - page.At(0, 0).y;
    Rect bar{};
    if (!waiting) {
        bar = lan_glide_.Follow(ToRect(page.At(kLeft + 12, rows_top + row_h * float(lan_selected_)),
                                       page.At(kRight - 12, rows_top + row_h * float(lan_selected_) + row_h - 2)),
                                ImGui::GetTime(), -shift);
        DrawHighlight(dl, RectMin(bar), RectMax(bar), skin_);
    }
    for (int s = 0; s < shown; s++) {
        const int i = lan_first_ + s;
        const LanRow& row = lan_rows_[size_t(i)];
        const ImVec2 imin = page.At(kLeft + 12, rows_top + row_h * float(s));
        const ImVec2 imax = page.At(kRight - 12, rows_top + row_h * float(s) + row_h - 2);
        const float x = page.At(kLeft + 30, 0).x;
        const std::vector<std::string> detail = waiting ? waiting_detail : std::vector<std::string>{row.detail};
        SplitByBar(dl, imin, imax, bar, [&](bool lit) {
            PaintText(dl, ImVec2(x, imin.y + Px(6)), name_style,
                      lit ? color::kOnYellow : waiting ? color::kBody : color::kText, row.name);
            float y = imin.y + Px(6 + text::kRow + 2);
            for (const std::string& line : detail) {
                PaintText(dl, ImVec2(x, y), detail_style,
                          lit ? color::kOnYellow : waiting ? color::kWarn : color::kMuted, line);
                y += Px(text::kChip + 5);
            }
        });
        if (!waiting && ImGui::IsMouseHoveringRect(imin, imax)) {
            if (moved) {
                lan_selected_ = i;
                lan_session_ = row.session;
            }
            if (clicked) PickLan(i);
        }
    }
}

void RoomsScreen::DrawKeyboard(ImDrawList* dl, const Page& page) {
    // the keys' size follows the width; the container fits around them
    const float inner = kKeysWidth - 60;
    const float key = (inner - 2.0f * float(keyboard_.Columns() - 1)) / float(keyboard_.Columns());
    const float height = 30 + (text::kPanelHeading + 4) + 22 + 52 + float(keyboard_.RowCount()) * (key + 2) +
                         10 + 2 * text::kBodyLine + 26;
    DrawPanel(dl, page.At(kKeysLeft, kKeysTop), page.At(kKeysLeft + kKeysWidth, kKeysTop + height), skin_);
    const OnScreenKeyboard::Result result = DrawKeyboardPanel(
        dl, page, keyboard_,
        KeyboardPanel{.heading = "Join a Friend",
                      .hint = "Their code: up to 8 letters and digits.",
                      .x = kKeysLeft + 30,
                      .y = kKeysTop + 30,
                      .width = inner},
        skin_, Clicked());
    if (result != OnScreenKeyboard::Result::kNone) HandleTyping(result);
}

}
