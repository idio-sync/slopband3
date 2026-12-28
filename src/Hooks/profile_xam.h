#pragma once
#include <cstdint>
#include <filesystem>

struct PPCContext;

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
// Whether `pad`'s player was in the band (participating: joined in their
// overshell) when the game last asked for the sign-in screen. The picker
// offers to move a profile from a controller whose player wasn't.
bool PlayingAtSignin(int pad);
// {band3_note_playing pad}: the asking's script marks each pad playing
void NotePlayingHandler(PPCContext& ctx, uint8_t* base);
// The picker closed: the system UI is gone (XN_SYS_UI off). A sign-in it made
// told the game already.
void SigninClosed();

}  // namespace band3::profile_xam
