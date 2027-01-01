#pragma once
#include <cstdint>
#include "midi_keys.h"

// Whether a song is being played, for the input drivers that play differently
// in a song: a MIDI keyboard's lowest octave is the menu buttons outside one
// (midi_keys.h), and the mouse presses menu buttons only outside one
// (mouse_menus_driver.h). src/Hooks/song_pause.cpp works both out from the
// game and sets them here, so Input needn't include Hooks. Any thread.
//
// And which players are in the band, for presses band3 makes for a player (the
// pause menu's Start, the mouse's): one from a controller nobody has joined
// with asks the game to let its player join. src/Hooks/rb3e_events.cpp sets it.

namespace band3::input {

// a song on a gameplay screen (practice included), as of the game's last read
void SetSongOnScreen(bool on_screen);
// the song is paused, by its pause menu or the game's own
void SetSongPaused(bool paused);

// a song on a gameplay screen and not paused, where the buttons are frets;
// false before the game has said either
bool SongBeingPlayed();

// the players on this machine in the band, bit n for player n (0-3), as of the
// game's last frame; none before the game has said
void SetPlayersInBand(uint32_t players);
uint32_t PlayersInBand();
bool PlayerInBand(uint32_t player);

// the players whose chart is on two lanes this song (src/Hooks/two_lanes.cpp),
// bit n for player n, for how their gamepad plays it (gamepad_guitar.h)
void SetTwoLanePads(uint32_t players);
bool TwoLanePad(uint32_t player);

// The player playing Blitz this song (src/Hooks/blitz.cpp), whose LB and RB
// change parts; -1 for nobody. Their presses, counted as they're read (left
// -1, right 1 each) and taken by the game's thread.
void SetBlitzPad(int player);
bool BlitzPad(uint32_t player);
void AddPartSteps(int steps);
int TakePartSteps();

// playing while a song is being played; menus otherwise
midi_keys::Mode CurrentKeysMode();

}
