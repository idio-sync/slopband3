#include "drop_box.h"
#include <iterator>
#include <utility>
#include <imgui_internal.h>

namespace band3::launcher::ui {

namespace {
constexpr const char* kWindow = "band3##dropped_songs";
}

void DropBox::Sync(std::optional<content::drop::Question> question, const Use& use) {
    if (!question) {
        box_.Close();
        shown_ = 0;
        return;
    }
    if (question->id == shown_) return;
    shown_ = question->id;
    Box box;
    box.title = question->text.title;
    box.lines = {question->text.line, question->text.detail};
    box.options.assign(std::begin(content::drop::kReplies), std::end(content::drop::kReplies));
    if (question->folders.size() > 1) box.options[0] = "Use these folders where they are";
    box.cancel = 2;
    box.chosen = [id = question->id, folders = std::move(question->folders), use](int choice) {
        const auto reply = content::drop::Reply(choice);
        std::optional<std::string> used;
        if (reply == content::drop::Reply::kUse && use) used = use(folders);
        content::drop::Answer(id, reply, std::move(used));
    };
    box_.Show(std::move(box));
    input_.Show();
    back_ = false;
}

void DropBox::TakeInput(ImGuiIO& io, std::span<const NavPad> pads) {
    for (const Action action : input_.Read(pads)) box_.Handle(action);
    // Escape was read above
    if (std::exchange(back_, false) && !ImGui::IsKeyPressed(ImGuiKey_Escape, false)) box_.Handle(Action::kBack);
    mouse_ = io.MousePos;
    clicked_ = input_.Clicked();
    moved_ = input_.MouseMoved();
    io.ClearInputKeys();
    io.ClearInputMouse();
}

void DropBox::Draw(ImGuiIO& io, const Skin& skin) {
    if (!Up()) return;
    // the box's own mouse, which the screen under it didn't get
    io.MousePos = mouse_;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin(kWindow, nullptr, flags)) {
        ImGui::BringWindowToDisplayFront(ImGui::FindWindowByName(kWindow));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const HelpItem help[] = {{HelpButton::kA, "Select"}, {HelpButton::kB, "Cancel"}};
        const int hovered = DrawHelpBar(dl, ImVec2(0, PageFor(io).At(0, 664).y), io.DisplaySize, help,
                                        input_.Keyboard(), false, skin);
        box_.Draw(dl, io, skin, clicked_, moved_, hovered);
    }
    ImGui::End();
}

}
