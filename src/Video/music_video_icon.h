#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// The icon the Music Library shows on the row of each song with a music video
// (src/Hooks/music_video_marks.cpp): a white screen with a play triangle cut
// out of it, made here as the game's own texture file, so the game loads it as
// it would one of its own. It's written into game:\'s writes folder
// (game_writes.h) as band3 starts, before game:\ is mounted.

namespace band3::video {

// the path the game is given (its file is ui/band3/gen/music_video_icon.png_xbox)
inline constexpr std::string_view kMusicVideoIconPath = "ui/band3/music_video_icon.png";

// the icon as an Xbox 360 RndBitmap (album_art.h's DecodeXboxBitmap reads it):
// 64x64, DXT5
std::string MusicVideoIconBitmap();

// written into the writes folder at kMusicVideoIconPath's file, unless it's
// there as it is; false if it can't be
bool WriteMusicVideoIcon(const std::filesystem::path& writes_folder);

}
