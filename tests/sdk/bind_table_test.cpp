// Checks band3's key binds on rexglue v0.11 (src/Launcher/bind_table.h): a
// bind's key runs its action, its name does too (the harness's PressBind),
// and a held key's repeats don't.

#include <doctest/doctest.h>

#include "src/Launcher/bind_table.h"

using band3::binds::BindTable;
using rex::VirtualKey;

TEST_CASE("BindKeysRunTheirActions") {
  BindTable table;
  int pause = 0, lab = 0;
  table.Set("bind_pause_menu", VirtualKey::kEscape, [&] { pause++; });
  table.Set("bind_instrument_lab", VirtualKey::kF6, [&] { lab++; });

  CHECK(table.OnKeyDown(VirtualKey::kEscape, false));
  CHECK(pause == 1);
  CHECK_FALSE(table.OnKeyDown(VirtualKey::kEscape, true));  // a repeat
  CHECK(pause == 1);
  CHECK_FALSE(table.OnKeyDown(VirtualKey::kF7, false));
  CHECK(table.Press("bind_instrument_lab"));
  CHECK(lab == 1);
  CHECK_FALSE(table.Press("bind_nothing"));
}

TEST_CASE("BindKeyChangesAndRemoval") {
  BindTable table;
  int lab = 0;
  table.Set("bind_instrument_lab", VirtualKey::kF6, [&] { lab++; });
  table.SetKey("bind_instrument_lab", VirtualKey::kF5);
  CHECK_FALSE(table.OnKeyDown(VirtualKey::kF6, false));
  CHECK(table.OnKeyDown(VirtualKey::kF5, false));
  CHECK(lab == 1);
  // a bind with no key still runs by name
  table.SetKey("bind_instrument_lab", VirtualKey::kNone);
  CHECK_FALSE(table.OnKeyDown(VirtualKey::kNone, false));
  CHECK(table.Press("bind_instrument_lab"));
  CHECK(lab == 2);
  table.Remove("bind_instrument_lab");
  CHECK_FALSE(table.Press("bind_instrument_lab"));
}

// band3's key listener marks a bound key handled, so the game's keyboard and
// the SDK's own binds don't also take it (v0.10's binds consumed their keys)
TEST_CASE("BindTableTellsItsKeys") {
  BindTable table;
  table.Set("bind_pause_menu", VirtualKey::kEscape, [] {});
  CHECK(table.HasKey(VirtualKey::kEscape));
  CHECK_FALSE(table.HasKey(VirtualKey::kF6));
  CHECK_FALSE(table.HasKey(VirtualKey::kNone));
  table.SetKey("bind_pause_menu", VirtualKey::kNone);
  CHECK_FALSE(table.HasKey(VirtualKey::kEscape));
}

// a bind rebound in the settings takes its new key at once (v0.10 read it each
// key): the key's name is parsed again only when the setting's text changes
TEST_CASE("BindKeyFollowsItsSetting") {
  BindTable table;
  int lab = 0, parses = 0;
  table.Set("bind_instrument_lab", VirtualKey::kF6, [&] { lab++; });
  const auto parse = [&](std::string_view name) {
    parses++;
    return name == "F5" ? VirtualKey::kF5 : VirtualKey::kF6;
  };
  table.FollowKeyName("bind_instrument_lab", "F6", parse);
  table.FollowKeyName("bind_instrument_lab", "F6", parse);
  CHECK(parses == 1);
  table.FollowKeyName("bind_instrument_lab", "F5", parse);
  CHECK(parses == 2);
  CHECK_FALSE(table.OnKeyDown(VirtualKey::kF6, false));
  CHECK(table.OnKeyDown(VirtualKey::kF5, false));
  CHECK(lab == 1);
  // a bind that isn't in the table: nothing
  table.FollowKeyName("bind_nothing", "F7", parse);
  CHECK(parses == 2);
}

// an action may remove binds (a dialog going) while the table runs it
TEST_CASE("BindActionRemovingBinds") {
  BindTable table;
  int runs = 0;
  table.Set("bind_a", VirtualKey::kF8, [&] {
    runs++;
    table.Remove("bind_a");
    table.Remove("bind_b");
  });
  table.Set("bind_b", VirtualKey::kF8, [&] { runs++; });
  CHECK(table.OnKeyDown(VirtualKey::kF8, false));
  CHECK(runs == 1);
}
