// Checks that the key binds' names band3 writes (src/Launcher/key_names.h, a
// table copied from rexglue v0.10.1's rexruntime.dll) are read back the same by
// v0.11's own parsers (rex/input_keys.h), which band3's binds
// (src/Launcher/binds.cpp) and the SDK's mnk driver use on the port.

#include <doctest/doctest.h>

#include <ostream>
#include <string>

#include <imgui.h>

#include <rex/input_keys.h>

#include "src/Launcher/key_names.h"

using band3::launcher::FormatKeyChord;
using band3::launcher::KeyChord;
using band3::launcher::SdkKeyCode;
using band3::launcher::SdkKeyName;

TEST_CASE("every key name band3 writes names the same key to v0.11") {
  int named = 0;
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
    const std::string_view name = SdkKeyName(ImGuiKey(k));
    if (name.empty()) continue;
    ++named;
    const std::string shown(name);
    CAPTURE(shown);
    CHECK(uint16_t(rex::ParseVirtualKey(name)) == SdkKeyCode(name));
  }
  CHECK(named > 90);
}

TEST_CASE("v0.11 names a key as band3 does, so a bind's row shows what it reads") {
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
    const std::string_view name = SdkKeyName(ImGuiKey(k));
    if (name.empty()) continue;
    const std::string shown(name);
    CAPTURE(shown);
    CHECK(rex::VirtualKeyToString(rex::VirtualKey(SdkKeyCode(name))) == name);
  }
}

TEST_CASE("a chord band3 writes is the same chord to v0.11") {
  for (const KeyChord chord : {KeyChord{band3::launcher::kModShift, "Down"},
                               KeyChord{band3::launcher::kModCtrl | band3::launcher::kModAlt, "F1"},
                               KeyChord{0, "Semicolon"}}) {
    const std::string text = FormatKeyChord(chord);
    CAPTURE(text);
    const auto parsed = rex::ParseKeyChord(text);
    REQUIRE(parsed);
    CHECK(uint16_t(parsed->key) == SdkKeyCode(chord.key));
    CHECK(uint8_t(parsed->modifiers) == chord.mods);
  }
}
