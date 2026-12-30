#pragma once
// Title Update 5's default.xex, made from the disc's. An Xbox 360 downloads
// the update as a package whose default.xexp only has what changed, to go on
// the default.xex the disc has. band3 puts the two together once, as it adds
// the version (src/Content/version_install.h), and keeps the whole file.
//
// MakeTu5Xex (tu5_xex_sdk.cpp) needs the ReXGlue SDK, which decodes both
// files. The rest doesn't, so the unit tests check it.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "src/Content/game_source.h"

namespace band3::content {

// what a default.xexp says it's for
struct XexPatchInfo {
    uint32_t update = 0;  // 5 for Title Update 5
    std::array<uint8_t, 20> base_signature{};  // SHA-1 of the signature in the default.xex it goes on
};
// nullopt when it isn't a patch
std::optional<XexPatchInfo> ReadXexPatch(std::span<const uint8_t> xexp);
// whether the patch goes on this default.xex
bool PatchFits(const XexPatchInfo& patch, std::span<const uint8_t> xex);

// whether the copy has the original disc's default.xex, which Title Update 5's
// patch goes on. Reads its header only.
bool HasDiscXex(const GameSource& copy);

// A default.xex of these headers and this image, not encrypted. The headers
// say which runs of the image are zeros, and those are left out. "" or why not.
std::string WriteXex(std::vector<uint8_t> headers, std::span<const uint8_t> image, std::vector<uint8_t>& xex);

// The update's image has the game read its archive from update:, the drive a
// console mounts the package as. band3 keeps the archive beside default.xex,
// where the game's own is, so this has it read from d: instead. False when the
// path isn't where Title Update 5 has it.
bool ReadPatchFromGame(std::span<uint8_t> image);
// whether that made the image band3 knows: Title Update 5's, all of it
bool IsTu5Image(std::span<const uint8_t> image);

// `xex`: the disc's default.xex with Title Update 5's default.xexp on it. ""
// or why not, a sentence's end. Only while the app runs.
std::string MakeTu5Xex(std::span<const uint8_t> disc_xex, std::span<const uint8_t> xexp, std::vector<uint8_t>& xex);

}  // namespace band3::content
