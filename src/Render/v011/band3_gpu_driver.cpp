#include "band3_gpu_driver.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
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

#include "src/Render/sync_gpu/sync_graphics_system.h"
#include "src/Render/v011/present_d3d12.h"

namespace band3::render {

namespace {

// logs each call the first time, with its thread, to learn v0.11's order
void First(std::atomic<bool>& seen, std::string_view what) {
  if (seen.exchange(true)) return;
  REXLOG_INFO("gpu band3: first {} (thread {})", what,
              std::hash<std::thread::id>{}(std::this_thread::get_id()) & 0xFFFF);
}

// the guest's GPU (sync_gpu) and band3's own presentation (present_d3d12.h);
// the native picture joins it in Task 5
class Band3GpuDriver final : public rex::gpu::IXenosGraphicsDriver {
 public:
  std::string_view GetName() const override { return kGpuDriverName; }

  rex::Result<void> Initialize(rex::IDriverContext&) override {
    First(seen_[0], "Initialize");
    return rex::Ok();
  }
  void Shutdown() override {
    First(seen_[1], "Shutdown");
    gpu_.Detach();
  }

  rex::Result<void> SetSurface(const rex::NativeWindow& window) override {
    First(seen_[2], "SetSurface");
    if (window.type != rex::NativeWindow::Type::kWin32 || !present_.Create(window.window)) {
      return rex::Err(rex::ErrorCategory::kNotFound, "band3's driver can't present to this window");
    }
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

  // a present a frame (Task 5 waits for the native picture's frames)
  rex::gpu::FrameStatus WaitForFrame(rex::u32 timeout_ms) override {
    First(seen_[5], "WaitForFrame");
    std::this_thread::sleep_for(std::chrono::milliseconds(std::min<rex::u32>(timeout_ms, 16)));
    return {};
  }
  void ResizeSurface(rex::u32 width, rex::u32 height) override {
    First(seen_[6], "ResizeSurface");
    present_.Resize(width, height);
  }
  bool BeginPresent() override {
    First(seen_[7], "BeginPresent");
    return present_.Begin();
  }
  void EndPresent() override {
    First(seen_[8], "EndPresent");
    present_.End();
  }
  void RenderOverlays(ImDrawData& draw_data) override {
    First(seen_[9], "RenderOverlays");
    present_.Overlays(draw_data);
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
  std::array<std::atomic<bool>, 16> seen_{};
  sync_gpu::Band3GraphicsSystem gpu_;
  PresentD3D12 present_;
};

std::unique_ptr<rex::IDriver> CreateBand3GpuDriver() { return std::make_unique<Band3GpuDriver>(); }

constexpr rex::DriverRegistration kDrivers[] = {
    {rex::DriverType::kGraphics, kGpuDriverName, rex::GraphicsFamily::kXenos, &CreateBand3GpuDriver},
};

class Module final : public rex::IModule, public rex::IDriverModule {
 public:
  REX_MODULE_SERVES(rex::IDriverModule)

  std::string_view GetName() const override { return "band3-gpu"; }
  rex::Result<void> Connect(rex::IInterfaceFactory&) override { return rex::Ok(); }
  void Disconnect() override {}
  rex::Result<void> Init() override { return rex::Ok(); }
  void Shutdown() override {}
  rex::IInterface* QueryInterface(std::string_view name, rex::u32 version) override {
    return rex::FindModuleInterface<rex::IDriverModule>(*this, name, version);
  }

  std::span<const rex::DriverRegistration> GetDrivers() const override { return kDrivers; }
};

}  // namespace

rex::IModule& Band3GpuModule() {
  static Module module;
  return module;
}

}  // namespace band3::render
