#pragma once
// band3's own presentation with its v0.11 graphics driver (Milestone C, Task 4):
// a Direct3D 12 flip-model swap chain on the game's window, cleared each
// present, with the UI system's overlays (band3's dialogs, the SDK's) drawn on
// it by Dear ImGui's DX12 backend, textures included (ImGui 1.92's
// RendererHasTextures), over the native renderer's picture. Driven by the
// SDK's present thread (Begin, Overlays, End), set up from SetSurface. A lost
// device aborts so the crash trace has DRED, as on v0.10. Windows only.

#include <memory>

#include "src/Render/v011/present.h"

namespace band3::render {

class PresentD3D12 final : public Present {
 public:
  PresentD3D12();
  ~PresentD3D12() override;
  PresentD3D12(const PresentD3D12&) = delete;
  PresentD3D12& operator=(const PresentD3D12&) = delete;

  // the device and the swap chain on `hwnd` (an HWND); false on failure (logged)
  bool Create(void* hwnd);

  void* device() const override;
  void* queue() const override;
  void* factory() const override;
  void SetPictureHook(PictureHook hook) override;
  bool ClientSize(uint32_t& width, uint32_t& height) const override;
  bool Minimized() const override;
  bool Idle() override;
  void Shutdown() override;
  void Resize(uint32_t width, uint32_t height) override;
  bool Begin() override;
  void Overlays(ImDrawData& draw_data) override;
  void End() override;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace band3::render
