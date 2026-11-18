#pragma once
// rexglue v0.10 SDK options on band3's command line, on rexglue 0.11.
//
// v0.11 refuses any option it doesn't know with a modal "unknown option" box,
// and it no longer knows most of v0.10's SDK options by their old names: some
// are retired, others live on under a scope (vsync is gpu.vsync) without an
// alias, and an emulated-GPU setting exists only while that driver is loaded.
// So a shortcut or script from v0.10 (the bench's --async_shader_compilation)
// stopped band3 at startup. band3 holds those options back from the SDK's
// parse (main.cpp, before App::Init) and applies them itself once the SDK's
// modules have registered their settings (Band3App::OnConfigure, just before
// the SDK applies the rest), logging the ones v0.11 has no setting for. Names
// that aren't v0.10's are left alone, so a typo is still refused. No SDK here.

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace band3::sdk_compat {

// an option as the SDK's CLIArgList parsed it: no dashes, `--name value` and
// `--name=value` both with their value
struct CommandLineOption {
    std::string name;
    std::optional<std::string> value;
};

// a v0.10 option band3 applies itself: its name without "no-", and the value
// ("true" for `--name`, "false" for `--no-name`)
struct HeldOption {
    std::string name;
    std::string value;
};

struct HeldCommandLine {
    // what the SDK parses: the positionals, then the other options as --name or
    // --name=value
    std::vector<std::string> args;
    std::vector<HeldOption> held;
};

// a setting name v0.10's SDK had that v0.11 doesn't accept on the command
// line (neither retired nor renamed ones have an alias there)
bool IsV010SdkOption(std::string_view name);

HeldCommandLine HoldV010Options(const std::vector<CommandLineOption>& options,
                                const std::vector<std::string>& positionals);

// sets each held option through `set` (at the command line's layer; false
// when no setting takes it), returning the lines to log
std::vector<std::string> ApplyHeldOptions(
    const std::vector<HeldOption>& held,
    const std::function<bool(std::string_view name, std::string_view value)>& set);

// main.cpp's held options, for Band3App::OnConfigure (Take empties it)
void SetHeldOptions(std::vector<HeldOption> held);
std::vector<HeldOption> TakeHeldOptions();

}  // namespace band3::sdk_compat
