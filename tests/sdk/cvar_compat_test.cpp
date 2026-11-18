// Checks band3's settings compatibility layer (src/sdk_compat/cvar.h): the
// rexglue v0.10 cvar API kept over v0.11's rex::Setting and settings registry.
// Old flat names must keep working wherever a player can type one.

#include <doctest/doctest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include <rex/path_settings.h>
#include <rex/settings_registry.h>

#include "src/sdk_compat/cvar.h"
#include "src/sdk_compat/kernel.h"

REXCVAR_DEFINE_BOOL(t_flag, true, "Test", "A test flag");
REXCVAR_DEFINE_INT32(t_int, 1, "Test", "A test int").range(1, 8);
REXCVAR_DEFINE_STRING(t_str, "d", "Test", "A test string").allowed({"d", "a", "b", "x"});
REXCVAR_DEFINE_BOOL(t_restart, false, "Test", "Applies at the next start")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace {

using rex::cvar::Source;

// every test starts from defaults, with the owner registered unless it says not
struct Fresh {
  explicit Fresh(bool registered = true) {
    rex::cvar::testing::ResetAllForTesting();
    if (registered) REQUIRE(band3::sdk_compat::RegisterSettings(rex::GetSettingsRegistry()));
  }
};

std::string FullText(std::string_view name) {
  auto found = rex::GetSettingsRegistry().Find(name);
  REQUIRE(found);
  return (*found)->GetText();
}

}  // namespace

// first in the file: doctest runs a file's cases in order
TEST_CASE("ReadBeforeRegister") {
  Fresh fresh(false);
  CHECK(REXCVAR_GET(t_str) == "d");
  CHECK(REXCVAR_GET(t_flag) == true);
}

TEST_CASE("DefineAndGet") {
  Fresh fresh;
  CHECK(REXCVAR_GET(t_flag) == true);
  CHECK(rex::cvar::GetFlagByName("t_flag") == "true");
  CHECK(rex::cvar::GetFlagSource("t_flag") == Source::kDefault);
}

TEST_CASE("SetByOldName") {
  Fresh fresh;
  CHECK(rex::cvar::SetFlagByName("t_flag", "false"));
  CHECK(REXCVAR_GET(t_flag) == false);
  CHECK(rex::cvar::GetFlagSource("t_flag") == Source::kRuntime);
  CHECK(FullText("band3.t_flag") == "false");
}

TEST_CASE("CommandLineSource") {
  Fresh fresh;
  CHECK(rex::cvar::SetFlagFromCommandLine("t_int", "7"));
  CHECK(REXCVAR_GET(t_int) == 7);
  CHECK(rex::cvar::GetFlagSource("t_int") == Source::kCommandLine);
  CHECK(rex::cvar::SetFlagByName("t_int", "8"));
  CHECK(REXCVAR_GET(t_int) == 8);
}

TEST_CASE("ConfigFileOldNames") {
  Fresh fresh;
  const auto path = std::filesystem::temp_directory_path() / "band3_cvar_compat_test.toml";
  {
    std::ofstream out(path, std::ios::trunc);
    out << "t_flag = false\nt_str = \"x\"\n";
  }
  auto loaded = rex::GetSettingsRegistry().Load(path, rex::SettingLayer::kFile);
  std::filesystem::remove(path);
  REQUIRE(loaded);
  CHECK(REXCVAR_GET(t_flag) == false);
  CHECK(REXCVAR_GET(t_str) == "x");
  CHECK(rex::cvar::GetFlagSource("t_str") == Source::kConfig);
}

TEST_CASE("RangeAndAllowed") {
  Fresh fresh;
  CHECK_FALSE(rex::cvar::SetFlagByName("t_int", "9"));
  CHECK(REXCVAR_GET(t_int) == 1);
  CHECK_FALSE(rex::cvar::SetFlagByName("t_str", "c"));
  CHECK(REXCVAR_GET(t_str) == "d");
  CHECK(rex::cvar::SetFlagByName("t_str", "a"));
  CHECK(REXCVAR_GET(t_str) == "a");
}

TEST_CASE("ChangeCallbacks") {
  Fresh fresh;
  int calls = 0;
  std::string last;
  rex::cvar::RegisterChangeCallback("t_flag", [&](std::string_view, std::string_view value) {
    ++calls;
    last = std::string(value);
  });
  CHECK(rex::cvar::SetFlagByName("t_flag", "false"));
  CHECK(calls == 1);
  CHECK(last == "false");
  rex::cvar::UnregisterChangeCallbacks("t_flag");
  CHECK(rex::cvar::SetFlagByName("t_flag", "true"));
  CHECK(calls == 1);
}

