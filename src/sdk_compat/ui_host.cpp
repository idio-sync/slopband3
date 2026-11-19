#include "ui_host.h"

#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include <rex/logging/logger.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/ui_system.h>

namespace band3::ui {

namespace {

DialogHost* g_host = nullptr;

class UISystemHost final : public DialogHost {
 public:
  explicit UISystemHost(rex::ui::IUISystem& ui) : ui_(ui) {}
  rex::ScopeGuard Add(rex::ui::IDialog& dialog) override { return ui_.AddDialog(dialog); }
  void ShowMessage(std::string_view title, std::string_view body) override {
    ui_.ShowMessage(rex::MessageType::kInfo, title, body);
  }

 private:
  rex::ui::IUISystem& ui_;
};

// --- textures -------------------------------------------------------------------

// ImGui textures the renderer is asked to free, kept until it has
std::vector<ImTextureData*> g_dying;

class ImGuiTexture final : public rex::ui::ImmediateTexture {
 public:
  ImGuiTexture(uint32_t w, uint32_t h, ImTextureData* data) : ImmediateTexture(w, h), data_(data) {}
  ~ImGuiTexture() override {
    // WantDestroyNextFrame: ImGui 1.92's SetStatus(Destroyed), which renderers
    // call once they've freed it, otherwise turns into WantCreate (made again,
    // a descriptor leaked each time)
    data_->WantDestroyNextFrame = true;
    data_->Status = ImTextureStatus_WantDestroy;
    g_dying.push_back(data_);
  }
  ImTextureData* data() const { return data_; }

 private:
  ImTextureData* data_;
};

class TextureMaker final : public rex::ui::ImmediateDrawer {
 public:
  std::unique_ptr<rex::ui::ImmediateTexture> CreateTexture(uint32_t width, uint32_t height,
                                                           rex::ui::ImmediateTextureFilter,
                                                           bool, const uint8_t* data) override {
    if (!width || !height || !ImGui::GetCurrentContext()) return nullptr;
    auto* texture = IM_NEW(ImTextureData)();
    texture->Create(ImTextureFormat_RGBA32, int(width), int(height));
    if (data) std::memcpy(texture->GetPixels(), data, size_t(width) * height * 4);
    texture->Status = ImTextureStatus_WantCreate;
    ImGui::RegisterUserTexture(texture);
    return std::make_unique<ImGuiTexture>(width, height, texture);
  }
  // the native view's batches (Milestone C)
  void BeginDrawBatch(const rex::ui::ImmediateDrawBatch&) override {}
  void Draw(const rex::ui::ImmediateDraw&) override {}
  void EndDrawBatch() override {}
};

}  // namespace

std::mutex& OverlayRenderMutex() {
  static std::mutex mutex;
  return mutex;
}

ImGuiContextScope::ImGuiContextScope(ImGuiContext* context) {
  if (!context) return;
  render_lock_ = std::unique_lock(OverlayRenderMutex());
  previous_ = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(context);
  set_ = true;
}

ImGuiContextScope::~ImGuiContextScope() {
  if (set_) ImGui::SetCurrentContext(previous_);
}

void SetDialogHost(DialogHost* host) { g_host = host; }
DialogHost* CurrentDialogHost() { return g_host; }

std::unique_ptr<DialogHost> MakeUISystemHost(rex::ui::IUISystem& ui) {
  return std::make_unique<UISystemHost>(ui);
}

rex::ui::ImmediateDrawer* TextureDrawer() {
  static TextureMaker maker;
  return &maker;
}

bool ReplaceTexturePixels(rex::ui::ImmediateTexture* texture, const uint8_t* rgba) {
  auto* imgui = dynamic_cast<ImGuiTexture*>(texture);
  if (!imgui || !rgba) return false;
  ImTextureData* data = imgui->data();
  std::memcpy(data->GetPixels(), rgba, size_t(data->Width) * data->Height * 4);
  // not made yet: the creation takes the new pixels
  if (data->Status != ImTextureStatus_OK && data->Status != ImTextureStatus_WantUpdates) return true;
  const ImTextureRect whole{0, 0, static_cast<unsigned short>(data->Width),
                            static_cast<unsigned short>(data->Height)};
  data->Updates.resize(0);
  data->Updates.push_back(whole);
  data->UpdateRect = whole;
  data->Status = ImTextureStatus_WantUpdates;
  return true;
}

size_t CollectTextures() {
  size_t freed = 0;
  std::erase_if(g_dying, [&freed](ImTextureData* texture) {
    if (texture->Status != ImTextureStatus_Destroyed) return false;
    if (ImGui::GetCurrentContext()) ImGui::UnregisterUserTexture(texture);
    IM_DELETE(texture);
    freed++;
    return true;
  });
  return freed;
}

}  // namespace band3::ui

namespace rex::ui {

ImTextureRef TextureRef(const ImmediateTexture* texture) {
  ImTextureRef ref;
  if (const auto* imgui = dynamic_cast<const band3::ui::ImGuiTexture*>(texture)) {
    ref._TexData = imgui->data();
  }
  return ref;
}

// the dialog as the UI system draws it
class ImGuiDialog::Adapter final : public IDialog {
 public:
  explicit Adapter(ImGuiDialog& owner) : owner_(owner) {}

  bool Draw(ImGuiIO& io) override {
    band3::ui::CollectTextures();
    if (owner_.closed_) return false;
    owner_.OnDraw(io);
    return true;
  }
  // the UI system closed it (it stops): as Close, once
  void OnClose() override {
    if (owner_.closed_) return;
    owner_.closed_ = true;
    owner_.OnClose();
  }
  bool NeedsContinuousPaint() const override { return true; }
  // band3's dialogs that take the pads say so themselves (AddGameInputBlocker)
  bool WantsExclusiveInput() const override { return false; }
  void OnShow() override { owner_.OnShow(); }
  bool OnToggle() override { return false; }

 private:
  ImGuiDialog& owner_;
};

ImGuiDialog::ImGuiDialog(ImGuiDrawer* imgui_drawer)
    : imgui_drawer_(imgui_drawer), adapter_(std::make_unique<Adapter>(*this)) {
  if (band3::ui::DialogHost* host = band3::ui::CurrentDialogHost()) {
    guard_ = host->Add(*adapter_);
  } else {
    REXLOG_WARN("ui: a dialog was made with no UI to show it on");
  }
}

ImGuiDialog::~ImGuiDialog() { guard_.Reset(); }

ImGuiDialog* ImGuiDialog::ShowMessageBox(ImGuiDrawer*, std::string title, std::string body) {
  if (band3::ui::DialogHost* host = band3::ui::CurrentDialogHost()) {
    host->ShowMessage(title, body);
  } else {
    REXLOG_WARN("{}: {}", title, body);
  }
  return nullptr;
}

void ImGuiDialog::Close() {
  if (closed_) return;
  closed_ = true;
  OnClose();
  guard_.Reset();
}

}  // namespace rex::ui
