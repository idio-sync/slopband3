#pragma once
// band3's own presentation through SDL_gpu, for Linux (Vulkan), where there's
// no Direct3D 12 (present_d3d12.h): SDL's swap chain on the game's window,
// cleared each present, with the UI system's overlays drawn on it by Dear
// ImGui's SDL_gpu backend over the native renderer's picture. Its device is
// the native renderer's too (GpuRenderer::ShareDevice), so the picture is read
// where it was drawn (SdlPicture) rather than copied through the CPU.
//
// It builds and runs on Windows as well, for testing without a Linux PC:
// BAND3_PRESENT=sdl in the environment (UsePresentSdl), and
// SDL_GPU_DRIVER=vulkan for Vulkan rather than SDL's Direct3D 12.

#include <memory>

#include "src/Render/v011/present.h"

struct SDL_GPUDevice;
struct SDL_GPUTexture;
struct SDL_GPUTransferBuffer;

namespace band3::render {

struct ImageRect;

// whether band3 presents through SDL_gpu here (always off Windows)
bool UsePresentSdl();

class PresentSdl final : public Present {
 public:
  PresentSdl();
  ~PresentSdl() override;
  PresentSdl(const PresentSdl&) = delete;
  PresentSdl& operator=(const PresentSdl&) = delete;

  // the device, and the swap chain on `window` (an SDL_Window*); false on
  // failure (logged). UI thread.
  bool Create(void* window);

  void* sdl_device() const override;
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
  bool Claimed();

  struct Impl;
  // shared with a Claim waiting for the UI thread
  std::shared_ptr<Impl> impl_;
};

// The native renderer's picture onto PresentSdl's frame: one of gpu_view's
// outputs, or pixels uploaded here (native_present_zero_copy off, the CPU
// renderer). Present thread, inside the picture hook.
class SdlPicture {
 public:
  explicit SdlPicture(SDL_GPUDevice* device) : device_(device) {}
  ~SdlPicture();
  SdlPicture(const SdlPicture&) = delete;
  SdlPicture& operator=(const SdlPicture&) = delete;

  // `texture` (width x height) into `rect` of the window
  void Draw(const PresentFrame& frame, const ImageRect& rect, void* texture, uint32_t width,
            uint32_t height);
  // `rgba` (width x height) becomes the uploaded picture; false if it couldn't
  // (the last one stays)
  bool Upload(const PresentFrame& frame, const uint32_t* rgba, uint32_t width, uint32_t height);
  // the uploaded picture into `rect`; false if there is none
  bool DrawUploaded(const PresentFrame& frame, const ImageRect& rect);

 private:
  SDL_GPUDevice* device_;
  SDL_GPUTexture* texture_ = nullptr;
  SDL_GPUTransferBuffer* buffer_ = nullptr;
  uint32_t width_ = 0, height_ = 0;
};

}  // namespace band3::render
