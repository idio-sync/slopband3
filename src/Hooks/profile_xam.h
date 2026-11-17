#pragma once
#include <filesystem>

// The game's sign-in calls answered from band3's profiles (src/Content/
// profiles.h): which profile each controller has, its XUID and its name.

namespace band3::profile_xam {

// the SDK's own exports these hand on to; false (logged) if one is missing
bool ResolveSdkExports();
// Opens the profiles for the game (OnPostSetup, after an imported save is
// applied and before online play starts, which takes pad 0's name): pad 0
// gets the profile used last, and changes tell the game.
void Start(const std::filesystem::path& user_data);

// The game asked for the sign-in screen (XamShowSigninUI) since last asked;
// the in-game overlay opens its picker.
bool TakeSigninRequest();
// The picker closed: the system UI is gone (XN_SYS_UI off). A sign-in it made
// told the game already.
void SigninClosed();

}  // namespace band3::profile_xam
