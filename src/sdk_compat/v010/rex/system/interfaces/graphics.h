// Port stub (rexglue 0.11 port, removed by Milestone C): rexglue v0.10's
// graphics system interface, which band3's sync GPU implemented. Lets the sync
// GPU's header compile for the code that asks it (NativeOnly, Active); the sync
// GPU itself is left out of the build until Milestone C makes it a v0.11 Xenos
// graphics driver. See src/sdk_compat/v010/README.md.
#pragma once

#include <cstdint>
#include <filesystem>

#include <rex/input/input.h>  // rex::X_STATUS

namespace rex::runtime {
class FunctionDispatcher;
}
namespace rex::ui {
class GraphicsProvider;
class Presenter;
class WindowedAppContext;
}  // namespace rex::ui
namespace rex::system {
class KernelState;

class IGraphicsSystem {
 public:
  virtual ~IGraphicsSystem() = default;
  virtual X_STATUS SetupPresentation(ui::WindowedAppContext* app_context) = 0;
  virtual X_STATUS SetupGuestGpu(runtime::FunctionDispatcher* function_dispatcher,
                                 KernelState* kernel_state) = 0;
  virtual bool has_presentation() const = 0;
  virtual ui::GraphicsProvider* provider() const { return nullptr; }
  virtual ui::Presenter* presenter() const { return nullptr; }
  virtual void SetInterruptCallback(uint32_t, uint32_t) {}
  virtual void InitializeRingBuffer(uint32_t, uint32_t) {}
  virtual void EnableReadPointerWriteBack(uint32_t, uint32_t) {}
  virtual void Shutdown() = 0;
};

}  // namespace rex::system
