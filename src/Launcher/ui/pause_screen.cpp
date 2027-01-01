#include "pause_screen.h"
#include <chrono>
#include <cmath>
#include "keyboard_actions.h"
#include "pause_layout.h"
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

double Now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

}

PauseScreen::PauseScreen(Skin& skin, PauseHost host) : skin_(skin), host_(std::move(host)) {}

void PauseScreen::Show(bool from_game) {
    fade_start_ = from_game ? -2 : -1;
    selected_ = 0;
    glide_.Reset();
    box_.reset();
    pads_ = PadActions{};
    shown_frame_ = ImGui::GetFrameCount();
}

void PauseScreen::Back() { Handle(Action::kBack); }

std::vector<PauseScreen::Entry> PauseScreen::Entries() const {
    std::vector<Entry> out{{Item::kResume, "Resume"}, {Item::kSettings, "Settings"}};
    if (host_.profiles) out.push_back({Item::kProfiles, "Profiles"});
    if (host_.calibration) out.push_back({Item::kCalibration, "Calibration"});
    out.push_back({Item::kInstrumentLab, "Instrument Lab"});
    if (host_.rooms_on && host_.rooms_on()) {
        out.push_back({Item::kRooms, host_.lan_only && host_.lan_only() ? "LAN Play" : "Rooms"});
    }
    if (host_.web_page_label) {
        if (std::string label = host_.web_page_label(); !label.empty()) {
            out.push_back({Item::kWebPage, std::move(label)});
        }
    }
    out.push_back({Item::kReportBug, "Report a Bug"});
    out.push_back({Item::kQuit, "Quit Game"});
    return out;
}

void PauseScreen::Handle(Action action) {
    if (box_) {
        if (const auto picked = StepBox(*box_, action)) {
            const auto chosen = std::move(box_->chosen);
            box_.reset();
            if (chosen) chosen(*picked);
        }
        return;
    }
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        selected_ = MoveSelection(selected_, action == Action::kUp ? -1 : 1, int(entries_.size()), true);
        break;
    case Action::kSelect:
        if (selected_ >= 0 && selected_ < int(entries_.size())) Pick(entries_[selected_].item);
        break;
    // Start, as on a console, and B go back to the game
    case Action::kBack:
    case Action::kPlay:
        if (host_.resume) host_.resume();
        break;
    default: break;
    }
}

void PauseScreen::Pick(Item item) {
    switch (item) {
    case Item::kResume:
        if (host_.resume) host_.resume();
        break;
    case Item::kSettings:
        if (host_.settings) host_.settings();
        break;
    case Item::kProfiles:
        if (host_.profiles) host_.profiles();
        break;
    case Item::kCalibration:
        if (host_.calibration) host_.calibration();
        break;
    case Item::kInstrumentLab:
        if (host_.instrument_lab) host_.instrument_lab();
        break;
    case Item::kRooms:
        if (host_.rooms) host_.rooms();
        break;
    case Item::kWebPage:
        if (host_.open_web_page) host_.open_web_page();
        break;
    case Item::kReportBug:
        if (host_.report_bug) host_.report_bug();
        break;
    case Item::kQuit: {
        Box box{.title = "Quit Rock Band 3?", .options = {"Quit", "Cancel"}, .selected = 1, .cancel = 1,
                .chosen = [this](int choice) {
                    if (choice == 0 && host_.quit) host_.quit();
                }};
        if (host_.in_song && host_.in_song()) box.lines.push_back("Progress in the current song won't be saved.");
        if (host_.unsaved_settings && host_.unsaved_settings()) {
            box.lines.push_back("Unsaved settings changes will be lost.");
        }
        box_ = std::move(box);
        shown_frame_ = ImGui::GetFrameCount();
        break;
    }
    }
}

void PauseScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    // the web server can stop (or not have started yet) while the menu's up
    entries_ = Entries();
    const int count = int(entries_.size());
    if (selected_ >= count) selected_ = count - 1;
    const bool first = ImGui::GetFrameCount() <= shown_frame_ + 1;
    const std::vector<Action> from_pads = pads_.Step(pads, Now());
    if (!from_pads.empty()) keyboard_hints_ = false;
    const std::vector<Action> from_keys = first ? std::vector<Action>{} : KeyboardActions();
    if (!from_keys.empty()) keyboard_hints_ = true;
    for (const Action a : from_pads) Handle(a);
    for (const Action a : from_keys) Handle(a);
    if (!first && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) Handle(Action::kBack);

    const float s = Scale();
    const ImVec2 origin(std::round((io.DisplaySize.x - 1280 * s) * 0.5f),
                        std::round((io.DisplaySize.y - 720 * s) * 0.5f));
    const auto at = [&](float x, float y) { return ImVec2(origin.x + x * s, origin.y + y * s); };
    const bool moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !first;

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin("band3##pause_screen", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // the game, darkened, fading in as the menu opens over it; the menu itself is there at once
        const double now = ImGui::GetTime();
        if (fade_start_ == -2) fade_start_ = now;
        const float dark = fade_start_ < 0 ? 1.0f : FadeIn(fade_start_, now);
        dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, int(158 * dark)));
        const float top = PauseBoxTop(count), first_item = top + kPauseBoxHead;
        const ImVec2 min = at(470, top), max = at(810, top + PauseBoxHeight(count));
        DrawPanel(dl, min, max, skin_);
        const TextStyle style = kCaps(34);
        Rect bar;
        if (box_) {
            glide_.Reset();
        } else {
            bar = glide_.Follow(ToRect(at(482, first_item + kPauseItemPitch * selected_),
                                       at(798, first_item + kPauseItemPitch * selected_ + kPauseItemHeight)),
                                ImGui::GetTime());
            DrawHighlight(dl, RectMin(bar), RectMax(bar), skin_);
        }
        for (int i = 0; i < count; i++) {
            const float item_top = first_item + kPauseItemPitch * float(i);
            const ImVec2 imin = at(482, item_top), imax = at(798, item_top + kPauseItemHeight);
            const char* label = entries_[i].label.c_str();
            const float w = TextWidth(style, label);
            SplitByBar(dl, imin, imax, bar, [&](bool lit) {
                PaintText(dl, ImVec2((imin.x + imax.x - w) * 0.5f, imin.y + (imax.y - imin.y - Px(34)) * 0.5f), style,
                          lit ? color::kOnYellow : color::kText, label);
            });
            if (!box_ && ImGui::IsMouseHoveringRect(imin, imax)) {
                if (moved) selected_ = i;
                if (clicked) Pick(entries_[i].item);
            }
        }
        const HelpItem help[] = {{HelpButton::kA, "Select"}, {HelpButton::kB, box_ ? "Back" : "Resume"}};
        const int hovered = DrawHelpBar(dl, ImVec2(0, at(0, kPauseHelpTop).y), io.DisplaySize, help, keyboard_hints_,
                                        false, skin_);
        if (box_) {
            const int option = DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin_);
            if (option >= 0 && moved) box_->selected = option;
            // not the click that opened it
            if (option >= 0 && clicked && ImGui::GetFrameCount() != shown_frame_) {
                box_->selected = option;
                Handle(Action::kSelect);
            }
        } else if (hovered >= 0 && clicked) {
            Handle(hovered == 0 ? Action::kSelect : Action::kBack);
        }
    }
    ImGui::End();
}

}
