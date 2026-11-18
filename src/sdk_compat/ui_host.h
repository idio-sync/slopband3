// band3's dialogs and their textures on rexglue v0.11's UI system (rexglue
// 0.11 port, Milestone D). band3's dialogs still derive from v0.10's
// ImGuiDialog (src/sdk_compat/v010/rex/ui/imgui_dialog.h), which now adds each
// to the dialog host as a v0.11 IDialog; the app sets the host over its
// IUISystem. Their textures (QR codes, the launcher's skin) are ImGui 1.92 user
// textures, which the SDK's overlay renderer uploads and frees.
#pragma once

#include <cstddef>
#include <memory>
#include <string_view>

#include <rex/ui/ui_system.h>
#include <rex/utility.h>

namespace rex::ui {
class ImmediateDrawer;
}  // namespace rex::ui

namespace band3::ui {

// where dialogs go: the UI system, or a test's
class DialogHost {
 public:
  virtual ~DialogHost() = default;
  // adds a dialog drawn every frame until the guard goes
  [[nodiscard]] virtual rex::ScopeGuard Add(rex::ui::IDialog& dialog) = 0;
  // a message box (logged too)
  virtual void ShowMessage(std::string_view title, std::string_view body) = 0;
};

// The host dialogs are added to from now on, or null for none (a dialog made
// then is never drawn). The app sets it once the UI system runs and clears it
// before it stops. UI thread.
void SetDialogHost(DialogHost* host);
DialogHost* CurrentDialogHost();

// a host over the UI system
std::unique_ptr<DialogHost> MakeUISystemHost(rex::ui::IUISystem& ui);

// The drawer whose CreateTexture makes ImGui textures (rex::ui::TextureRef
// draws them). UI thread, with ImGui's context current.
rex::ui::ImmediateDrawer* TextureDrawer();

// Frees the textures the renderer is done with; how many. Called each frame
// by the dialogs; UI thread.
size_t CollectTextures();

}  // namespace band3::ui
