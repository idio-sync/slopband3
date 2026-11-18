#pragma once
// band3's own presentation with its v0.11 graphics driver (Milestone C, Task 4):
// a Direct3D 12 flip-model swap chain on the game's window, cleared each
// present, with the UI system's overlays (band3's dialogs, the SDK's) drawn on
// it by Dear ImGui's DX12 backend, textures included (ImGui 1.92's
// RendererHasTextures). The native picture joins it in Task 5. Driven by the
// SDK's present thread (Begin, Overlays, End), set up from SetSurface. A lost
// device aborts so the crash trace has DRED, as on v0.10. Windows only.

#include <cstdint>
#include <functional>
#include <memory>

struct ImDrawData;

namespace band3::render {

// What the game's picture is drawn with each present, between Begin's clear
// and the overlays (the native view's present, native_view.cpp): Direct3D 12
// objects as void* so this header needs none of its headers
struct PresentFrame {
  void* device = nullptr;  // ID3D12Device*
  void* queue = nullptr;   // ID3D12CommandQueue*
  void* list = nullptr;    // ID3D12GraphicsCommandList*, the back buffer bound
  uint32_t width = 0, height = 0;
  // fence values: this present's, and the last the GPU finished; a value
  // finished means everything submitted with it has been drawn
  uint64_t submission_current = 0, submission_completed = 0;
};

class PresentD3D12 {
 public:
  using PictureHook = std::function<void(const PresentFrame&)>;

  // the device and queue Create made (ID3D12Device*, ID3D12CommandQueue*,
  // IDXGIFactory4*); null before
  void* device() const;
  void* queue() const;
  void* factory() const;

  // draws the picture each present (present thread); empty for none. Any thread.
  void SetPictureHook(PictureHook hook);

  // the window's client area now (false before Create); any thread
  bool ClientSize(uint32_t& width, uint32_t& height) const;
  // whether the window is minimized now; any thread
  bool Minimized() const;
  // waits for a present being recorded to be submitted, then for the GPU to
  // finish everything submitted; false if either timed out (what a present
  // read must then not be released). Not from inside Begin..End. Any thread.
  bool Idle();
  // the driver's Shutdown, while the UI system is still up: Idle, then the
  // overlays' renderer goes (under the SDK's ImGui context). Presents after
  // draw no overlays.
  void Shutdown();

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
