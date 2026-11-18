// Port stand-in (rexglue 0.11 port): rexglue v0.10's ImGui dialog base, which
// band3's dialogs derive from. Since Milestone D it's real: each dialog is a
// v0.11 rex::ui::IDialog on the dialog host (src/sdk_compat/ui_host.h), drawn
// by the UI system every frame until Close() or until it's destroyed. Make,
// close and destroy dialogs on the UI thread. See src/sdk_compat/v010/README.md.
#pragma once

#include <memory>
#include <string>

#include <imgui.h>

#include <rex/utility.h>

namespace rex::thread {
class Fence;
}

namespace rex::ui {

class ImGuiDrawer;

class ImGuiDialog {
 public:
  virtual ~ImGuiDialog();

  ImGuiDialog(const ImGuiDialog&) = delete;
  ImGuiDialog& operator=(const ImGuiDialog&) = delete;

  // a message box on the host; nothing to wait for
  static ImGuiDialog* ShowMessageBox(ImGuiDrawer*, std::string title, std::string body);
  void Then(rex::thread::Fence*) {}

 protected:
  explicit ImGuiDialog(ImGuiDrawer* imgui_drawer);
  ImGuiDrawer* imgui_drawer() const { return imgui_drawer_; }
  ImGuiIO& GetIO() { return ImGui::GetIO(); }
  // stops drawing it and calls OnClose, at once
  void Close();
  virtual void OnShow() {}
  virtual void OnClose() {}
  virtual void OnDraw(ImGuiIO& io) { (void)io; }

 private:
  class Adapter;
  friend class Adapter;

  ImGuiDrawer* imgui_drawer_ = nullptr;
  std::unique_ptr<Adapter> adapter_;
  rex::ScopeGuard guard_;
  bool closed_ = false;
};

}  // namespace rex::ui