// an SDK setting v0.11 renamed (audio_mute is apu.mute) found by its old name
TEST_CASE("RenamedSdkSetting") {
  Fresh fresh;
  // as an SDK module's owner: registered once, for the life of the process
  static rex::SettingOwner* const apu = new rex::SettingOwner("apu");
  static rex::Setting<bool>* const mute = new rex::Setting<bool>(apu, "mute", false, "Mute audio");
  static const bool registered = static_cast<bool>(rex::GetSettingsRegistry().Register(*apu));
  REQUIRE(registered);
  CHECK(rex::cvar::GetFlagByName("audio_mute") == "false");
  CHECK(rex::cvar::SetFlagByName("audio_mute", "true"));
  CHECK(mute->Get() == true);
  CHECK(rex::cvar::Query<bool>("audio_mute") == true);
}

// the folder settings keep their v0.10 names in band3's launcher and settings
TEST_CASE("RenamedFolderSettings") {
  Fresh fresh;
  // the SDK's own, where the test process has them; made here where it doesn't
  auto& registry = rex::GetSettingsRegistry();
  if (!registry.Find("title.game_root")) {
    static rex::SettingOwner* const title = new rex::SettingOwner("title");
    static rex::Setting<std::string>* const game_root =
        new rex::Setting<std::string>(title, "game_root", "", "Game folder");
    (void)game_root;
    REQUIRE(static_cast<bool>(registry.Register(*title)));
  }
  // app.user_root and app.cache_root, registered on first use
  (void)REX_PATHS();
  REQUIRE(static_cast<bool>(registry.Find("app.user_root")));
  CHECK(rex::cvar::SetFlagByName("game_data_root", "D:/rb3"));
  CHECK(rex::cvar::GetFlagByName("title.game_root") == "D:/rb3");
  CHECK(rex::cvar::GetFlagByName("game_data_root") == "D:/rb3");
  CHECK(rex::cvar::SetFlagByName("user_data_root", "D:/user"));
  CHECK(rex::cvar::GetFlagByName("app.user_root") == "D:/user");
  CHECK(rex::cvar::SetFlagByName("cache_root", "D:/cache"));
  CHECK(rex::cvar::GetFlagByName("app.cache_root") == "D:/cache");
}

// a value band3 itself set before the config applied (OnConfigure's defaults) is
// still a default to band3_config.ini and the Steam Deck preset
TEST_CASE("TitleLayerIsDefaultSource") {
  Fresh fresh;
  REQUIRE(rex::GetSettingsRegistry().SetText(rex::SettingLayer::kTitle, "band3.t_flag", "false"));
  CHECK(REXCVAR_GET(t_flag) == false);
  CHECK(rex::cvar::GetFlagSource("t_flag") == Source::kDefault);
}

// a value from the config file that band3's range refuses goes back to its default
TEST_CASE("ConstraintsEnforcedAfterLoad") {
  Fresh fresh;
  const auto path = std::filesystem::temp_directory_path() / "band3_cvar_constraints_test.toml";
  {
    std::ofstream out(path, std::ios::trunc);
    out << "t_int = 9\nt_str = \"c\"\n";
  }
  auto loaded = rex::GetSettingsRegistry().Load(path, rex::SettingLayer::kFile);
  std::filesystem::remove(path);
  REQUIRE(loaded);
  rex::cvar::EnforceConstraints();
  CHECK(REXCVAR_GET(t_int) == 1);
  CHECK(REXCVAR_GET(t_str) == "d");
}

// a name no setting has is refused, not parked
TEST_CASE("UnknownNameWriteFails") {
  Fresh fresh;
  CHECK_FALSE(rex::cvar::SetFlagByName("no_such_setting_anywhere", "1"));
}

// a mid-function hook's register reference leads back to the running context
TEST_CASE("ContextOfRegister") {
  PPCContext ctx{};
  ctx.r1.u64 = 0x7000F000;
  PPCContext& found = band3::sdk::ContextOf(ctx.r13);
  CHECK(&found == &ctx);
  CHECK(found.r1.u32 == 0x7000F000u);
}

TEST_CASE("PendingRestart") {
  Fresh fresh;
  rex::cvar::FinalizeInit();
  CHECK(rex::cvar::SetFlagByName("t_restart", "true"));
  const auto pending = rex::cvar::GetPendingRestartFlags();
  CHECK(std::find(pending.begin(), pending.end(), "t_restart") != pending.end());
  rex::cvar::ClearPendingRestartFlags();
  CHECK(rex::cvar::GetPendingRestartFlags().empty());
}
