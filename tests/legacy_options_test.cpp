// Checks band3's handling of v0.10 SDK command-line options on rexglue 0.11
// (src/sdk_compat/legacy_options.h): held back from the SDK's parse, which
// refuses names it doesn't know with a box, then applied by band3 once the
// SDK's settings exist, or logged as retired.

#include <doctest/doctest.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "src/sdk_compat/legacy_options.h"

using namespace band3::sdk_compat;

namespace {

CommandLineOption Opt(std::string name, std::optional<std::string> value = std::nullopt) {
    return {std::move(name), std::move(value)};
}

}  // namespace

TEST_CASE("v0.10 SDK options are held back, everything else passes through") {
    const HeldCommandLine split = HoldV010Options(
        {Opt("async_shader_compilation", "false"), Opt("renderer", "native"), Opt("no-vsync"),
         Opt("vulkan_device", "1"), Opt("launcher"), Opt("gpu.vsync", "true")},
        {"game.xex"});
    // positionals first, so a valueless option before them doesn't take one as its value
    CHECK(split.args == std::vector<std::string>{"game.xex", "--renderer=native", "--launcher",
                                                 "--gpu.vsync=true"});
    REQUIRE(split.held.size() == 3);
    CHECK(split.held[0].name == "async_shader_compilation");
    CHECK(split.held[0].value == "false");
    // --no-name is the bool false, --name alone the bool true
    CHECK(split.held[1].name == "vsync");
    CHECK(split.held[1].value == "false");
    CHECK(split.held[2].name == "vulkan_device");
    CHECK(split.held[2].value == "1");
}

TEST_CASE("an unknown name that isn't v0.10's is left for the SDK to refuse") {
    const HeldCommandLine split = HoldV010Options({Opt("asynk_shader_compilation", "false")}, {});
    CHECK(split.held.empty());
    CHECK(split.args == std::vector<std::string>{"--asynk_shader_compilation=false"});
}

TEST_CASE("held options are applied where v0.11 has the setting, and logged as retired where not") {
    std::map<std::string, std::string> set;
    const auto setter = [&](std::string_view name, std::string_view value) {
        if (name == "vulkan_device") return false;  // no such setting on v0.11
        set[std::string(name)] = std::string(value);
        return true;
    };
    const std::vector<std::string> lines =
        ApplyHeldOptions({{"vsync", "false"}, {"vulkan_device", "1"}}, setter);
    CHECK(set == std::map<std::string, std::string>{{"vsync", "false"}});
    REQUIRE(lines.size() == 2);
    CHECK(lines[0] == "command line: --vsync (a rexglue 0.10 option) set to false");
    CHECK(lines[1] ==
          "command line: --vulkan_device (a rexglue 0.10 option) isn't a setting in this run (retired in "
          "0.11, or its graphics driver isn't the one running); ignored");
}

TEST_CASE("the v0.10 option list knows retired and renamed SDK options, not band3's own") {
    CHECK(IsV010SdkOption("async_shader_compilation"));
    CHECK(IsV010SdkOption("vulkan_device"));
    CHECK(IsV010SdkOption("vsync"));
    CHECK_FALSE(IsV010SdkOption("renderer"));
    CHECK_FALSE(IsV010SdkOption("gpu.vsync"));
    CHECK_FALSE(IsV010SdkOption(""));
}
