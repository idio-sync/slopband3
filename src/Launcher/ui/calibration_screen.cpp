#include "calibration_screen.h"
#include <algorithm>
#include <utility>
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace cal = band3::calibration;

namespace {

constexpr float kLeft = 40, kRight = 890, kTop = 140, kBottom = 652;
constexpr float kRowHeight = 40, kRowPitch = 41;
constexpr float kBodyLeft = 932, kBodyWidth = 298;

// "Audio 12 ms, Video 35 ms"
std::string Numbers(const cal::Lag& lag) {
    return "Audio " + cal::LagText(lag.audio) + ", Video " + cal::LagText(lag.video);
}

// "after this song", for a preset that waits
std::string When(cal::Hold hold) {
    switch (hold) {
    case cal::Hold::kStarting: return "once the main menu is up";
    case cal::Hold::kSong: return "after this song";
    case cal::Hold::kCalibrating: return "when you leave the game's calibration";
    case cal::Hold::kNone: break;
    }
    return "in a moment";
}

// "Headphones, on LG TV, with the CRT output on"; empty when none is known
std::string SetupText(const cal::Setup& setup) {
    std::string out = setup.audio_device;
    if (!setup.display.empty()) out += (out.empty() ? "the display " : ", on ") + setup.display;
    if (setup.crt) out += out.empty() ? "the CRT output on" : ", with the CRT output on";
    return out;
}

}

CalibrationScreen::CalibrationScreen(Skin& skin, CalibrationHost host)
    : skin_(skin), host_(std::move(host)), text_(skin, [this](const std::optional<std::string>& text) {
          // the name's done with, whatever it opens next
          input_.Show();
          if (const auto naming = std::exchange(naming_, nullptr)) naming(text);
      }) {}

void CalibrationScreen::Show() {
    input_.Show();
    box_.reset();
    naming_ = nullptr;
    glide_.Reset();
    scroll_ = 0;
    selected_ = 0;
    reveal_ = true;
    game_ = host_.game();
    setup_ = host_.setup();
    const cal::Store& store = host_.presets();
    if (const auto match = cal::Matching(store, setup_)) {
        selected_ = int(*match);
        return;
    }
    for (size_t i = 0; i < store.presets.size(); i++) {
        if (cal::Same(store.presets[i].lag, game_.Current())) {
            selected_ = int(i);
            return;
        }
    }
}

void CalibrationScreen::ShowBox(Box box) {
    box_ = std::move(box);
    box_frame_ = ImGui::GetFrameCount();
}

void CalibrationScreen::Tell(std::string title, std::string line) {
    ShowBox(Box{.title = std::move(title), .lines = {std::move(line)}, .options = {"OK"}, .cancel = 0});
}

bool CalibrationScreen::Commit(cal::Store next) {
    const std::string error = host_.save(std::move(next));
    if (error.empty()) return true;
    Tell("Couldn't save", error + ".");
    return false;
}

bool CalibrationScreen::CanRead() {
    if (!game_.ready) {
        Tell("Not yet", "The game is still starting. Wait for the main menu.");
        return false;
    }
    if (game_.calibrating) {
        Tell("Not yet", "Finish the game's calibration first.");
        return false;
    }
    if (!cal::Sane(game_.Current())) {
        Tell("Couldn't save", "The game's calibration can't be read.");
        return false;
    }
    return true;
}

void CalibrationScreen::AskName(std::string title, std::string text, bool suggested, std::optional<size_t> except,
                                std::function<void(const std::string&)> named) {
    text_.Show(TextEntry{.title = title,
                         .description = "Such as what you play through: Headphones, TV.",
                         .text = std::move(text),
                         .selected = suggested,
                         .max_length = cal::kMaxNameLength});
    naming_ = [this, title = std::move(title), suggested, except,
               named = std::move(named)](const std::optional<std::string>& typed) {
        if (!typed) return;
        const std::string name = cal::CleanName(*typed);
        const std::string problem = cal::CheckName(name, host_.presets(), except);
        if (problem.empty()) {
            named(name);
            return;
        }
        ShowBox(Box{.title = "Another name",
                    .lines = {problem},
                    .options = {"Try again", "Cancel"},
                    .cancel = 1,
                    .chosen = [this, title, suggested, except, named, text = *typed](int choice) {
                        if (choice == 0) AskName(title, text, suggested, except, named);
                    }});
    };
}

