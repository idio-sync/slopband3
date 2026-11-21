// Checks src/Render/texture_cache.h, the native renderer's decoded loaded
// textures by guest address: a texture is found again only under the key it
// was decoded with; and a texture DxTex::SyncBitmap makes where a freed one
// was is never answered with the freed one's pixels, even when its key
// matches (portraits share their fetch constant and, with a transparent top
// edge, their first bytes: the Characters list showed earlier portraits).

#include <doctest/doctest.h>
#include <cstdint>
#include <string>
#include "src/Render/texture_cache.h"

using namespace band3::render;

namespace {

using Cache = TexCache<std::string>;
using Caches = TexCaches<std::string>;

constexpr uint32_t kD3d = 0x256C8C20u;
constexpr uint32_t kBase = 0xFC6F2000u;
constexpr uint64_t kKey = 0x1234u;

}  // namespace

TEST_CASE("a cached texture is found at its address under its key only") {
    Cache c;
    CHECK(c.Find(kD3d, kKey) == nullptr);
    c.Store(kD3d, kKey, "axel");
    REQUIRE(c.Find(kD3d, kKey) != nullptr);
    CHECK(*c.Find(kD3d, kKey) == "axel");
    CHECK(c.Find(kD3d, kKey + 1) == nullptr);
    CHECK(c.Find(kD3d + 4, kKey) == nullptr);
    CHECK(c.size() == 1);
}

TEST_CASE("storing again at an address replaces what was there") {
    Cache c;
    c.Store(kD3d, kKey, "axel");
    c.Store(kD3d, kKey + 1, "casey");
    CHECK(c.Find(kD3d, kKey) == nullptr);
    REQUIRE(c.Find(kD3d, kKey + 1) != nullptr);
    CHECK(*c.Find(kD3d, kKey + 1) == "casey");
    CHECK(c.size() == 1);
}

TEST_CASE("forgetting an address drops only its entry") {
    Cache c;
    c.Store(kD3d, kKey, "axel");
    c.Store(kD3d + 0x40, kKey, "casey");
    c.Forget(kD3d);
    CHECK(c.Find(kD3d, kKey) == nullptr);
    CHECK(c.Find(kD3d + 0x40, kKey) != nullptr);
    c.Forget(0x1000u);  // nothing there
    CHECK(c.size() == 1);
    c.clear();
    CHECK(c.size() == 0);
}

TEST_CASE("a texture made at a freed one's addresses isn't answered with its pixels") {
    // the portrait texture remade per highlight: the same D3D texture and
    // base addresses, and the same key, as the earlier character's
    Caches c;
    c.by_texture.Store(kD3d, kKey, "axel");
    c.by_base.Store(kBase, kKey, "axel's map");
    c.Made(kD3d, kBase);
    CHECK(c.by_texture.Find(kD3d, kKey) == nullptr);
    CHECK(c.by_base.Find(kBase, kKey) == nullptr);
    // decoded again, the new one is kept
    c.by_texture.Store(kD3d, kKey, "casey");
    REQUIRE(c.by_texture.Find(kD3d, kKey) != nullptr);
    CHECK(*c.by_texture.Find(kD3d, kKey) == "casey");
}

TEST_CASE("making a texture leaves other textures' entries alone") {
    Caches c;
    c.by_texture.Store(kD3d, kKey, "axel");
    c.by_texture.Store(kD3d + 0x190, kKey, "casey");
    c.by_base.Store(kBase, kKey, "axel's map");
    c.by_base.Store(kBase + 0x29000, kKey, "casey's map");
    c.Made(kD3d + 0x190, kBase + 0x29000);
    CHECK(c.by_texture.Find(kD3d, kKey) != nullptr);
    CHECK(c.by_base.Find(kBase, kKey) != nullptr);
    CHECK(c.by_texture.Find(kD3d + 0x190, kKey) == nullptr);
    CHECK(c.by_base.Find(kBase + 0x29000, kKey) == nullptr);
}

TEST_CASE("a texture made without a D3D texture or base forgets nothing") {
    Caches c;
    c.by_texture.Store(0, kKey, "zero");
    c.by_base.Store(0, kKey, "zero");
    c.Made(0, 0);
    CHECK(c.by_texture.size() == 1);
    CHECK(c.by_base.size() == 1);
}
