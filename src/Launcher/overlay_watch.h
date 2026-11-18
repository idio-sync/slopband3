// Whether the SDK overlay band3 asked for (the pause menu's "Every SDK
// setting", the SDK's "settings" overlay) is showing. rexglue v0.11 only says
// whether any of its overlays shows (IUISystem::IsAnyOverlayVisible), so the
// one band3 asked for counts from its ask until it has shown and gone (F4
// closes it too); an overlay shown after that (F3's) isn't band3's. UI thread.
#pragma once

namespace band3::launcher {

class OverlayWatch {
 public:
  void Asked() {
    asked_ = true;
    seen_ = false;
  }
  void Closed() { asked_ = false; }
  // whether band3's overlay shows, given whether any SDK overlay does
  bool Open(bool any_visible) {
    if (!asked_) return false;
    if (any_visible) {
      seen_ = true;
    } else if (seen_) {
      asked_ = false;
    }
    return any_visible;
  }

 private:
  bool asked_ = false;
  bool seen_ = false;
};

}  // namespace band3::launcher
