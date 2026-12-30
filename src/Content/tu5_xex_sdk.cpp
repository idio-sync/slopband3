#include <algorithm>

#include <rex/filesystem/file_system_factory.h>
#include <rex/module.h>

#include "tu5_xex.h"

namespace band3::content {

std::string MakeTu5Xex(std::span<const uint8_t> disc_xex, std::span<const uint8_t> xexp, std::vector<uint8_t>& xex) {
    auto* files = REX_FILES();
    if (!files) return "band3 can't read executables yet";
    const auto disc = files->ParseXEX(disc_xex);
    if (!disc) return disc.error().message;
    const auto patch = files->ParseXEX(xexp);
    if (!patch) return patch.error().message;

    // Decode first: it finds the key the patch is checked against
    std::vector<uint8_t> image((*disc)->GetImageSize());
    if (const auto decoded = (*disc)->Decode(disc_xex, image); !decoded) return decoded.error().message;
    const auto patched = (*disc)->ApplyHeaderDelta(**patch);
    if (!patched) return patched.error().message;
    const size_t size = (*patched)->GetImageSize();
    image.resize(std::max(image.size(), size));
    if (const auto applied = (*patched)->ApplyImageDelta(**patch, image); !applied) return applied.error().message;
    image.resize(size);

    if (!ReadPatchFromGame(image) || !IsTu5Image(image)) return "it didn't come out as Title Update 5's";
    const auto headers = (*patched)->GetHeaderBytes();
    return WriteXex({headers.begin(), headers.end()}, image, xex);
}

}  // namespace band3::content
