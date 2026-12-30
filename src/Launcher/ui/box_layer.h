#pragma once
#include <optional>
#include <utility>
#include <imgui.h>
#include "box.h"
#include "screen_kit.h"
#include "widgets.h"

// A screen's box (box.h): shown over it, answered by the controllers, the
// keyboard or the mouse, and gone before its answer is acted on, so the
// answer can show another.

namespace band3::launcher::ui {

class BoxLayer {
public:
    void Show(Box box) {
        box_ = std::move(box);
        frame_ = ImGui::GetFrameCount();
    }
    void Close() { box_.reset(); }
    bool Up() const { return box_.has_value(); }
    // to change as it's shown (progress); null for none
    Box* Current() { return box_ ? &*box_ : nullptr; }

    // the screen's actions go here while it's up
    void Handle(Action action) {
        if (!box_) return;
        const auto picked = StepBox(*box_, action);
        if (!picked) return;
        const auto chosen = std::move(box_->chosen);
        box_.reset();
        if (chosen) chosen(*picked);
    }

    // over the screen; `help`: the help bar's item the mouse is over, 0 being
    // Select and 1 Cancel
    void Draw(ImDrawList* dl, const ImGuiIO& io, const Skin& skin, const ScreenInput& input, int help) {
        Draw(dl, io, skin, input.Clicked(), input.MouseMoved(), help);
    }
    // the same with the mouse's click and move read before
    void Draw(ImDrawList* dl, const ImGuiIO& io, const Skin& skin, bool clicked, bool moved, int help) {
        if (!box_) return;
        const int option = DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin);
        if (option >= 0 && moved) box_->selected = option;
        // the click that opened it isn't an answer
        if (!clicked || ImGui::GetFrameCount() == frame_) return;
        if (option >= 0) {
            box_->selected = option;
            Handle(Action::kSelect);
        } else if (help == 0 || help == 1) {
            Handle(help == 0 ? Action::kSelect : Action::kBack);
        }
    }

private:
    std::optional<Box> box_;
    int frame_ = -1;
};

}
