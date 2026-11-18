// Checks band3's dialogs on v0.11's UI system (src/sdk_compat/ui_host.h): the
// v0.10 ImGuiDialog base as a v0.11 IDialog, over a host made here, and the
// ImGui textures that stand in for v0.10's immediate drawer's.

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>

#include "src/sdk_compat/ui_host.h"

namespace {

// keeps the dialogs it's given and draws them as the UI system would
class FakeHost : public band3::ui::DialogHost {
 public:
  std::vector<rex::ui::IDialog*> dialogs;
  int messages = 0;

  rex::ScopeGuard Add(rex::ui::IDialog& dialog) override {
    dialogs.push_back(&dialog);
    return rex::ScopeGuard([this, d = &dialog] { std::erase(dialogs, d); });
  }
  void ShowMessage(std::string_view, std::string_view) override { messages++; }

  void DrawAll(ImGuiIO& io) {
    for (rex::ui::IDialog* dialog : std::vector<rex::ui::IDialog*>(dialogs)) {
      if (std::find(dialogs.begin(), dialogs.end(), dialog) == dialogs.end()) continue;
      if (!dialog->Draw(io)) {
        dialog->OnClose();
        std::erase(dialogs, dialog);
      }
    }
  }
};

class CountingDialog : public rex::ui::ImGuiDialog {
 public:
  explicit CountingDialog(bool close_on_draw = false)
      : rex::ui::ImGuiDialog(nullptr), close_on_draw_(close_on_draw) {}
  int draws = 0;
  int closes = 0;

 protected:
  void OnDraw(ImGuiIO&) override {
    draws++;
    if (close_on_draw_) Close();
  }
  void OnClose() override { closes++; }

 private:
  bool close_on_draw_;
};

struct HostScope {
  FakeHost host;
  HostScope() { band3::ui::SetDialogHost(&host); }
  ~HostScope() { band3::ui::SetDialogHost(nullptr); }
};

struct ImGuiScope {
  ImGuiContext* context = ImGui::CreateContext();
  ~ImGuiScope() { ImGui::DestroyContext(context); }
};

}  // namespace

TEST_CASE("ImGuiDialogIsAHostDialog") {
  ImGuiScope imgui;
  HostScope scope;
  {
    CountingDialog dialog;
    REQUIRE(scope.host.dialogs.size() == 1);
    scope.host.DrawAll(ImGui::GetIO());
    scope.host.DrawAll(ImGui::GetIO());
    CHECK(dialog.draws == 2);
  }
  // gone with the dialog, never closed
  CHECK(scope.host.dialogs.empty());
}

TEST_CASE("ImGuiDialogClosedInItsDraw") {
  ImGuiScope imgui;
  HostScope scope;
  CountingDialog dialog(true);
  scope.host.DrawAll(ImGui::GetIO());
  CHECK(dialog.draws == 1);
  CHECK(dialog.closes == 1);
  CHECK(scope.host.dialogs.empty());
  scope.host.DrawAll(ImGui::GetIO());
  CHECK(dialog.draws == 1);
  CHECK(dialog.closes == 1);
}

TEST_CASE("ImGuiTexturesCarryTheirPixels") {
  ImGuiScope imgui;
  const uint8_t pixels[] = {1, 2, 3, 4, 5, 6, 7, 8};
  rex::ui::ImmediateDrawer* drawer = band3::ui::TextureDrawer();
  REQUIRE(drawer != nullptr);
  auto texture = drawer->CreateTexture(2, 1, rex::ui::ImmediateTextureFilter::kNearest, false, pixels);
  REQUIRE(texture != nullptr);
  CHECK(texture->width == 2);
  const ImTextureRef ref = rex::ui::TextureRef(texture.get());
  REQUIRE(ref._TexData != nullptr);
  CHECK(ref._TexData->Width == 2);
  CHECK(ref._TexData->Height == 1);
  CHECK(ref._TexData->Status == ImTextureStatus_WantCreate);
  CHECK(std::equal(pixels, pixels + 8, static_cast<const uint8_t*>(ref._TexData->GetPixels())));
  // freed once the renderer has let go of it
  ImTextureData* data = ref._TexData;
  texture.reset();
  CHECK(data->Status == ImTextureStatus_WantDestroy);
  data->Status = ImTextureStatus_Destroyed;
  CHECK(band3::ui::CollectTextures() == 1);
}

TEST_CASE("ImGuiContextScopeMakesTheContextCurrentAndPutsThePreviousBack") {
  ImGuiContext* context = ImGui::CreateContext();
  ImGuiContext* before = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(nullptr);
  {
    band3::ui::ImGuiContextScope scope(context);
    CHECK(ImGui::GetCurrentContext() == context);
    // what crashed the launcher outside a frame: a read needing a context
    CHECK(ImGui::GetFrameCount() >= 0);
  }
  CHECK(ImGui::GetCurrentContext() == nullptr);
  {
    // none given: whatever was current stays
    band3::ui::ImGuiContextScope scope(nullptr);
    CHECK(ImGui::GetCurrentContext() == nullptr);
  }
  ImGui::DestroyContext(context);
  ImGui::SetCurrentContext(before);
}

TEST_CASE("ImGuiContextScopeHoldsOffTheOverlayRender") {
  ImGuiContext* context = ImGui::CreateContext();
  ImGuiContext* before = ImGui::GetCurrentContext();
  auto render_could_start = [] {
    bool locked = false;
    std::thread([&] {
      locked = band3::ui::OverlayRenderMutex().try_lock();
      if (locked) band3::ui::OverlayRenderMutex().unlock();
    }).join();
    return locked;
  };
  {
    // out-of-frame ImGui work (a dialog closed in a posted task) and the
    // present thread's render of the textures it frees don't overlap
    band3::ui::ImGuiContextScope scope(context);
    CHECK_FALSE(render_could_start());
  }
  CHECK(render_could_start());
  ImGui::DestroyContext(context);
  ImGui::SetCurrentContext(before);
}

TEST_CASE("ImGuiTexturesLetGoStayDestroyedWhenARendererDestroysThem") {
  ImGuiScope imgui;
  const uint8_t pixels[] = {1, 2, 3, 4};
  auto texture = band3::ui::TextureDrawer()->CreateTexture(1, 1, rex::ui::ImmediateTextureFilter::kNearest,
                                                           false, pixels);
  REQUIRE(texture != nullptr);
  ImTextureData* data = rex::ui::TextureRef(texture.get())._TexData;
  REQUIRE(data != nullptr);
  texture.reset();
  // a backend marks it as ImGui 1.92's do (imgui_impl_dx12's DestroyTexture):
  // without WantDestroyNextFrame, SetStatus(Destroyed) means "make it again"
  data->SetStatus(ImTextureStatus_Destroyed);
  CHECK(data->Status == ImTextureStatus_Destroyed);
  CHECK(band3::ui::CollectTextures() == 1);
}
