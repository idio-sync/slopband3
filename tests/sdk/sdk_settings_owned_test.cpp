// Checks the SDK settings band3 sets for the player on rexglue v0.11: Graphics >
// Render scale is the emulated GPU's two draw scales
// (src/Render/v011/resolution_scale.h), and the SDK's own overlays are off, their
// hotkeys locked unbound (src/Launcher/sdk_overlays.h).

#include <doctest/doctest.h>

#include <ostream>
#include <string>

#include <rex/settings_registry.h>

#include "src/Launcher/sdk_overlays.h"
#include "src/Render/v011/resolution_scale.h"

namespace {

// the SDK's own settings, as the test process doesn't have them: registered
// once, for the life of the process, each test starting from their defaults
struct OwnedSettings {
  rex::SettingOwner gpu{"gpu"};
  rex::Setting<rex::i32> scale_x{&gpu, "resolution_scale_x", 1, "Horizontal draw scale", rex::Range{1, 8}};
  rex::Setting<rex::i32> scale_y{&gpu, "resolution_scale_y", 1, "Vertical draw scale", rex::Range{1, 8}};
  rex::SettingOwner binds{"ui.bind"};
  rex::Setting<std::string> settings{&binds, "settings", "F4", "Settings overlay", rex::kKeyChord};
  rex::Setting<std::string> debug{&binds, "debug", "F3", "Debug overlay", rex::kKeyChord};
  rex::Setting<std::string> console{&binds, "console", "Backtick", "Console", rex::kKeyChord};
  rex::Setting<std::string> achievements{&binds, "achievements", "F7", "Achievements", rex::kKeyChord};

  static OwnedSettings& Fresh() {
    static OwnedSettings* const s = [] {
      auto* made = new OwnedSettings;
      REQUIRE(static_cast<bool>(rex::GetSettingsRegistry().Register(made->gpu)));
      REQUIRE(static_cast<bool>(rex::GetSettingsRegistry().Register(made->binds)));
      return made;
    }();
    for (const char* name : {"gpu.resolution_scale_x", "gpu.resolution_scale_y"}) {
      REQUIRE(static_cast<bool>(rex::GetSettingsRegistry().Reset(name)));
    }
    return *s;
  }
};

}  // namespace

TEST_CASE("Render scale sets both of the emulated GPU's draw scales") {
  OwnedSettings& s = OwnedSettings::Fresh();
  band3::render::ApplyResolutionScale(rex::GetSettingsRegistry(), 3);
  CHECK(s.scale_x.Get() == 3);
  CHECK(s.scale_y.Get() == 3);
  CHECK(s.scale_x.GetLayer() == rex::SettingLayer::kTitle);
}

// band3 sets them at the title layer: the player's own value for one, from
// the SDK settings page (band3.toml), wins
TEST_CASE("a draw scale set for the SDK's own setting wins over Render scale") {
  OwnedSettings& s = OwnedSettings::Fresh();
  REQUIRE(static_cast<bool>(
      rex::GetSettingsRegistry().SetText(rex::SettingLayer::kFile, "gpu.resolution_scale_x", "4")));
  band3::render::ApplyResolutionScale(rex::GetSettingsRegistry(), 2);
  CHECK(s.scale_x.Get() == 4);
  CHECK(s.scale_y.Get() == 2);
}

TEST_CASE("the SDK's overlays have no hotkey, whatever band3.toml says") {
  OwnedSettings& s = OwnedSettings::Fresh();
  band3::launcher::TurnOffSdkOverlays(rex::GetSettingsRegistry());
  for (const rex::Setting<std::string>* bind : {&s.settings, &s.debug, &s.console, &s.achievements}) {
    CAPTURE(bind->GetName());
    CHECK(bind->Get().empty());
    CHECK(bind->GetLayer() == rex::SettingLayer::kLock);
  }
  (void)rex::GetSettingsRegistry().SetText(rex::SettingLayer::kFile, "ui.bind.settings", "F4");
  CHECK(s.settings.Get().empty());
}
