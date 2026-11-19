#include "binds.h"

#include <atomic>
#include <mutex>
#include <string>

#include <imgui.h>

#include <rex/hid/input_system.h>
#include <rex/logging/logger.h>
#include <rex/module.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/ui_system.h>

#include <memory>
#include <vector>

#include "bind_table.h"
#include "key_capture.h"
#include "src/sdk_compat/cvar.h"

// the keys, as v0.10's binds named them (rex::ui::RegisterBind's defaults), in
// the category v0.10 gave them: the SDK settings page's Keys, where a row
// waits for a key (generated_rows.h)
REXCVAR_DEFINE_STRING(bind_pause_menu, "Escape", "Input/Keybinds/System",
                      "Key that opens band3's pause menu (Settings, Instrument Lab, Quit)");
REXCVAR_DEFINE_STRING(bind_instrument_lab, "F6", "Input/Keybinds/System", "Key that toggles the Instrument Lab");
REXCVAR_DEFINE_STRING(bind_native_view, "F9", "Input/Keybinds/System", "Key that toggles the native view (experimental)");
REXCVAR_DEFINE_STRING(bind_renderer, "F8", "Input/Keybinds/System",
                      "Key that switches between the native and the emulated GPU's picture (renderer both only)");
REXCVAR_DEFINE_STRING(bind_liveless_rooms, "F10", "Input/Keybinds/System", "Key that opens or closes the Liveless Rooms menu");
REXCVAR_DEFINE_STRING(bind_music_video_earlier, "LBracket", "Input/Keybinds/System",
                      "Key that shows the playing music video 50 ms earlier");
REXCVAR_DEFINE_STRING(bind_music_video_later, "RBracket", "Input/Keybinds/System",
                      "Key that shows the playing music video 50 ms later");

namespace band3::binds {

namespace {

BindTable g_table;
rex::ui::IUISystem* g_ui = nullptr;
rex::ScopeGuard g_listening;

// Presses waiting for the dialogs' draw: band3's dialogs draw and change their
// views with ImGui's frame current (v0.10 ran binds there too), which key
// events and the harness don't have
std::mutex g_pending_mutex;
std::vector<std::string> g_pending_names;
std::vector<rex::VirtualKey> g_pending_keys;
std::vector<std::function<void()>> g_pending_work;

// ImGui's frame as the bind runner last drew, for the key listener, which runs
// outside ImGui's frame (launcher::KeyCaptureActive takes it)
std::atomic<int> g_frame{0};

rex::VirtualKey ParseKey(std::string_view name);

class BindRunner final : public rex::ui::ImGuiDialog {
 public:
  BindRunner() : rex::ui::ImGuiDialog(nullptr) {}

 protected:
  void OnDraw(ImGuiIO&) override {
    g_frame.store(ImGui::GetFrameCount(), std::memory_order_relaxed);
    std::vector<std::string> names;
    std::vector<rex::VirtualKey> keys;
    std::vector<std::function<void()>> work;
    {
      std::lock_guard lock(g_pending_mutex);
      names.swap(g_pending_names);
      keys.swap(g_pending_keys);
      work.swap(g_pending_work);
    }
    // a bind rebound in the settings takes its new key now (parsed again only
    // when its setting's text changed)
    for (const std::string& setting : g_table.Settings()) {
      g_table.FollowKeyName(setting, rex::cvar::GetFlagByName(setting), ParseKey);
    }
    for (const rex::VirtualKey key : keys) g_table.OnKeyDown(key, false);
    for (const std::string& name : names) g_table.Press(name);
    for (const auto& fn : work) fn();
  }
};

std::unique_ptr<BindRunner> g_runner;

// a key's name as v0.10 wrote it, or as v0.11 does
rex::VirtualKey ParseKey(std::string_view name) {
  if (name.empty()) return rex::VirtualKey::kNone;
  rex::hid::IInputSystem* input = REX_INTERFACE(rex::hid::IInputSystem);
  if (input) {
    const rex::VirtualKey key = input->ParseVirtualKey(name);
    if (key != rex::VirtualKey::kNone) return key;
  }
  // v0.10's names v0.11 may spell otherwise
  if (name == "LBracket") return rex::VirtualKey(0xDB);  // VK_OEM_4
  if (name == "RBracket") return rex::VirtualKey(0xDD);  // VK_OEM_6
  if (name == "Escape") return rex::VirtualKey::kEscape;
  REXLOG_WARN("binds: no key is named \"{}\"", name);
  return rex::VirtualKey::kNone;
}

rex::VirtualKey KeyOf(std::string_view setting) {
  return ParseKey(rex::cvar::GetFlagByName(std::string(setting)));
}

class KeyListener final : public rex::ui::IUIEventListener {
 public:
  void OnUIEvent(const rex::ui::UIEvent&) override {}
  void OnInputEvent(rex::InputEvent& event) override {
    using Type = rex::InputEvent::Type;
    // a key bind's settings row waiting for a key (launcher/key_capture.h):
    // the press is the row's, which reads it from ImGui (fed whatever a
    // listener marks), so no bind, the SDK's or the game's keyboard takes it,
    // nor its repeats until it comes up
    if (event.type == Type::kKeyUp) guard_.Up(uint16_t(event.key));
    if (event.type == Type::kFocusLost) guard_.Clear();
    if (event.type == Type::kKeyDown &&
        guard_.Down(uint16_t(event.key), event.repeat,
                    launcher::KeyCaptureActive(g_frame.load(std::memory_order_relaxed)))) {
      event.handled = true;
      return;
    }
    // a key keyboard search took (typing in the song list) isn't a bind's
    if (event.type != Type::kKeyDown || event.handled) return;
    // keys typed into a text field are the field's
    if (ImGuiWantsText() || event.key == rex::VirtualKey::kNone) return;
    // a bound key is band3's, its repeats too: the game's keyboard and the
    // SDK's own binds don't also take it (as v0.10's binds consumed theirs)
    if (g_table.HasKey(event.key)) event.handled = true;
    if (event.repeat) return;
    std::lock_guard lock(g_pending_mutex);
    g_pending_keys.push_back(event.key);
  }

 private:
  bool ImGuiWantsText() const { return g_ui && g_ui->GetImGuiIO().WantTextInput; }

  launcher::BindGuard guard_;
};

KeyListener g_listener;

}  // namespace

void Start(rex::ui::IUISystem& ui) {
  g_ui = &ui;
  g_runner = std::make_unique<BindRunner>();
  g_listening = ui.AddEventListener(g_listener);
}

void Stop() {
  g_listening.Reset();
  g_runner.reset();
  g_ui = nullptr;
}

void Register(std::string_view setting, std::function<void()> action) {
  const rex::VirtualKey key = KeyOf(setting);
  g_table.Set(setting, key, std::move(action));
  REXLOG_DEBUG("binds: {} on key {}", setting, int(key));
}

void Unregister(std::string_view setting) { g_table.Remove(setting); }

bool RunInFrame(std::function<void()> fn) {
  if (!g_runner) return false;
  std::lock_guard lock(g_pending_mutex);
  g_pending_work.push_back(std::move(fn));
  return true;
}

bool Press(std::string_view setting) {
  bool known = false;
  const std::string name(setting);
  // registered at startup, on the UI thread, before anyone presses
  for (const std::string& bind : g_table.Settings()) known |= bind == name;
  if (!known) return false;
  std::lock_guard lock(g_pending_mutex);
  g_pending_names.push_back(name);
  return true;
}

}  // namespace band3::binds
