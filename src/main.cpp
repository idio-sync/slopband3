// band3 - ReXGlue Recompiled Project

#include <span>
#include <string>
#include <vector>

#include "generated/band3_init.h"

#include "band3_app.h"
#include "sdk_compat/legacy_options.h"

// The command line without the rexglue v0.10 SDK options v0.11 refuses with a
// box at startup; those wait for Band3App::OnConfigure (legacy_options.h)
static rex::CLIArgList WithoutV010Options(const rex::CLIArgList& args) {
  std::vector<band3::sdk_compat::CommandLineOption> options;
  for (const rex::CLIOption& option : args.GetOptions()) options.push_back({option.name, option.value});
  const std::span<const std::string> positionals = args.GetPositionals();
  auto split = band3::sdk_compat::HoldV010Options(
      options, std::vector<std::string>(positionals.begin(), positionals.end()));
  if (split.held.empty()) return args;
  band3::sdk_compat::SetHeldOptions(std::move(split.held));
  return rex::CLIArgList::Parse(std::span<const std::string>(split.args));
}

// Init, then frames while band3's launcher is up (its Play takes it down, or
// its Quit asks to shut down), then the title
static int Band3Main(Band3App& app, const rex::CLIArgList& args) {
  if (app.Init(WithoutV010Options(args))) {
    while (app.LauncherOpen() && app.RunFrame()) {
    }
    if (!rex::app::IsShutdownRequested() && app.LaunchTitle()) {
      app.Run();
    }
  }
  const int code = app.Shutdown();
  band3::audio::StopOutput();
  return code;
}

REX_TITLE_APP_MAIN(Band3App, Band3Main)
