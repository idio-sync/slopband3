#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// Songs charted by Autochart (github.com/dvar0/autochart), which show a robot
// as their source icon in the Music Library (src/Hooks/origin_icons.cpp) and
// have a source of their own, kOrigin, in place of the one they'd come with:
//
// - its song folders and .sng files are converted like any Clone Hero song; the
//   converter gives them the origin (tools/content_import/clonehero/dta.py's
//   is_autochart, which must agree with CreditsAutochart);
// - its Rock Band 3 packages say ugc_plus, as customs do, and credit Autochart
//   in their songs.dta's (author ...).

namespace band3::content::autochart {

// the game_origin such songs have
inline constexpr std::string_view kOrigin = "autochart";
inline constexpr std::string_view kName = "Autochart";
// the game_origin its own Rock Band 3 packages have
inline constexpr std::string_view kPackageOrigin = "ugc_plus";

// whether a charter credit names Autochart: "Autochart", "Autochart
// (AI-generated)" (older exports), or either among others, separated by ; as
// it writes them for a chart it added parts to. Without minding case.
bool CreditsAutochart(std::string_view charter);

// The robot's face. The path the game is given (its file is
// ui/band3/gen/autochart_icon.png_xbox)
inline constexpr std::string_view kIconPath = "ui/band3/autochart_icon.png";

// the icon as an Xbox 360 RndBitmap (album_art.h's DecodeXboxBitmap reads it):
// 64x64, DXT5
std::string IconBitmap();

// written into the writes folder at kIconPath's file, unless it's there as it
// is; false if it can't be
bool WriteIcon(const std::filesystem::path& writes_folder);

}
