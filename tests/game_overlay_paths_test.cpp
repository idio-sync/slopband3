// Checks how band3 routes a game:\ path on rexglue v0.11
// (src/Content/game_overlay_paths.h): which paths are game:\'s, and whether an
// open goes to the game data, the writes folder, or both.

#include <doctest/doctest.h>

#include <optional>
#include <string>

#include "src/Content/game_overlay_paths.h"

using namespace band3::content;

namespace {

constexpr const char* kDevice = "\\Device\\Harddisk0\\Partition1";

std::optional<std::string> Rel(const std::string& path) { return GameRelativePath(path, kDevice); }

}  // namespace

TEST_CASE("game:\\ paths below game:\\, as the writes folder names them") {
    CHECK(Rel("game:\\dx_settings.dta") == "dx_settings.dta");
    CHECK(Rel("GAME:.\\themes\\a.dta") == "themes\\a.dta");
    CHECK(Rel("d:/songs//x") == "songs\\x");
    CHECK(Rel("game:") == "");
    CHECK(Rel("game:\\") == "");
    CHECK(Rel("game:dx_values.dta") == "dx_values.dta");
    CHECK(Rel("\\Device\\Harddisk0\\Partition1\\x") == "x");
    CHECK(Rel("\\device\\harddisk0\\partition1") == "");
    CHECK_FALSE(Rel("cache:\\x").has_value());
    CHECK_FALSE(Rel("\\Device\\Harddisk0\\Partition10\\x").has_value());
    CHECK_FALSE(Rel("gamer:\\x").has_value());
    // a custom song's Latin-1 "é" (0xE9), as UTF-8
    CHECK(Rel("game:\\caf\xE9.dta") == "caf\xC3\xA9.dta");
}

TEST_CASE("an open goes where the file is, or to the writes folder when it changes") {
    const OpenIntent read{false, false, true, false};
    const OpenIntent write_keep{true, false, true, false};
    const OpenIntent overwrite{true, true, false, false};
    const OpenIntent create{true, true, true, false};
    const OpenIntent open_dir{false, false, true, true};
    const OpenIntent create_dir{false, true, true, true};

    // what the writes folder has wins
    CHECK(RouteOpen(read, Presence::kFile, Presence::kFile) == Route::kWrites);
    CHECK(RouteOpen(read, Presence::kFile, Presence::kNone) == Route::kWrites);
    CHECK(RouteOpen(open_dir, Presence::kDirectory, Presence::kNone) == Route::kWrites);
    // a directory both have lists both
    CHECK(RouteOpen(open_dir, Presence::kDirectory, Presence::kDirectory) == Route::kMerged);
    CHECK(RouteOpen(create_dir, Presence::kDirectory, Presence::kDirectory) == Route::kMerged);
    // the game data's, read
    CHECK(RouteOpen(read, Presence::kNone, Presence::kFile) == Route::kData);
    CHECK(RouteOpen(open_dir, Presence::kNone, Presence::kDirectory) == Route::kData);
    CHECK(RouteOpen(create_dir, Presence::kNone, Presence::kDirectory) == Route::kData);
    // the game data's, changed: copied up, or made anew
    CHECK(RouteOpen(write_keep, Presence::kNone, Presence::kFile) == Route::kCopyUpThenWrites);
    CHECK(RouteOpen(create, Presence::kNone, Presence::kFile) == Route::kCopyUpThenWrites);
    CHECK(RouteOpen(overwrite, Presence::kNone, Presence::kFile) == Route::kParentsThenWrites);
    // nowhere yet
    CHECK(RouteOpen(create, Presence::kNone, Presence::kNone) == Route::kParentsThenWrites);
    CHECK(RouteOpen(create_dir, Presence::kNone, Presence::kNone) == Route::kParentsThenWrites);
    CHECK(RouteOpen(read, Presence::kNone, Presence::kNone) == Route::kData);
    CHECK(RouteOpen(write_keep, Presence::kNone, Presence::kNone) == Route::kData);
}
