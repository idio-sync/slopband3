// band3's dialogs and their textures on rexglue v0.11's UI system (rexglue
// 0.11 port, Milestone D). band3's dialogs still derive from v0.10's
// ImGuiDialog (src/sdk_compat/v010/rex/ui/imgui_dialog.h), which now adds each
// to the dialog host as a v0.11 IDialog; the app sets the host over its
// IUISystem. Their textures (QR codes, the launcher's skin) are ImGui 1.92 user
// textures, which the SDK's overlay renderer uploads and frees.
#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <string_view>

#include <rex/ui/ui_system.h>
#include <rex/utility.h>

struct ImGuiContext;

namespace rex::ui {
class ImmediateDrawer;
class ImmediateTexture;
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

// Held by a renderer of the overlays (band3's present, src/Render/v011) while
// it renders a frame's draw data and textures. v0.11 builds a frame on the UI
// thread and then lets the UI thread go while the present thread renders it,
// so ImGui work the UI thread does outside a frame (ImGuiContextScope) could
// otherwise free or register textures under the render.
std::mutex& OverlayRenderMutex();

// The UI system's ImGui context made current for band3 code that touches ImGui
// outside a frame (building or closing a dialog in OnInit or a posted task):
// v0.11 makes it current only while it builds a frame, and ImGui's calls with
// none read through null (the launcher crashed at startup so, and the window
// stayed black while the present thread waited for its frame). Holds
// OverlayRenderMutex meanwhile. The previous context comes back at the end;
// null leaves it as it is (and takes no lock). UI thread, outside a frame.
class ImGuiContextScope {
 public:
  explicit ImGuiContextScope(ImGuiContext* context);
  ~ImGuiContextScope();
  ImGuiContextScope(const ImGuiContextScope&) = delete;
  ImGuiContextScope& operator=(const ImGuiContextScope&) = delete;

 private:
  std::unique_lock<std::mutex> render_lock_;
  ImGuiContext* previous_ = nullptr;
  bool set_ = false;
};

// The drawer whose CreateTexture makes ImGui textures (rex::ui::TextureRef
// draws them). UI thread, with ImGui's context current.
rex::ui::ImmediateDrawer* TextureDrawer();

// New pixels (RGBA, its own size) for a texture TextureDrawer made, uploaded
// again by the renderer before the frame draws (ImTextureStatus_WantUpdates):
// one texture that follows a picture rather than one made a frame. False for
// another kind of texture. UI thread, inside a frame.
bool ReplaceTexturePixels(rex::ui::ImmediateTexture* texture, const uint8_t* rgba);

// Frees the textures the renderer is done with; how many. Called each frame
// by the dialogs; UI thread.
size_t CollectTextures();

}  // namespace band3::ui
