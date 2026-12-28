#pragma once

#include <cstdint>
#include <memory>

#include <rex/guest.h>
#include <rex/result.h>
#include <rex/title.h>

#include "src/Render/gamma_ramp.h"
#include "src/Render/sync_gpu/sync_cp.h"

// The guest's GPU with renderer native, inside band3's v0.11 graphics driver
// (src/Render/v011/band3_gpu_driver.cpp), which hands it the driver calls:
//
// - The GPU's registers (the driver's ReadRegister/WriteRegister) go to the
//   sync-only CP (sync_cp.h), run by "band3 GPU sync" on each write-pointer
//   move; "band3 GPU vblank" ticks at the guest refresh rate or every 1 ms
//   (SetVblankFreeRunning). Both are the SDK's host threads (StartHostThread),
//   since the guest's interrupt handler they raise (source 0 vblank, 1
//   INTERRUPT; RaiseGraphicsInterrupt) takes a spin lock and reads the kernel
//   clock; that spin lock keeps the two apart.
// - The vblank thread also runs the StallWatch and logs a packet summary
//   every 10 s.
//
// Presentation is the driver's own (Milestone C, Task 4); v0.10's SDK
// presenter is gone.

namespace band3::render::sync_gpu {

struct SyncGpuStats {
    SyncCpStats cp;
    uint64_t vblanks = 0;
    // kernel + user CPU time; -1 if unknown (other OSes, or not started)
    double thread_ms = -1;
    double vblank_thread_ms = -1;
};

class Band3GraphicsSystem final {
public:
    Band3GraphicsSystem();
    ~Band3GraphicsSystem();
    Band3GraphicsSystem(const Band3GraphicsSystem&) = delete;
    Band3GraphicsSystem& operator=(const Band3GraphicsSystem&) = delete;

    // The title's GPU starts (the driver's AttachTitle): its memory, the
    // interrupts and threads it raises, its video mode. Detach stops the
    // threads (DetachTitle, Shutdown).
    rex::Result<void> Attach(const rex::TitleInfo& info, rex::IPhysicalMemory& memory,
                             rex::IGuestInterrupts& interrupts);
    void Detach();

    // the GPU's registers by index, as the guest reads and writes them
    uint32_t ReadRegister(uint32_t index);
    void WriteRegister(uint32_t index, uint32_t value);
    void InitializeRingBuffer(uint32_t ptr, uint32_t size_log2);
    void EnableReadPointerWriteBack(uint32_t ptr, uint32_t block_size_log2);

    // vblank every 1 ms instead of at the refresh rate, set by the frame cap
    // (frame_pacing.h's SetVsyncForCap). native_vblank_free_running forces
    // it on regardless. Any thread, any time.
    void SetVblankFreeRunning(bool free_running);
    GammaRamp DisplayGamma() const;
    SyncGpuStats Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Whether band3's driver can present here (v011/present.h): Windows and Linux
bool CanPresentNativeOnly();

// null unless renderer native (band3's driver attached). Any thread.
Band3GraphicsSystem* Active();

}  // namespace band3::render::sync_gpu
