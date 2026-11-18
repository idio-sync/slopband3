#include "band3_gpu_driver.h"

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

namespace band3::render {

namespace {

// logs each call the first time, with its thread, to learn v0.11's order
void First(std::atomic<bool>& seen, std::string_view what) {
  if (seen.exchange(true)) return;
  REXLOG_INFO("gpu band3: first {} (thread {})", what,
              std::hash<std::thread::id>{}(std::this_thread::get_id()) & 0xFFFF);
}

// Task 2's stub: no guest GPU, no picture
class Band3GpuDriver final : public rex::gpu::IXenosGraphicsDriver {
 public:
  std::string_view GetName() const override { return kGpuDriverName; }

  rex::Result<void> Initialize(rex::IDriverContext&) override {
    First(seen_[0], "Initialize");
    return rex::Ok();
  }
  void Shutdown() override { First(seen_[1], "Shutdown"); }

  rex::Result<void> SetSurface(const rex::NativeWindow&) override {
    First(seen_[2], "SetSurface");
    return rex::Ok();
  }

  rex::Result<void> AttachTitle(const rex::TitleInfo&, rex::IPhysicalMemory&, rex::IPhysicalWriteWatch&,
                                rex::IGuestInterrupts&) override {
    First(seen_[3], "AttachTitle");
    return rex::Ok();
  }
  void DetachTitle() override { First(seen_[4], "DetachTitle"); }

  rex::gpu::FrameStatus WaitForFrame(rex::u32 timeout_ms) override {
    First(seen_[5], "WaitForFrame");
    std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
    return {};
  }
  void ResizeSurface(rex::u32, rex::u32) override { First(seen_[6], "ResizeSurface"); }
  bool BeginPresent() override {
    First(seen_[7], "BeginPresent");
    return false;
  }
  void EndPresent() override { First(seen_[8], "EndPresent"); }
  void RenderOverlays(ImDrawData&) override { First(seen_[9], "RenderOverlays"); }

  void InitializeRingBuffer(rex::u32 address, rex::u32 size_log2) override {
    First(seen_[10], "InitializeRingBuffer");
    REXLOG_INFO("gpu band3: ring buffer at {:#x}, 2^{} bytes", address, size_log2);
  }
  void EnableReadPointerWriteBack(rex::u32, rex::u32) override { First(seen_[11], "EnableReadPointerWriteBack"); }
  rex::u32 ReadRegister(rex::u32 index) override {
    First(seen_[12], "ReadRegister");
    std::lock_guard lock(mutex_);
    return index < registers_.size() ? registers_[index] : 0;
  }
  void WriteRegister(rex::u32 index, rex::u32 value) override {
    First(seen_[13], "WriteRegister");
    std::lock_guard lock(mutex_);
    if (index < registers_.size()) registers_[index] = value;
  }

 private:
  std::array<std::atomic<bool>, 16> seen_{};
  std::mutex mutex_;
  std::array<rex::u32, 0x10000> registers_{};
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
