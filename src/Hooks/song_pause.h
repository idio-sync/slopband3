#pragma once
#include <cstdint>
#include <string_view>

namespace rex::input {
struct X_INPUT_STATE;
}

// The song under band3's pause menu, paused and resumed with Start pressed for
// the game (src/Input/song_pause.h has how).

namespace band3::song_pause {

// band3's pause menu (on the UI thread) and Home Assistant's commands (on
// their own); any thread, they lock. Pause the song if one is on and isn't
// paused; resume it if Pause paused it; or leave it as it is from now on.
// ResumeAny resumes a pause a player made too (input::SongPause::ResumeAny).
void Pause();
void Resume();
void ResumeAny();
void Forget();

// what the game was last seen doing, for Home Assistant's commands
bool Paused();    // the song is paused (Game::UpdatePausedState)
bool Gameplay();  // a song is on its gameplay screen, where Start pauses it
bool Busy();      // a Pause or Resume is still pressing Start
bool PausedByBand3();
// the game's screen up is a song being played, where Start pauses it
// (input::GameplayScreen); the game thread
bool OnGameplayScreen(uint8_t* base);
// the name of the game's screen up, empty for none: a view of the game's
// memory, for use at once; the game thread
std::string_view CurrentScreen(uint8_t* base);
// band3's pause menu says whether it's up (it has the controllers, and its pause)
void SetMenuOpen(bool open);
bool MenuOpen();

// From the game's XInputGetState (src/Hooks/input_lock.cpp), after each read:
// `state` is what the game read for `user`, or null when the player has no
// controller. Start joins its buttons while it's pressed for the player.
void AddPress(uint32_t user, rex::input::X_INPUT_STATE* state, uint8_t* base);

// Game's constructor and destructor (rb3e_events.cpp): a new song, or none,
// isn't paused
void ResetPaused();

}
