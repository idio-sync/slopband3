// rexglue v0.10's UI thread context, kept for band3 code that posts to the UI
// thread through it (the harness, the UI round-trip probe), over v0.11's
// IUISystem::PostTask. Removed by Milestone D, once that code asks the UI
// system itself. See src/sdk_compat/v010/README.md.
#pragma once

#include <functional>

#include <rex/ui/ui_system.h>

namespace rex::ui {

class WindowedAppContext {
 public:
  // null ui: every call does nothing (and a synchronous one returns at once)
  explicit WindowedAppContext(IUISystem* ui = nullptr) : ui_(ui) {}
  virtual ~WindowedAppContext() = default;

  void CallInUIThreadDeferred(std::function<void()> fn) {
    if (ui_) ui_->PostTask([fn = std::move(fn)] { fn(); });
  }

  // posts fn and returns whether it was posted (v0.10: whether it ran)
  bool CallInUIThread(std::function<void()> fn) {
    if (!ui_) return false;
    CallInUIThreadDeferred(std::move(fn));
    return true;
  }

  // runs fn on the UI thread and waits for it, through the UI system's own
  // synchronous call, which gives up (false) once the UI system has stopped,
  // so a caller during shutdown isn't left waiting on a loop that's gone
  bool CallInUIThreadSynchronous(const std::function<void()>& fn) {
    if (!ui_) return false;
    if (ui_->IsUIThread()) {
      fn();
      return true;
    }
    return ui_->RunSynchronous([&fn] { fn(); });
  }

 private:
  IUISystem* ui_;
};

}  // namespace rex::ui
