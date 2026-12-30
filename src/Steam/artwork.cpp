#include "artwork.h"
#include <system_error>

namespace band3::steam {

namespace fs = std::filesystem;

std::span<const ArtPiece> ArtSet() {
    static const ArtPiece set[] = {
        // the smallest first, so a site that can't be reached is found out soon
        {kIconPiece, "_icon",
         {.name = "icon.ico",
          .url = "https://cdn2.steamgriddb.com/icon/256e4ba50694f4872a80555032c947b4.ico",
          .sha256 = "5b1be4138e9a96e52cfe15c183e32ba5d5cabe7501928888abf7cf9cf405bbcc",
          .size = 34494}},  // by saturday99
        {"cover", "p",
         {.name = "cover.png",
          .url = "https://cdn2.steamgriddb.com/grid/86295b14143e2c01dceb07f0f52310da.png",
          .sha256 = "1742ad61d390857d0cffe90bc39af08db5f1db1be1f8d3bcf26ce3005755c78a",
          .size = 624177}},  // by crystalpepsi
        {"banner", "",
         {.name = "banner.png",
          .url = "https://cdn2.steamgriddb.com/grid/4ff3be4b8cffc65972e0ab0bf223528d.png",
          .sha256 = "e889a6d678e1be8fb21b0f76343b7d3d5f567b795d71b2a976343bf5b96def01",
          .size = 636188}},  // by Jeremy
        {"logo", "_logo",
         {.name = "logo.png",
          .url = "https://cdn2.steamgriddb.com/logo/d0fe5b7ae7c8eebd7c083b41373197ed.png",
          .sha256 = "b1b69ee0c80390f205448624603d750d6ec7da76823fdd107bb718a31ea21b54",
          .size = 465444}},  // by crystalpepsi
        {"hero", "_hero",
         {.name = "hero.png",
          .url = "https://cdn2.steamgriddb.com/hero/c5221983dc6ab3c2553c9b3d75962cda.png",
          .sha256 = "454ffdb1d146e519de292663bb84eee92b2563d2a9a14caf42278888fd2bcf02",
          .size = 4075208}},  // by Jeremy
    };
    return set;
}

namespace {

std::string Stem(uint32_t appid, const ArtPiece& piece) { return std::to_string(appid) + std::string(piece.suffix); }

}

fs::path ArtFile(const fs::path& grid, uint32_t appid, const ArtPiece& piece) {
    return grid / (Stem(appid, piece) + fs::path(piece.asset.name).extension().string());
}

fs::path ArtThere(const fs::path& grid, uint32_t appid, const ArtPiece& piece) {
    std::error_code ec;
    const fs::path ours = ArtFile(grid, appid, piece);
    if (fs::exists(ours, ec)) return ours;
    for (const char* kind : {".png", ".jpg", ".jpeg", ".webp", ".ico", ".tga"}) {
        fs::path file = grid / (Stem(appid, piece) + kind);
        if (fs::exists(file, ec)) return file;
    }
    return {};
}

std::vector<const ArtPiece*> MissingArt(const fs::path& grid, uint32_t appid) {
    std::vector<const ArtPiece*> out;
    for (const ArtPiece& piece : ArtSet()) {
        if (ArtThere(grid, appid, piece).empty()) out.push_back(&piece);
    }
    return out;
}

std::vector<fs::path> PutArt(const fs::path& from, const fs::path& grid, uint32_t appid) {
    std::vector<fs::path> made;
    std::error_code ec;
    fs::create_directories(grid, ec);
    for (const ArtPiece* piece : MissingArt(grid, appid)) {
        const fs::path source = from / piece->asset.name;
        if (!fs::exists(source, ec)) continue;
        const fs::path file = ArtFile(grid, appid, *piece);
        if (fs::copy_file(source, file, ec)) {
            made.push_back(file);
        } else {
            // not half of one
            fs::remove(file, ec);
        }
    }
    return made;
}

}
