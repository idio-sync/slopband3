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

using band3::CustomCharacterName;

TEST_CASE("a custom character is named for its .milo_xbox") {
    CHECK(CustomCharacterName("prefab_mychar.milo_xbox") == "prefab_mychar");
    CHECK(CustomCharacterName("my-prefab_2.MILO_XBOX") == "my-prefab_2");
}

TEST_CASE("other files and names aren't custom characters") {
    CHECK(CustomCharacterName("prefab_mychar").empty());
    CHECK(CustomCharacterName("prefab_mychar.bmp_xbox").empty());
    CHECK(CustomCharacterName("mychar.milo_xbox").empty());
    CHECK(CustomCharacterName(".milo_xbox").empty());
    CHECK(CustomCharacterName("prefab my char.milo_xbox").empty());
    CHECK(CustomCharacterName(std::string(64, 'x') + "prefab_.milo_xbox").empty());
    CHECK(CustomCharacterName("prefab_" + std::string(56, 'x') + ".milo_xbox") ==
          "prefab_" + std::string(56, 'x'));
}
