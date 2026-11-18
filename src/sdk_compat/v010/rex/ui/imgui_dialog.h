// Port stub (rexglue 0.11 port, removed by Milestone D): rexglue v0.10's
// ImGui dialog base, for band3 code that still derives from it. Compiles only;
// in Milestone A no dialog is created. See src/sdk_compat/v010/README.md.
#pragma once

#include <string>

#include <imgui.h>

namespace rex::thread {
class Fence;
}

namespace rex::ui {

class ImGuiDrawer;

class ImGuiDialog {
 public:
  virtual ~ImGuiDialog() = default;

  static ImGuiDialog* ShowMessageBox(ImGuiDrawer*, std::string, std::string) { return nullptr; }
  void Then(rex::thread::Fence*) {}
  void Draw() {}

 protected:
  explicit ImGuiDialog(ImGuiDrawer* imgui_drawer) : imgui_drawer_(imgui_drawer) {}
  ImGuiDrawer* imgui_drawer() const { return imgui_drawer_; }
  ImGuiIO& GetIO() { return ImGui::GetIO(); }
  void Close() {}
  virtual void OnShow() {}
  virtual void OnClose() {}
  virtual void OnDraw(ImGuiIO& io) { (void)io; }

 private:
  ImGuiDrawer* imgui_drawer_ = nullptr;
};

}  // namespace rex::ui
