// band3's own UI over the game on rexglue v0.11 (rexglue 0.11 port, Milestone
// D): the FPS counter, the song-list QR code, the Instrument Lab, the menu
// shortcut, the pause menu with band3's settings and the banners, and the key
// binds that open them. v0.10's app made these in OnCreateDialogs; this is
// that, for v0.11's UI system (src/sdk_compat/ui_host.h for the dialogs,
// src/Launcher/binds.h for the keys). Make, use and drop it on the UI thread.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>

namespace rex::ui {
class IUISystem;
}

namespace band3 {

class InGameUI {
 public:
  struct Host {
    rex::ui::IUISystem* ui = nullptr;
    // band3.toml, where the settings' Save writes
    std::function<std::filesystem::path()> config_path;
    // starts band3 again and closes this one (settings that need it)
    std::function<void()> restart;
    // closes band3 (the pause menu's Quit)
    std::function<void()> quit;
  };

  explicit InGameUI(Host host);
  ~InGameUI();

  // hides the overlays that need the game (while a launcher shows)
  void SetHidden(bool hidden);

 private:
  struct Dialogs;
  std::unique_ptr<Dialogs> dialogs_;
};

}  // namespace band3
