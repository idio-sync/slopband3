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
#include "src/sdk_compat/folders.h"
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
  // a watch by the old name, for PipeWire's threads (pw_audio.cpp), sees a
  // change made by either
  static bool seen;
  seen = true;
  rex::cvar::RegisterChangeCallback("audio_mute", [](std::string_view, std::string_view) {
    seen = rex::cvar::Query<bool>("audio_mute");
  });
  CHECK(rex::cvar::SetFlagByName("audio_mute", "false"));
  CHECK(seen == false);
  CHECK(static_cast<bool>(
      rex::GetSettingsRegistry().SetText(rex::SettingLayer::kRuntime, "apu.mute", "true")));
  CHECK(seen == true);
  rex::cvar::UnregisterChangeCallbacks("audio_mute");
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

// a player's band3.toml from the v0.10 builds has the folders under their old
// names, which v0.16 retired: its values reach the settings they became
TEST_CASE("OldFolderNamesInConfigFile") {
  Fresh fresh;
  auto& registry = rex::GetSettingsRegistry();
  (void)REX_PATHS();
  REQUIRE(static_cast<bool>(band3::sdk_compat::RegisterSettings(registry)));
  // a value set by an earlier test outranks the file's
  (void)(*registry.Find("app.cache_root"))->Reset();
  REQUIRE(static_cast<bool>(registry.SetText(rex::SettingLayer::kFile, "cache_root", "D:/old_cache")));
  CHECK(FullText("app.cache_root") == "D:/old_cache");
}

// The user data folder's default is written {app.root}/user. The launcher takes
// the folder it stands for: compared as written with the default folder it
// looked changed, and a save put {app.root}/user into band3.toml.
TEST_CASE("FolderReferencesResolved") {
  Fresh fresh;
  (void)(*rex::GetSettingsRegistry().Find("app.user_root"))->Reset();
  (void)(*rex::GetSettingsRegistry().Find("app.cache_root"))->Reset();
  CHECK(rex::cvar::GetFlagByName("user_data_root") == "{app.root}/user");
  CHECK(rex::cvar::GetFlagResolved("user_data_root") ==
        rex::string::PathToUTF8(REX_PATHS().user_root.Get()));
  CHECK(rex::cvar::GetFlagResolved("cache_root") ==
        rex::string::PathToUTF8(REX_PATHS().cache_root.Get()));
  // a path that names nothing stays as written, and so does what isn't a path
  CHECK(rex::cvar::SetFlagByName("user_data_root", "saves"));
  CHECK(rex::cvar::GetFlagResolved("user_data_root") == "saves");
  CHECK(rex::cvar::GetFlagResolved("t_str") == "d");
}

// band3.toml's folders at startup: a relative one is beside band3_config.ini or
// band3, and one that names another setting is the SDK's to work out. Taken for
// a relative one, {app.root}/user became C:/band3/C:/band3/user, and the saves
// weren't found.
TEST_CASE("SavedFoldersAtStartup") {
  Fresh fresh;
  auto& registry = rex::GetSettingsRegistry();
  (void)REX_PATHS();
  rex::SettingBase& user = **registry.Find("app.user_root");
  const std::filesystem::path anchor = std::filesystem::temp_directory_path() / "band3_anchor";
  (void)user.Reset();
  const std::filesystem::path by_default = REX_PATHS().user_root.Get();
  REQUIRE(by_default.is_absolute());

  REQUIRE(static_cast<bool>(user.SetText(rex::SettingLayer::kFile, "{app.root}/user")));
  band3::sdk::ResolveFolder("app.user_root", rex::SettingLayer::kFile, anchor);
  CHECK(REX_PATHS().user_root.Get() == by_default);

  (void)user.Reset();
  REQUIRE(static_cast<bool>(user.SetText(rex::SettingLayer::kFile, "saves")));
  band3::sdk::ResolveFolder("app.user_root", rex::SettingLayer::kFile, anchor);
  CHECK(REX_PATHS().user_root.Get() == anchor / "saves");
  (void)user.Reset();
}