void CalibrationScreen::SaveCurrent() {
    if (!CanRead()) return;
    // the numbers as they are now, whatever happens while the name is typed
    const cal::Lag lag = game_.Current();
    const cal::Setup setup = setup_;
    AskName("Name this calibration", cal::SuggestName(setup, host_.presets()), true, std::nullopt,
            [this, lag, setup](const std::string& name) {
                cal::Store next = host_.presets();
                next.presets.push_back({.name = name, .lag = lag, .setup = setup});
                if (!Commit(std::move(next))) return;
                selected_ = int(host_.presets().presets.size()) - 1;
                reveal_ = true;
            });
}

void CalibrationScreen::Update(size_t index) {
    if (!CanRead()) return;
    cal::Store next = host_.presets();
    cal::Preset& preset = next.presets[index];
    const std::string name = preset.name;
    preset.lag = game_.Current();
    preset.setup = setup_;
    // it's the calibration in use now, so there's nothing left to wait for
    if (Commit(std::move(next)) && game_.pending == name) host_.cancel();
}

void CalibrationScreen::Rename(size_t index) {
    const std::string from = host_.presets().presets[index].name;
    AskName("Rename", from, false, index, [this, index, from](const std::string& name) {
        cal::Store next = host_.presets();
        next.presets[index].name = name;
        if (Commit(std::move(next))) host_.renamed(from, name);
    });
}

void CalibrationScreen::Delete(size_t index) {
    const std::string name = host_.presets().presets[index].name;
    ShowBox(Box{.title = "Delete " + name + "?",
                .lines = {"The game's calibration stays as it is."},
                .options = {"Delete", "Cancel"},
                .selected = 1,
                .cancel = 1,
                .chosen = [this, index, name](int choice) {
                    if (choice != 0) return;
                    cal::Store next = host_.presets();
                    next.presets.erase(next.presets.begin() + std::ptrdiff_t(index));
                    if (Commit(std::move(next)) && game_.pending == name) host_.cancel();
                }});
}

void CalibrationScreen::OpenPreset(size_t index) {
    const cal::Preset& preset = host_.presets().presets[index];
    const bool same = cal::Same(preset.lag, game_.Current());
    const bool pending = game_.pending == preset.name;
    const cal::Hold hold = cal::HoldFor(game_);
    Box box{.title = preset.name};
    std::vector<std::function<void()>> does;
    const auto add = [&](std::string option, std::function<void()> action) {
        box.options.push_back(std::move(option));
        does.push_back(std::move(action));
    };
    box.lines.push_back(Numbers(cal::Shown(preset.lag, game_.platform)));
    if (!same) box.lines.push_back("Now: " + Numbers(cal::Shown(game_.Current(), game_.platform)));
    if (pending) {
        box.lines.push_back("Applies " + When(hold) + ".");
        add("Don't switch", [this] { host_.cancel(); });
    } else if (!same) {
        if (hold != cal::Hold::kNone) box.lines.push_back("Applies " + When(hold) + ".");
        add("Use", [this, preset] { host_.use(preset); });
    } else if (game_.pending) {
        // in use, with another picked for later: this one stays
        add("Keep using", [this] { host_.cancel(); });
    }
    if (!same) add("Update to current numbers", [this, index] { Update(index); });
    add("Rename", [this, index] { Rename(index); });
    add("Delete", [this, index] { Delete(index); });
    add("Cancel", [] {});
    box.cancel = int(box.options.size()) - 1;
    box.chosen = [does = std::move(does)](int choice) { does[size_t(choice)](); };
    ShowBox(std::move(box));
}

void CalibrationScreen::Activate(size_t row) {
    if (row < host_.presets().presets.size()) {
        OpenPreset(row);
    } else {
        SaveCurrent();
    }
}

void CalibrationScreen::Back() {
    if (naming_) {
        text_.Back();
    } else {
        Handle(Action::kBack);
    }
}

