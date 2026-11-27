#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>

// The native renderer's decoded loaded textures (scene_capture.cpp's
// DecodeCached), by guest address: the D3D texture a draw samples, or the
// base address of a shader map's texels. Each is found again only under the
// key it was decoded with: the fetch constant's texel fields and a hash of
// its first bytes (of all of them for a movie plane), as hashing every
// texture whole costs milliseconds a frame.
//
// That key can't tell apart two textures made one after the other at the
// same addresses: RB3 frees a texture and makes the next where it was, with
// the same size and format, and pictures with a transparent top edge share
// their first bytes. Rock Band 3 Deluxe's Characters list remakes its
// portrait texture (DxTex::SyncBitmap) on each highlight, alternating
// between two D3D textures and two base addresses, and the native renderer
// drew a portrait from two steps before. So a texture made there forgets
// what was cached at its addresses (Made), whatever its key.

namespace band3::render {

template <class Tex>
class TexCache {
public:
    // the texture cached at `where` under `key`, or null
    const Tex* Find(uint32_t where, uint64_t key) const {
        auto it = entries_.find(where);
        return it != entries_.end() && it->second.key == key ? &it->second.tex : nullptr;
    }
    // `tex`, decoded under `key`, in place of whatever was at `where`
    void Store(uint32_t where, uint64_t key, Tex tex) {
        entries_[where] = Entry{key, std::move(tex)};
    }
    void Forget(uint32_t where) { entries_.erase(where); }
    size_t size() const { return entries_.size(); }
    void clear() { entries_.clear(); }

private:
    struct Entry {
        uint64_t key;
        Tex tex;
    };
    std::unordered_map<uint32_t, Entry> entries_;
};

template <class Tex>
struct TexCaches {
    TexCache<Tex> by_texture;  // a draw's diffuse texture, by D3D texture
    TexCache<Tex> by_base;     // shader maps and the noise map, by base address
    // DxTex::SyncBitmap made a D3D texture at `d3d` with its texels at
    // `base` (0: none): what was cached at either was a freed texture's
    void Made(uint32_t d3d, uint32_t base) {
        if (d3d) by_texture.Forget(d3d);
        if (base) by_base.Forget(base);
    }
};

}  // namespace band3::render