// a name the SDK retired with nothing in its place: v0.16's registry takes the
// value, drops it and calls that success
TEST_CASE("RetiredNameWriteFails") {
  Fresh fresh;
  CHECK_FALSE(rex::cvar::SetFlagByName("log_noisy", "true"));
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

namespace {

// an SDK module's settings, as the test process doesn't have them: registered
// once, for the life of the process
struct SdkPageSettings {
  rex::SettingOwner owner{"tsdk"};
  rex::Setting<bool> flag{&owner, "flag", false, "A flag of the SDK's"};
  rex::Setting<std::string> pause_key{&owner, "pause_key", "F4", "A key of the SDK's", rex::kKeyChord};
  rex::SettingOwner hid{"hid"};
  rex::Setting<std::string> keybind_a{&hid, "keybind_a", "Semicolon,Space", "The pad's A", rex::kKeyChord};

  static SdkPageSettings& Get() {
    static SdkPageSettings* const s = [] {
      auto* made = new SdkPageSettings;
      REQUIRE(static_cast<bool>(rex::GetSettingsRegistry().Register(made->owner)));
      if (!rex::GetSettingsRegistry().Find("hid.keybind_a")) {
        REQUIRE(static_cast<bool>(rex::GetSettingsRegistry().Register(made->hid)));
      }
      return made;
    }();
    return *s;
  }

  // registered, the flag at its default (an earlier test's runtime value would
  // outrank the config file's)
  static SdkPageSettings& Fresh() {
    SdkPageSettings& s = Get();
    REQUIRE(static_cast<bool>(rex::GetSettingsRegistry().Reset("tsdk.flag")));
    return s;
  }
};

const rex::cvar::FlagEntry* InSdkRegistry(const std::vector<rex::cvar::FlagEntry>& sdk, std::string_view name) {
  for (const auto& e : sdk) {
    if (e.name == name) return &e;
  }
  return nullptr;
}

}  // namespace

// Advanced > Every SDK setting lists the SDK's own settings (v0.10's registry
// had them all), not band3's, under the full name the SDK's config loader reads
TEST_CASE("SdkRegistryListsTheSdksSettings") {
  Fresh fresh;
  SdkPageSettings::Fresh();
  const std::vector<rex::cvar::FlagEntry> sdk = rex::cvar::SdkRegistry();
  const rex::cvar::FlagEntry* flag = InSdkRegistry(sdk, "tsdk.flag");
  REQUIRE(flag);
  CHECK(flag->type == rex::cvar::FlagType::Boolean);
  CHECK(flag->category == "tsdk");
  CHECK(flag->description == "A flag of the SDK's");
  CHECK(flag->default_value == "false");
  CHECK(flag->getter() == "false");
  CHECK(flag->setter("true"));
  CHECK(SdkPageSettings::Get().flag.Get() == true);
  CHECK(flag->setter("false"));
  CHECK_FALSE(InSdkRegistry(sdk, "t_flag"));
  CHECK_FALSE(InSdkRegistry(sdk, "band3.t_flag"));
}

// a setting band3 knows by its v0.10 name keeps it, as band3.toml has it
TEST_CASE("SdkRegistryKeepsBand3sOldNames") {
  Fresh fresh;
  static rex::SettingOwner* const apu = new rex::SettingOwner("apu");
  static rex::Setting<bool>* const mute = new rex::Setting<bool>(apu, "mute", false, "Mute audio");
  (void)mute;
  if (!rex::GetSettingsRegistry().Find("apu.mute")) {
    REQUIRE(static_cast<bool>(rex::GetSettingsRegistry().Register(*apu)));
  }
  const std::vector<rex::cvar::FlagEntry> sdk = rex::cvar::SdkRegistry();
  CHECK(InSdkRegistry(sdk, "audio_mute"));
  CHECK_FALSE(InSdkRegistry(sdk, "apu.mute"));
}

// key settings are key binds to the settings page: the pad's keys (hid's
// keybind_*) lists of chords, the rest one key each (generated_rows.h)
TEST_CASE("SdkRegistryCategorizesKeyBinds") {
  Fresh fresh;
  SdkPageSettings::Fresh();
  const std::vector<rex::cvar::FlagEntry> sdk = rex::cvar::SdkRegistry();
  const rex::cvar::FlagEntry* pad = InSdkRegistry(sdk, "hid.keybind_a");
  REQUIRE(pad);
  CHECK(pad->category == "Input/Keybinds/Controller");
  const rex::cvar::FlagEntry* key = InSdkRegistry(sdk, "tsdk.pause_key");
  REQUIRE(key);
  CHECK(key->category == "Input/Keybinds/System");
}

// the setting a name reaches, for telling a hand-made row's setting from the
// SDK page's
TEST_CASE("FullNameOfASetting") {
  Fresh fresh;
  SdkPageSettings::Fresh();
  CHECK(rex::cvar::FullName("t_flag") == "band3.t_flag");
  CHECK(rex::cvar::FullName("tsdk.flag") == "tsdk.flag");
  CHECK(rex::cvar::FullName("pause_key") == "tsdk.pause_key");
  CHECK(rex::cvar::FullName("no_such_setting_anywhere").empty());
}

// band3's settings save writes an SDK row's full name as a quoted key; the
// SDK's loader reads it back as that setting
TEST_CASE("QuotedFullNameLoads") {
  Fresh fresh;
  SdkPageSettings::Fresh();
  const auto path = std::filesystem::temp_directory_path() / "band3_cvar_full_name_test.toml";
  {
    std::ofstream out(path, std::ios::trunc);
    out << "\"tsdk.flag\" = true\n";
  }
  auto loaded = rex::GetSettingsRegistry().Load(path, rex::SettingLayer::kFile);
  std::filesystem::remove(path);
  REQUIRE(loaded);
  CHECK(SdkPageSettings::Get().flag.Get() == true);
  CHECK(rex::cvar::GetFlagSource("tsdk.flag") == Source::kConfig);
  REQUIRE(rex::GetSettingsRegistry().Reset("tsdk.flag"));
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