void CalibrationScreen::Handle(Action action) {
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
        selected_ = MoveSelection(selected_, action == Action::kUp ? -1 : 1,
                                  int(host_.presets().presets.size()) + 1, false);
        reveal_ = true;
        break;
    case Action::kSelect: Activate(size_t(selected_)); break;
    case Action::kBack: host_.back(); break;
    default: break;
    }
}

void CalibrationScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    game_ = host_.game();
    setup_ = host_.setup();
    if (naming_) {
        text_.Draw(io, pads);
        if (naming_) return;
    }
    for (const Action a : input_.Read(pads)) {
        // (a box's choice can go on to the name entry)
        if (!naming_) Handle(a);
    }
    if (naming_) return;

    const cal::Store& store = host_.presets();
    const int count = int(store.presets.size()) + 1;
    selected_ = std::clamp(selected_, 0, count - 1);
    const cal::Lag current = game_.Current();
    const auto match = cal::Matching(store, setup_);
    const bool free = !box_;

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##calibration", io, skin_, true);
    DrawTitle(dl, page.At(70, 14), "Calibration");
    ui::DrawStrip(dl, page.At(0, 96), page.At(890, 132), skin_);
    std::string strip;
    if (!game_.ready) {
        strip = "The game is still starting";
    } else {
        strip = "Now: " + Numbers(cal::Shown(current, game_.platform));
        const auto in_use = std::ranges::find_if(
            store.presets, [&](const cal::Preset& p) { return cal::Same(p.lag, current); });
        if (in_use != store.presets.end()) strip += " - " + in_use->name;
        else if (!store.presets.empty()) strip += " - not one of your presets";
    }
    PaintText(dl, page.At(40, 100), kCaps(text::kStrip), color::kStripText, strip, Px(840));

    // the list: what's in sight of it
    const float area = kBottom - kTop, height = float(count) * kRowPitch;
    if (reveal_) {
        const float top = float(selected_) * kRowPitch;
        if (top < scroll_) scroll_ = top;
        if (top + kRowHeight > scroll_ + area) scroll_ = top + kRowHeight - area;
        reveal_ = false;
    }
    const ImVec2 amin = page.At(kLeft, kTop), amax = page.At(kRight, kBottom);
    if (free && ImGui::IsMouseHoveringRect(amin, amax) && io.MouseWheel != 0) scroll_ -= io.MouseWheel * kRowPitch * 3;
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, height - area));
    Rect bar;
    if (free) {
        const float top = kTop + float(selected_) * kRowPitch;
        bar = glide_.Follow(ToRect(page.At(kLeft, top), page.At(kRight, top + kRowHeight)), ImGui::GetTime(),
                            page.At(0, -scroll_).y - page.At(0, 0).y);
    } else {
        glide_.Reset();
    }
    dl->PushClipRect(amin, amax, true);
    int clicked = -1;
    for (int i = 0; i < count; i++) {
        const float top = kTop + float(i) * kRowPitch - scroll_;
        if (top > kBottom || top + kRowHeight < kTop) continue;
        const ImVec2 min = page.At(kLeft, top), max = page.At(kRight, top + kRowHeight);
        RowLook look;
        look.selected = i == selected_ && free;
        look.bar = &bar;
        std::string value;
        if (i < count - 1) {
            const cal::Preset& preset = store.presets[size_t(i)];
            value = Numbers(cal::Shown(preset.lag, game_.platform));
            if (game_.pending == preset.name) {
                value = "Next - " + value;
                look.value_color = color::kWarn;
            } else if (game_.ready && cal::Same(preset.lag, current)) {
                value = "In use - " + value;
                look.on = true;
            } else if (match == size_t(i)) {
                value = "Matches - " + value;
                look.value_color = color::kYellow;
            }
            look.label = preset.name;
        } else {
            look.label = "Save this calibration";
            value = "Save";
            look.value_caps = true;
            look.action = true;
        }
        look.value = value;
        DrawRow(dl, min, max, look, skin_);
        if (free && ImGui::IsMouseHoveringRect(min, max) && ImGui::IsMouseHoveringRect(amin, amax)) {
            if (input_.MouseMoved()) selected_ = i;
            if (input_.Clicked()) clicked = i;
        }
    }
    dl->PopClipRect();
    if (height > area) {
        dl->AddRectFilled(page.At(893, kTop), page.At(897, kBottom), IM_COL32(255, 255, 255, 20));
        const float h = std::max(area * area / height, 30.0f);
        const float t = kTop + (area - h) * (scroll_ / (height - area));
        dl->AddRectFilled(page.At(893, t), page.At(897, t + h), IM_COL32(255, 255, 255, 120), Px(2));
    }
    if (store.presets.empty()) {
        PaintText(dl, page.At(kLeft + 20, kTop + kRowPitch + 14), kPlain(text::kBody), color::kBody,
                  "No presets yet. Run the game's own calibration (Options) first, then save it here.", Px(820));
    }

    DrawPanel(dl, page);

    const HelpItem help[] = {{HelpButton::kA, "Select"}, {HelpButton::kB, "Back"}};
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false,
                                    skin_);
    if (box_) {
        const int option = DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin_);
        if (option >= 0 && input_.MouseMoved()) box_->selected = option;
        if (option >= 0 && input_.Clicked() && ImGui::GetFrameCount() != box_frame_) {
            box_->selected = option;
            Handle(Action::kSelect);
        }
    } else if (clicked >= 0) {
        // last, as it can change the presets the rows were drawn from
        selected_ = clicked;
        Activate(size_t(clicked));
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

void CalibrationScreen::DrawPanel(ImDrawList* dl, const Page& page) {
    // over the game, nothing of it shows through the panel's text
    dl->AddRectFilled(page.At(906, 30), page.At(1256, 650), IM_COL32(3, 6, 20, 235));
    ui::DrawPanel(dl, page.At(906, 30), page.At(1256, 650), skin_);
    const float x = kBodyLeft, width = kBodyWidth;
    float y = 56;
    const auto heading = [&](std::string_view text) {
        const auto lines = WrapText(kPlain(text::kPanelHeading), text, Px(width));
        for (size_t i = 0; i < lines.size() && i < 3; i++) {
            PaintText(dl, page.At(x, y), kPlain(text::kPanelHeading), color::kText, lines[i], Px(width));
            y += text::kPanelHeading + 4;
        }
        DrawRule(dl, page.At(x, y + 6), page.At(x + width, y + 10), skin_);
        y += 22;
    };
    const auto para = [&](std::string_view text, ImU32 color) {
        for (const std::string& line : WrapText(kPlain(text::kBody), text, Px(width))) {
            PaintText(dl, page.At(x, y), kPlain(text::kBody), color, line, Px(width));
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
    const cal::Store& store = host_.presets();
    const cal::Lag current = game_.Current();
    if (size_t(selected_) >= store.presets.size()) {
        heading("Save this calibration");
        if (game_.ready) {
            const cal::Lag shown = cal::Shown(current, game_.platform);
            kv("Audio", cal::LagText(shown.audio), color::kText);
            kv("Video", cal::LagText(shown.video), color::kText);
            y += 10;
        }
        para("Saves the game's audio and video lag under a name, so you can switch back to it without "
             "calibrating again.",
             color::kBody);
        if (const std::string now = SetupText(setup_); !now.empty()) {
            para("It's saved for what you play through now: " + now + ".", color::kMuted);
        }
        return;
    }
    const cal::Preset& preset = store.presets[size_t(selected_)];
    const cal::Lag shown = cal::Shown(preset.lag, game_.platform);
    heading(preset.name);
    kv("Audio", cal::LagText(shown.audio), color::kText);
    kv("Video", cal::LagText(shown.video), color::kText);
    y += 10;
    const bool in_use = game_.ready && cal::Same(preset.lag, current);
    if (game_.pending == preset.name) {
        para("Applies " + When(cal::HoldFor(game_)) + ".", color::kWarn);
    } else if (in_use) {
        para("In use now.", color::kGood);
    }
    const auto match = cal::Matching(store, setup_);
    if (match == size_t(selected_)) {
        para(in_use ? "It matches what you play through now." : "It matches what you play through now, but isn't in use.",
             in_use ? color::kBody : color::kYellow);
    }
    if (const std::string saved = SetupText(preset.setup); !saved.empty()) {
        para("Saved with " + saved + ".", color::kMuted);
    }
    if (!game_.pending && !in_use && game_.in_song) {
        para("With a song on, a preset you pick applies after it.", color::kMuted);
    }
}

}
