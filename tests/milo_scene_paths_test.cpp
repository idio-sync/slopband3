// Checks the names of the loose files RB3Enhanced's Milo scene mods read
// (src/Hooks/milo_scene_paths.h).

#include <doctest/doctest.h>
#include "src/Hooks/milo_scene_paths.h"

using band3::SceneObjectPath;

TEST_CASE("a scene object's file is in a folder named for the scene") {
    CHECK(SceneObjectPath("char/main/shared/gen/prefabs.milo_xbox", "x.tex") ==
          "char/main/shared/gen/prefabs/x.tex");
    CHECK(SceneObjectPath("ui/main/gen/main.MILO_XBOX", "bg.mesh") == "ui/main/gen/main/bg.mesh");
}

TEST_CASE("backslashes in the scene's path come out as slashes") {
    CHECK(SceneObjectPath("ui\\main\\gen\\main.milo_xbox", "bg.mesh") == "ui/main/gen/main/bg.mesh");
}

TEST_CASE("other files, devices and odd names aren't looked at") {
    CHECK(SceneObjectPath("ui/main/gen/main.milo_wii", "bg.mesh").empty());
    CHECK(SceneObjectPath("ui/main/gen/main.rnd_xbox", "bg.mesh").empty());
    CHECK(SceneObjectPath(".milo_xbox", "bg.mesh").empty());
    CHECK(SceneObjectPath("dlc0:/songs/x/gen/x.milo_xbox", "bg.mesh").empty());
    CHECK(SceneObjectPath("ui/main/gen/main.milo_xbox", "").empty());
    CHECK(SceneObjectPath("ui/main/gen/main.milo_xbox", "../x").empty());
    CHECK(SceneObjectPath("ui/main/gen/main.milo_xbox", "a\\b").empty());
}
