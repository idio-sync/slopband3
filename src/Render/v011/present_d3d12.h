#pragma once
// band3's own presentation with its v0.11 graphics driver (Milestone C, Task 4):
// a Direct3D 12 flip-model swap chain on the game's window, cleared each
// present, with the UI system's overlays (band3's dialogs, the SDK's) drawn on
// it by Dear ImGui's DX12 backend, textures included (ImGui 1.92's
// RendererHasTextures). The native picture joins it in Task 5. Driven by the
// SDK's present thread (Begin, Overlays, End), set up from SetSurface. A lost
// device aborts so the crash trace has DRED, as on v0.10. Windows only.

#include <cstdint>
#include <memory>

struct ImDrawData;

namespace band3::render {

class PresentD3D12 {
 public:
  PresentD3D12();
  ~PresentD3D12();
  PresentD3D12(const PresentD3D12&) = delete;
  PresentD3D12& operator=(const PresentD3D12&) = delete;

  // the device and the swap chain on `hwnd` (an HWND); false on failure (logged)
  bool Create(void* hwnd);
  // the window's client area changed size; the next Begin resizes the buffers
  void Resize(uint32_t width, uint32_t height);
  // starts a present: the next back buffer, cleared; false when there is none
  // (no swap chain, minimized: a zero size)
  bool Begin();
  // the overlays, between Begin and End
  void Overlays(ImDrawData& draw_data);
  // finishes the present started by a Begin that returned true
  void End();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace band3::render
