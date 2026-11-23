#include "party_items_screen.h"
#include <algorithm>
#include <format>
#include "src/Game/party_mode.h"
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

constexpr float kLeft = 40, kRight = 890, kTop = 140, kBottom = 652;
constexpr float kBandHeight = 34, kRowHeight = 40, kRowPitch = 41, kGap = 6;
constexpr float kBodyLeft = 932, kBodyWidth = 298;

const char* Items(size_t count) { return count == 1 ? "item" : "items"; }

// when a change to the item shows, for the panel
std::string_view WhenItShows(std::string_view where) {
    if (where == "Main menu") return "A change shows at once.";
    if (where == "Play Now") return "A change shows the next time Play Now's choices open.";
    if (where == "Song pause") return "A change shows the next time a player opens the pause menu.";
    return "A change shows the next time a player opens their Start menu.";
}

}

PartyItemsScreen::PartyItemsScreen(Skin& skin, PartyItemsHost host) : skin_(skin), host_(std::move(host)) {}

void PartyItemsScreen::Show() {
    input_.Show();
    box_.reset();
    selected_ = 0;
    scroll_ = 0;
}

void PartyItemsScreen::ShowBox(Box box) {
    box_ = std::move(box);
    box_frame_ = ImGui::GetFrameCount();
}

bool PartyItemsScreen::Hidden(std::string_view id) const {
    return party::InList(host_.list ? host_.list() : "", id);
}

std::vector<PartyItemsScreen::Row> PartyItemsScreen::Rows() const {
    std::vector<Row> out;
    out.push_back({Row::kSwitch, "Party mode"});
    for (const std::string_view place : kPlaces) {
        Row band{Row::kBand, std::string(place)};
        std::vector<Row> items;
        size_t hidden = 0;
        for (const party::Item& item : party::Items()) {
            if (item.where != place) continue;
            items.push_back({Row::kItem, std::string(item.label), item.id});
            if (Hidden(item.id)) hidden++;
        }
        if (items.empty()) continue;
        band.right = std::format("{} of {} hidden", hidden, items.size());
        out.push_back(std::move(band));
        for (Row& r : items) out.push_back(std::move(r));
    }
    out.push_back({Row::kDefaults, "Back to the default list"});
    return out;
}

void PartyItemsScreen::Activate(const Row& row) {
    switch (row.kind) {
    case Row::kSwitch:
        if (host_.set_on) host_.set_on(!(host_.on && host_.on()));
        break;
    case Row::kItem:
        if (host_.set_list) host_.set_list(party::ToggleItem(host_.list ? host_.list() : "", row.id));
        break;
    case Row::kDefaults: {
        const size_t count = party::SplitList(party::kDefaultList).size();
        ShowBox(Box{.title = "Back to the default list?",
                    .lines = {std::format("Party mode hides the {} {} it hides at first, and no others.", count,
                                          Items(count))},
                    .options = {"Put it back", "Cancel"},
                    .selected = 1,
                    .cancel = 1,
                    .chosen = [this](int choice) {
                        if (choice == 0 && host_.set_list) host_.set_list(party::DefaultList());
                    }});
        break;
    }
    case Row::kBand: break;
    }
}

void PartyItemsScreen::Handle(Action action) {
    if (box_) {
        if (const auto picked = StepBox(*box_, action)) {
            const auto chosen = std::move(box_->chosen);
            box_.reset();
            if (chosen) chosen(*picked);
        }
        return;
    }
    const std::vector<Row> rows = Rows();
    std::vector<const Row*> pickable;
    for (const Row& r : rows) {
        if (Pickable(r.kind)) pickable.push_back(&r);
    }
    const int count = int(pickable.size());
    const Row* row = selected_ < count ? pickable[size_t(selected_)] : nullptr;
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        selected_ = MoveSelection(selected_, action == Action::kUp ? -1 : 1, count, false);
        reveal_ = true;
        break;
    case Action::kLeft:
    case Action::kRight:
        // the switch and the items are on/off: either arrow turns them over
        if (row && (row->kind == Row::kSwitch || row->kind == Row::kItem)) {
            NudgeArrow(action == Action::kLeft ? -1 : 1, ImGui::GetTime());
            Activate(*row);
        }
        break;
    case Action::kSelect:
        if (row) Activate(*row);
        break;
    case Action::kBack:
        if (host_.back) host_.back();
        break;
    case Action::kPlay:
        if (host_.play) host_.play();
        break;
    default: break;
    }
}

void PartyItemsScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game) {
    over_game_ = over_game;
    for (const Action a : input_.Read(pads)) Handle(a);

    const std::vector<Row> rows = Rows();
    std::vector<int> pickable;
    for (int i = 0; i < int(rows.size()); i++) {
        if (Pickable(rows[size_t(i)].kind)) pickable.push_back(i);
    }
    selected_ = std::clamp(selected_, 0, std::max(0, int(pickable.size()) - 1));
    const Row* current = pickable.empty() ? nullptr : &rows[size_t(pickable[size_t(selected_)])];
    const bool free = !box_;
    const bool on = host_.on && host_.on();
    const size_t hidden =
        size_t(std::ranges::count_if(party::Items(), [&](const party::Item& item) { return Hidden(item.id); }));

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##party_items", io, skin_, over_game);
    DrawTitle(dl, page.At(70, 14), "Party mode items");
    ui::DrawStrip(dl, page.At(0, 96), page.At(890, 132), skin_);
    PaintText(dl, page.At(40, 100), kCaps(text::kStrip), color::kStripText,
              std::format("Party mode {} - {} of {} {} hidden while it's on", on ? "on" : "off", hidden,
                          party::Items().size(), Items(party::Items().size())));

    // the list: what's in sight of it
    std::vector<float> ys;
    float y = 0;
    for (const Row& r : rows) {
        if (r.kind == Row::kBand) {
            y += kGap;
            ys.push_back(y);
            y += kBandHeight;
        } else {
            ys.push_back(y);
            y += kRowPitch;
        }
    }
    const float area = kBottom - kTop;
    if (reveal_ && current) {
        const size_t at = size_t(pickable[size_t(selected_)]);
        float top = ys[at];
        if (at > 0 && rows[at - 1].kind == Row::kBand) top = ys[at - 1];
        if (top < scroll_) scroll_ = top;
        if (ys[at] + kRowHeight > scroll_ + area) scroll_ = ys[at] + kRowHeight - area;
        reveal_ = false;
    }
    const ImVec2 amin = page.At(kLeft, kTop), amax = page.At(kRight, kBottom);
    if (free && ImGui::IsMouseHoveringRect(amin, amax) && io.MouseWheel != 0) {
        scroll_ -= io.MouseWheel * kRowPitch * 3;
    }
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, y - area));
    Rect bar;
    if (current && free) {
        const float sy = ys[size_t(pickable[size_t(selected_)])];
        bar = glide_.Follow(ToRect(page.At(kLeft, kTop + sy), page.At(kRight, kTop + sy + kRowHeight)),
                            ImGui::GetTime(), page.At(0, -scroll_).y - page.At(0, 0).y);
    } else {
        glide_.Reset();
    }
    dl->PushClipRect(amin, amax, true);
    int pick = -1;
    for (size_t i = 0; i < rows.size(); i++) {
        const Row& r = rows[i];
        if (Pickable(r.kind)) pick++;
        const float top = kTop + ys[i] - scroll_;
        if (top > kBottom || top + kBandHeight + 8 < kTop) continue;
        if (r.kind == Row::kBand) {
            DrawBand(dl, page.At(kLeft, top), page.At(kRight, top + kBandHeight), r.label, BandKind::kSection,
                     skin_, false, r.right);
            continue;
        }
        const bool selected = pick == selected_ && free;
        const ImVec2 min = page.At(kLeft, top), max = page.At(kRight, top + kRowHeight);
        RowLook look;
        look.label = r.label;
        look.selected = selected;
        look.bar = &bar;
        look.value_caps = true;
        switch (r.kind) {
        case Row::kSwitch:
            look.value = on ? "On" : "Off";
            look.on = on;
            break;
        case Row::kItem: {
            const bool is_hidden = Hidden(r.id);
            look.value = is_hidden ? "Hidden" : "Shown";
            look.on = !is_hidden;
            // hidden only while party mode is on
            look.dim = is_hidden && on;
            break;
        }
        case Row::kDefaults:
            look.value = "Apply";
            look.action = true;
            break;
        case Row::kBand: break;
        }
        DrawRow(dl, min, max, look, skin_);
        if (free && ImGui::IsMouseHoveringRect(min, max) && ImGui::IsMouseHoveringRect(amin, amax)) {
            if (input_.MouseMoved()) selected_ = pick;
            if (input_.Clicked()) {
                selected_ = pick;
                Activate(r);
            }
        }
    }
    dl->PopClipRect();
    if (y > area) {
        dl->AddRectFilled(page.At(893, kTop), page.At(897, kBottom), IM_COL32(255, 255, 255, 20));
        const float h = std::max(area * area / y, 30.0f);
        const float t = kTop + (area - h) * (scroll_ / (y - area));
        dl->AddRectFilled(page.At(893, t), page.At(897, t + h), IM_COL32(255, 255, 255, 120), Px(2));
    }

    DrawPanel(dl, page, current);

    std::vector<HelpItem> help;
    const std::string back = host_.back_label ? host_.back_label() : std::string("Back");
    if (box_) {
        help = {{HelpButton::kA, "Select"}, {HelpButton::kB, "Back"}};
    } else if (current && current->kind == Row::kItem) {
        help = {{HelpButton::kA, Hidden(current->id) ? "Show" : "Hide"}, {HelpButton::kB, back}};
    } else if (current && current->kind == Row::kSwitch) {
        help = {{HelpButton::kA, on ? "Turn off" : "Turn on"}, {HelpButton::kB, back}};
    } else {
        help = {{HelpButton::kA, "Select"}, {HelpButton::kB, back}};
    }
    const bool play = bool(host_.play) && !box_;
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), play,
                                    skin_);
    if (box_) {
        const int option = DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin_);
        if (option >= 0 && input_.MouseMoved()) box_->selected = option;
        if (option >= 0 && input_.Clicked() && ImGui::GetFrameCount() != box_frame_) {
            box_->selected = option;
            Handle(Action::kSelect);
        }
    } else if (hovered >= 0 && input_.Clicked()) {
        if (hovered == kHelpPlay) {
            Handle(Action::kPlay);
        } else {
            switch (help[size_t(hovered)].button) {
            case HelpButton::kA: Handle(Action::kSelect); break;
            case HelpButton::kB:
            case HelpButton::kBack: Handle(Action::kBack); break;
            default: break;
            }
        }
    }
    EndScreen();
}

