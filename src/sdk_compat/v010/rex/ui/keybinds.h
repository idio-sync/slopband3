// Port stub (rexglue 0.11 port, removed by Milestone D): rexglue v0.10's key
// binds. Binds register nothing and no key event is delivered in Milestone A.
// See src/sdk_compat/v010/README.md.
#pragma once

#include <functional>
#include <string>
#include <string_view>

#include <rex/input_keys.h>

namespace rex::ui {

using rex::VirtualKey;

class Window;

// v0.10's key event, as band3's harness and app build one to press a bind
class KeyEvent {
 public:
  KeyEvent(Window* target, VirtualKey key, int repeat_count, bool prev_state, bool modifier_shift,
           bool modifier_ctrl, bool modifier_alt, bool modifier_super)
      : target_(target), key_(key) {
    (void)repeat_count, (void)prev_state, (void)modifier_shift, (void)modifier_ctrl,
        (void)modifier_alt, (void)modifier_super;
  }
  Window* target() const { return target_; }
  VirtualKey virtual_key() const { return key_; }

 private:
  Window* target_;
  VirtualKey key_;
};

inline VirtualKey ParseVirtualKey(std::string_view) { return VirtualKey::kNone; }
inline std::string VirtualKeyToString(VirtualKey) { return {}; }
inline void RegisterBind(std::string_view, std::string_view, std::string_view,
                         std::function<void()>) {}
inline void UnregisterBind(std::string_view) {}
inline bool ProcessKeyEvent(KeyEvent&) { return false; }

}  // namespace rex::ui
