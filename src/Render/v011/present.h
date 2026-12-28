#pragma once
// What band3's graphics driver presents the window with: Direct3D 12 on
// Windows (present_d3d12.h), SDL_gpu elsewhere (present_sdl.h: Vulkan on
// Linux). Driven by the SDK's present thread (Begin, Overlays, End), set up
// from SetSurface.

#include <cstdint>
#include <functional>

struct ImDrawData;

namespace band3::render {

// What the game's picture is drawn with each present, between Begin's clear
// and the overlays (the native view's present, native_view.cpp): the
// presenter's own objects as void* so this header needs none of its headers
struct PresentFrame {
  // Direct3D 12's; null with SDL_gpu
  void* device = nullptr;  // ID3D12Device*
  void* queue = nullptr;   // ID3D12CommandQueue*
  void* list = nullptr;    // ID3D12GraphicsCommandList*, the back buffer bound
  // SDL_gpu's; null with Direct3D 12
  void* sdl_commands = nullptr;  // SDL_GPUCommandBuffer*, no pass open
  void* sdl_target = nullptr;    // SDL_GPUTexture*, the window's, cleared
  uint32_t width = 0, height = 0;
  // fence values: this present's, and the last the GPU finished; a value
  // finished means everything submitted with it has been drawn
  uint64_t submission_current = 0, submission_completed = 0;
};

class Present {
 public:
  using PictureHook = std::function<void(const PresentFrame&)>;

  virtual ~Present() = default;

  // Direct3D 12's device, queue and factory (ID3D12Device*,
  // ID3D12CommandQueue*, IDXGIFactory4*); null before it's made, and with SDL_gpu
  virtual void* device() const { return nullptr; }
  virtual void* queue() const { return nullptr; }
  virtual void* factory() const { return nullptr; }
  // SDL_gpu's device (SDL_GPUDevice*), which the native renderer draws on too
  // (GpuRenderer::ShareDevice); null with Direct3D 12
  virtual void* sdl_device() const { return nullptr; }

  // draws the picture each present (present thread); empty for none. Any thread.
  virtual void SetPictureHook(PictureHook hook) = 0;

  // the window's client area now (false before it's set up); any thread
  virtual bool ClientSize(uint32_t& width, uint32_t& height) const = 0;
  // whether the window is minimized now; any thread
  virtual bool Minimized() const = 0;
  // waits for a present being recorded to be submitted, then for the GPU to
  // finish everything submitted; false if either timed out (what a present
  // read must then not be released). Not from inside Begin..End. Any thread.
  virtual bool Idle() = 0;
  // the driver's Shutdown, while the UI system is still up: Idle, then the
  // overlays' renderer goes (under the SDK's ImGui context). Presents after
  // draw no overlays.
  virtual void Shutdown() = 0;

  // the window's client area changed size; the next Begin follows it
  virtual void Resize(uint32_t width, uint32_t height) = 0;
  // starts a present: the next back buffer, cleared; false when there is none
  // (not set up, minimized: a zero size)
  virtual bool Begin() = 0;
  // the overlays, between Begin and End
  virtual void Overlays(ImDrawData& draw_data) = 0;
  // finishes the present started by a Begin that returned true
  virtual void End() = 0;
};

}  // namespace band3::render
