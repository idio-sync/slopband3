#include "band3_gpu_driver.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>
#include <thread>

#include <rex/driver.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/gpu/xenos_graphics_driver.h>
#include <rex/logging/logger.h>
#include <rex/platform/native_window.h>

#include "src/Render/native_view.h"
#include "src/crash_trace.h"
#include "src/Render/sync_gpu/native_only.h"
#include "src/Render/sync_gpu/sync_graphics_system.h"
#include "src/Render/v011/present_sdl.h"
#ifdef _WIN32
#include "src/Render/v011/present_d3d12.h"
#endif

namespace band3::render {

namespace {

// logs each call the first time, with its thread, to learn v0.11's order
void First(std::atomic<bool>& seen, std::string_view what) {
  if (seen.exchange(true)) return;
  REXLOG_INFO("gpu band3: first {} (thread {})", what,
              std::hash<std::thread::id>{}(std::this_thread::get_id()) & 0xFFFF);
}

// the guest's GPU (sync_gpu), band3's own presentation (present.h) and
// the native renderer's picture on it (native_view.h): renderer native, the
// sync-only GPU (sync_gpu/native_only.h)
class Band3GpuDriver final : public rex::gpu::IXenosGraphicsDriver {
 public:
  std::string_view GetName() const override { return kGpuDriverName; }

  rex::Result<void> Initialize(rex::IDriverContext&) override {
    First(seen_[0], "Initialize");
    // no emulated GPU under band3's driver: the native renderer's picture only
    sync_gpu::SetNativeOnly(true);
    return rex::Ok();
  }
  void Shutdown() override {
    First(seen_[1], "Shutdown");
    (void)StopNativePresent();
    if (present_) present_->Shutdown();
#ifdef _WIN32
    // presents are over: no device for DRED to read from now
    crash_trace::WatchD3D12Device(nullptr, nullptr);
#endif
    gpu_.Detach();
    window_ = {};
  }

  rex::Result<void> SetSurface(const rex::NativeWindow& window) override {
    First(seen_[2], "SetSurface");
    // called again when the native window changes; a desktop window keeps its
    // handle, and the device and swap chain made for it stay
    if (window_.window && window.type == window_.type && window.window == window_.window) return rex::Ok();
    if (window_.window) {
      REXLOG_ERROR("gpu band3: the window was replaced, which band3's driver can't follow");
      return rex::Err(rex::ErrorCategory::kRuntime, "band3's driver can't move to another window");
    }
    if (!CreatePresent(window)) {
      return rex::Err(rex::ErrorCategory::kNotFound, "band3's driver can't present to this window");
    }
    window_ = window;
    // UI thread, before any title: the native picture follows the renderer
    // from here; each published frame wakes WaitForFrame
    StartNativePresent(present_.get(), [this] {
      {
        std::lock_guard lock(frame_mutex_);
        frame_published_ = true;
      }
      frame_cv_.notify_one();
    });
    return rex::Ok();
  }

  rex::Result<void> AttachTitle(const rex::TitleInfo& info, rex::IPhysicalMemory& memory,
                                rex::IPhysicalWriteWatch&, rex::IGuestInterrupts& interrupts) override {
    First(seen_[3], "AttachTitle");
    return gpu_.Attach(info, memory, interrupts);
  }
  void DetachTitle() override {
    First(seen_[4], "DetachTitle");
    gpu_.Detach();
  }

  // a present for each frame the native renderer publishes; without one
  // (before a title, minimized, a hold) every kIdlePresent, so the overlays
  // still draw
  rex::gpu::FrameStatus WaitForFrame(rex::u32 timeout_ms) override {
    First(seen_[5], "WaitForFrame");
    std::unique_lock lock(frame_mutex_);
    frame_cv_.wait_for(lock, std::chrono::milliseconds(std::min<rex::u32>(timeout_ms, kIdlePresentMs)),
                       [this] { return frame_published_; });
    rex::gpu::FrameStatus status;
    status.new_frame = frame_published_;
    frame_published_ = false;
    return status;
  }
  void ResizeSurface(rex::u32 width, rex::u32 height) override {
    First(seen_[6], "ResizeSurface");
    if (present_) present_->Resize(width, height);
  }
  bool BeginPresent() override {
    First(seen_[7], "BeginPresent");
    if (!present_) return false;
    // renderer native pauses the worker while minimized (NativePresentMinimized)
    const bool minimized = present_->Minimized();
    if (minimized != minimized_) {
      minimized_ = minimized;
      NativePresentMinimized(minimized);
    }
    return present_->Begin();
  }
  void EndPresent() override {
    First(seen_[8], "EndPresent");
    present_->End();
  }
  void RenderOverlays(ImDrawData& draw_data) override {
    First(seen_[9], "RenderOverlays");
    present_->Overlays(draw_data);
  }

  void InitializeRingBuffer(rex::u32 address, rex::u32 size_log2) override {
    First(seen_[10], "InitializeRingBuffer");
    gpu_.InitializeRingBuffer(address, size_log2);
  }
  void EnableReadPointerWriteBack(rex::u32 address, rex::u32 block_size_log2) override {
    First(seen_[11], "EnableReadPointerWriteBack");
    gpu_.EnableReadPointerWriteBack(address, block_size_log2);
  }
  rex::u32 ReadRegister(rex::u32 index) override {
    First(seen_[12], "ReadRegister");
    return gpu_.ReadRegister(index);
  }
  void WriteRegister(rex::u32 index, rex::u32 value) override {
    First(seen_[13], "WriteRegister");
    gpu_.WriteRegister(index, value);
  }

 private:
  // Direct3D 12 on Windows, else SDL_gpu (UsePresentSdl)
  bool CreatePresent(const rex::NativeWindow& window) {
#ifdef _WIN32
    if (!UsePresentSdl()) {
      auto d3d12 = std::make_unique<PresentD3D12>();
      if (window.type != rex::NativeWindow::Type::kWin32 || !d3d12->Create(window.window)) return false;
      present_ = std::move(d3d12);
      return true;
    }
#endif
    auto sdl = std::make_unique<PresentSdl>();
    if (!sdl->Create(window.sdl)) return false;
    present_ = std::move(sdl);
    return true;
  }

  static constexpr rex::u32 kIdlePresentMs = 50;

  std::array<std::atomic<bool>, 16> seen_{};
  sync_gpu::Band3GraphicsSystem gpu_;
  std::unique_ptr<Present> present_;  // from SetSurface on
  std::mutex frame_mutex_;
  std::condition_variable frame_cv_;
  bool frame_published_ = false;
  // present thread
  bool minimized_ = false;
  // the window SetSurface made the swap chain for
  rex::NativeWindow window_;
};

std::unique_ptr<rex::IDriver> CreateBand3GpuDriver() { return std::make_unique<Band3GpuDriver>(); }

constexpr rex::DriverRegistration kDrivers[] = {
    {rex::DriverType::kGraphics, kGpuDriverName, rex::GraphicsFamily::kXenos, &CreateBand3GpuDriver},
};

class Module final : public rex::Module, public rex::IDriverModule {
 public:
  REX_MODULE_NAME("band3-gpu")
  REX_SERVES(rex::IDriverModule)

  std::span<const rex::DriverRegistration> GetDrivers() const override { return kDrivers; }
};

}  // namespace

rex::IModule& Band3GpuModule() {
  static Module module;
  return module;
}

}  // namespace band3::render
