#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// The open notes' kick flash (open_tap_notes.cpp's KickFlash): the drums' kick
// flash texture (kick_flash.tex) is orange, which no material colour turns
// purple, so open notes' copy of it draws this one: a white bar of light the
// shape of the kick flash's, its brightness in its alpha. It's made here as
// the game's own texture file, as music_video_icon.h's icon is, and written
// into game:\'s writes folder as band3 starts.

namespace band3::open_tap {

// the path the game is given (its file is ui/band3/gen/open_flash.png_xbox)
inline constexpr std::string_view kOpenFlashPath = "ui/band3/open_flash.png";

// the texture as an Xbox 360 RndBitmap: 64x64, DXT5
std::string OpenFlashBitmap();

// written into the writes folder at kOpenFlashPath's file, unless it's there as
// it is; false if it can't be
bool WriteOpenFlash(const std::filesystem::path& writes_folder);

}
