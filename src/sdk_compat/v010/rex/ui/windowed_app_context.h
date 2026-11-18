// Port stub (rexglue 0.11 port, removed by Milestone D): rexglue v0.10's UI
// thread context. Nothing runs on it in Milestone A; band3's app posts to the
// UI thread through rex::ui::IUISystem::PostTask instead.
// See src/sdk_compat/v010/README.md.
#pragma once

#include <functional>

namespace rex::ui {

class WindowedAppContext {
 public:
  virtual ~WindowedAppContext() = default;
  void CallInUIThreadDeferred(std::function<void()>) {}
  bool CallInUIThread(std::function<void()>) { return false; }
};

}  // namespace rex::ui
