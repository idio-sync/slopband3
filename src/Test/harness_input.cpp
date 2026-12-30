#include "harness_input.h"

#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

namespace band3::test::harness_input {

namespace {

// band3's only SDL window: the game's
SDL_Window* GameWindow() {
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  SDL_Window* window = windows && count > 0 ? windows[0] : nullptr;
  SDL_free(windows);
  return window;
}

// window pixels to SDL's window coordinates
float Scale(SDL_Window* window) {
  const float density = SDL_GetWindowPixelDensity(window);
  return density > 0.0f ? 1.0f / density : 1.0f;
}

bool Push(SDL_Event& event) { return SDL_PushEvent(&event); }

}  // namespace

bool HasWindow() { return GameWindow() != nullptr; }

std::optional<std::pair<int, int>> PixelSize() {
  SDL_Window* window = GameWindow();
  if (!window || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)) return std::nullopt;
  int w = 0, h = 0;
  if (!SDL_GetWindowSizeInPixels(window, &w, &h) || w <= 0 || h <= 0) return std::nullopt;
  return std::make_pair(w, h);
}

bool TakingText() {
  SDL_Window* window = GameWindow();
  return window && SDL_TextInputActive(window);
}

bool Key(int scancode, uint32_t keycode, bool shift, bool down) {
  SDL_Window* window = GameWindow();
  if (!window) return false;
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.timestamp = SDL_GetTicksNS();
  event.key.windowID = SDL_GetWindowID(window);
  event.key.scancode = static_cast<SDL_Scancode>(scancode);
  event.key.key = keycode;
  event.key.mod = shift ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
  event.key.down = down;
  return Push(event);
}

bool Text(char c) {
  SDL_Window* window = GameWindow();
  if (!window) return false;
  // SDL copies the event, not necessarily the text it points to, so each
  // character is in a slot of a ring that lives until long after the UI
  // thread has read it (it reads its queue every frame)
  static char ring[1024][2];
  static std::atomic<uint32_t> next{0};
  char* typed = ring[next.fetch_add(1) % 1024];
  typed[0] = c;
  typed[1] = 0;
  SDL_Event event{};
  event.type = SDL_EVENT_TEXT_INPUT;
  event.text.timestamp = SDL_GetTicksNS();
  event.text.windowID = SDL_GetWindowID(window);
  event.text.text = typed;
  return Push(event);
}

bool MouseMove(int32_t x, int32_t y) {
  SDL_Window* window = GameWindow();
  if (!window) return false;
  const float scale = Scale(window);
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.timestamp = SDL_GetTicksNS();
  event.motion.windowID = SDL_GetWindowID(window);
  event.motion.x = float(x) * scale;
  event.motion.y = float(y) * scale;
  return Push(event);
}

bool MouseClick(int32_t x, int32_t y, bool right) {
  SDL_Window* window = GameWindow();
  if (!window) return false;
  const float scale = Scale(window);
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  event.button.timestamp = SDL_GetTicksNS();
  event.button.windowID = SDL_GetWindowID(window);
  event.button.button = uint8_t(right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT);
  event.button.down = true;
  event.button.clicks = 1;
  event.button.x = float(x) * scale;
  event.button.y = float(y) * scale;
  if (!Push(event)) return false;
  event.type = SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.down = false;
  return Push(event);
}

bool MouseWheel(int32_t x, int32_t y, int notches) {
  SDL_Window* window = GameWindow();
  if (!window) return false;
  const float scale = Scale(window);
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_WHEEL;
  event.wheel.timestamp = SDL_GetTicksNS();
  event.wheel.windowID = SDL_GetWindowID(window);
  event.wheel.y = float(notches);
  event.wheel.mouse_x = float(x) * scale;
  event.wheel.mouse_y = float(y) * scale;
  return Push(event);
}

bool DropFiles(const std::vector<std::string>& paths) {
  SDL_Window* window = GameWindow();
  if (!window) return false;
  // as in Text: the paths live until long after the UI thread has read them
  static std::mutex mutex;
  static std::deque<std::string> kept;
  std::lock_guard lock(mutex);
  while (kept.size() > 1024) kept.pop_front();
  const auto send = [&](uint32_t type, const char* data) {
    SDL_Event event{};
    event.type = type;
    event.drop.timestamp = SDL_GetTicksNS();
    event.drop.windowID = SDL_GetWindowID(window);
    event.drop.data = data;
    return Push(event);
  };
  bool sent = send(SDL_EVENT_DROP_BEGIN, nullptr);
  for (const std::string& path : paths) sent = send(SDL_EVENT_DROP_FILE, kept.emplace_back(path).c_str()) && sent;
  return send(SDL_EVENT_DROP_COMPLETE, nullptr) && sent;
}

}  // namespace band3::test::harness_input