void PartyItemsScreen::DrawPanel(ImDrawList* dl, const Page& page, const Row* row) {
    // over the game, nothing of it shows through the panel's text
    if (over_game_) dl->AddRectFilled(page.At(906, 30), page.At(1256, 650), IM_COL32(3, 6, 20, 235));
    ui::DrawPanel(dl, page.At(906, 30), page.At(1256, 650), skin_);
    const float x = kBodyLeft, width = kBodyWidth;
    float y = 56;
    const auto heading = [&](std::string_view text) {
        const auto lines = WrapText(kPlain(text::kPanelHeading), text, Px(width));
        for (size_t i = 0; i < lines.size() && i < 3; i++) {
            PaintText(dl, page.At(x, y), kPlain(text::kPanelHeading), color::kText, lines[i], Px(width));
            y += text::kPanelHeading + 4;
        }
    };
    const auto rule = [&] {
        DrawRule(dl, page.At(x, y + 6), page.At(x + width, y + 10), skin_);
        y += 22;
    };
    const auto para = [&](std::string_view text, ImU32 color) {
        for (const std::string& line : WrapText(kPlain(text::kBody), text, Px(width))) {
            PaintText(dl, page.At(x, y), kPlain(text::kBody), color, line);
            y += text::kBodyLine;
        }
        y += 10;
    };
    const auto kv = [&](std::string_view key, std::string_view value, ImU32 value_color) {
        PaintText(dl, page.At(x, y + 5), kCaps(20), color::kMuted, key);
        const float vw = std::min(TextWidth(kPlain(20), value), Px(width * 0.62f));
        PaintText(dl, ImVec2(page.At(x + width, 0).x - vw, page.At(0, y + 5).y), kPlain(20), value_color, value,
                  Px(width * 0.62f));
        dl->AddLine(page.At(x, y + 30), page.At(x + width, y + 30), color::kHairline);
        y += 30;
    };
    if (!row) return;
    const bool on = host_.on && host_.on();
    switch (row->kind) {
    case Row::kSwitch:
        heading("Party mode");
        rule();
        para("For a party or an event, where guests play with instruments and you have the keyboard: hides the "
             "menu items listed below as Hidden, so nobody wanders off into career, the game's options or "
             "quitting.",
             color::kBody);
        para("Escape on the keyboard still opens the pause menu, your way back in to turn it off. Off shows "
             "everything again and keeps the list for next time.",
             color::kMuted);
        break;
    case Row::kItem: {
        const party::Item* item = party::FindItem(row->id);
        if (!item) break;
        heading(item->label);
        rule();
        const bool is_hidden = Hidden(item->id);
        kv("While party mode is on", is_hidden ? "Hidden" : "Shown", is_hidden ? color::kWarn : color::kGood);
        kv("Where", item->where, color::kText);
        kv("Now", is_hidden && on ? "Hidden" : "Shown", color::kText);
        if (item->deluxe_only) kv("Game", "Rock Band 3 Deluxe", color::kText);
        y += 10;
        para(item->about, color::kBody);
        para(WhenItShows(item->where), color::kMuted);
        break;
    }
    case Row::kDefaults:
        heading("Back to the default list");
        rule();
        para("Hides what party mode hides at first: Career, Training, Play a Show, the Music Store, Options, "
             "Quit, PC Menu and LAN Play.",
             color::kBody);
        break;
    case Row::kBand: break;
    }
}

}
