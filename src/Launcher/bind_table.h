// band3's key binds on rexglue v0.11 (v0.10's rex::ui::RegisterBind is gone):
// each bind is named by its setting (bind_pause_menu, which holds the key's
// name) and runs its action when its key goes down (not on a held key's
// repeats) or when asked by name (the harness's PressBind, the menu shortcut).
// band3::binds (binds.h) keeps one table for the app and feeds it the UI
// thread's key events. UI thread only.
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <rex/input_keys.h>

namespace band3::binds {

class BindTable {
 public:
  // adds or replaces the bind named `setting`
  void Set(std::string_view setting, rex::VirtualKey key, std::function<void()> action);
  // changes a bind's key (kNone: by name only)
  void SetKey(std::string_view setting, rex::VirtualKey key);
  void Remove(std::string_view setting);

  // runs the binds on `key`; true if any ran. Repeats run none.
  bool OnKeyDown(rex::VirtualKey key, bool repeat);
  // runs the bind named `setting`; false for none
  bool Press(std::string_view setting);

  // the settings of every bind, for following their keys
  std::vector<std::string> Settings() const;

  // whether a bind is on `key` (band3's listener marks such a key handled, so
  // the game's keyboard doesn't also take it)
  bool HasKey(rex::VirtualKey key) const;

  // the bind named `setting` takes the key its setting now names: `name` is
  // the setting's text, parsed with `parse` only when it differs from the last
  // text this saw for the bind
  void FollowKeyName(std::string_view setting, std::string_view name,
                     const std::function<rex::VirtualKey(std::string_view)>& parse);

 private:
  struct Bind {
    std::string setting;
    rex::VirtualKey key;
    std::function<void()> action;
    std::string key_name;  // FollowKeyName's last text; empty before the first
    bool followed = false;
  };
  std::vector<Bind> binds_;
};

}  // namespace band3::binds
