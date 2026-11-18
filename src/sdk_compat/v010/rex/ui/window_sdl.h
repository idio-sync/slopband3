// Port stub (rexglue 0.11 port, removed by Milestone D): rexglue v0.10's SDL
// window, for the harness's key and mouse events. v0.11 owns the window in its
// UI driver; in Milestone A band3 has no window object, so the harness's
// window is null and these are never called. See src/sdk_compat/v010/README.md.
#pragma once

#include <cstdint>

#include <SDL3/SDL_events.h>

namespace rex::ui {

class Window {
 public:
  virtual ~Window() = default;
  uint32_t GetActualPhysicalWidth() const { return 0; }
  uint32_t GetActualPhysicalHeight() const { return 0; }
  void RequestClose() {}
};

class WindowSDL : public Window {
 public:
  bool IsTextInputActive() const { return false; }
  void HandleKeyEvent(const SDL_Event&) {}
  void HandleTextInputEvent(const SDL_Event&) {}
  void HandleMouseEvent(const SDL_Event&) {}
};

}  // namespace rex::ui
