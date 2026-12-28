#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <rex/system/interfaces/input.h>
#include "device_kind.h"
#include "input_device.h"
#include "instruments.h"
#include "player_slots.h"

namespace rex::input {
class InputSystem;
}
namespace rex::ui {
class Window;
}

namespace band3::input {

// The SDK's input system (SDL or XInput, plus keyboard/mouse) with band3's
// drivers added: the Instrument Lab's virtual instrument and, with the
// hid_instruments, midi_drums, midi_keys and midi_guitar settings on,
// instrument dongles, MIDI drum kits, MIDI keyboards and MIDI guitars
// (experimental). Player slots make room for the
// virtual instrument. For RuntimeConfig::input_factory: hands over the one
// PrepareInputSystem built for the launcher, or builds one.
std::unique_ptr<rex::system::IInputSystem> CreateInputSystem(bool tool_mode);

// the input system CreateInputSystem made for the game, for hooks that read a
// player's state directly; null before then
rex::input::InputSystem* GameInputSystem();

// The SDK's AddUIInputBlocker and RemoveUIInputBlocker, for band3's dialogs
// that take the controller from the game, counted so GameInputBlocked can say
// so: the mouse's presses (mouse_menus_driver.h) join the game's reads after
// the SDK has blanked them, so they have to know to stay out too.
void AddGameInputBlocker(rex::input::InputSystem& system);
void RemoveGameInputBlocker(rex::input::InputSystem& system);
bool GameInputBlocked();
// rexglue 0.11 port: what the game read for a pad, blanked (still connected)
// while a band3 dialog has the controllers (Hooks/input_lock.cpp)
void BlockGameRead(rex::xam::X_INPUT_STATE& state);

// The launcher's devices (Band3App::OnFinalizePaths). The launcher reads the
// input system the game will get, built before the runtime, so it lists and
// tests exactly what the game will see; the runtime then takes it over
// (CreateInputSystem). All of these run on the UI thread, before the game
// starts, and take InputLock() themselves.
//
// The system is built once and never destroyed or replaced: the SDK's SDL
// driver leaves its SDL event watch and window listener behind when destroyed,
// so destroying one that has seen the window would crash at the next gamepad
// or window event, and one kept aside would queue every gamepad event for the
// rest of the run. hid_instruments, midi_drums*, midi_keys* and midi_guitar* restart band3's
// own drivers inside it; an input_backend change applies only when band3
// starts again, which the launcher's Play does for it (InputBackendChanged).
//
// rexglue 0.11 port: this block, CreateInputSystem and PrepareInputSystem are
// v0.10's (input_system.cpp, left out of the Windows build). On v0.11 band3's
// "band3" hid driver owns every pad (Input/v011/seat_driver.h), the launcher
// is a dialog on the game's own window, and the functions below come from
// Input/v011/seat_players.cpp, as their notes say.

// Builds the input system for the settings as they are and shows it the
// window, so the SDL driver opens the gamepads (it starts SDL's gamepad
// subsystem only then) and keyboard input is read. The runtime shows it the
// window again, which changes nothing: the SDL driver ignores a second window,
// and the window takes the keyboard driver's listeners only once.
void PrepareInputSystem(rex::ui::Window* window);

// Follows the input settings the launcher may have changed (hid_instruments,
// midi_drums*, midi_keys*, midi_guitar*): starts or stops the HID and MIDI drivers. The MIDI
// drums driver restarts only for its port, notes or midi_drums itself, once
// they have stayed the same for a moment (so clicking through ports opens the
// kit once); it follows its other settings (the Minimum velocity slider) as it
// runs. The MIDI keyboard's restarts the same way for its port or midi_keys,
// and reads its base note as it plays; the MIDI guitar's for its ports or
// midi_guitar, and reads its channels, tuning and pedal as it plays. Cheap
// when nothing changed, so call it every frame.
// rexglue 0.11: the seat driver does it (SeatDriver::FollowDriverSettings),
// until the title launches, and follows the player settings too.
void ApplyInputSettings();

// input_backend names another backend than the launcher's input system uses
// (as the SDK reads it: anything but "xinput" on Windows is SDL), so it
// applies only once band3 restarts. False once the game has the system.
// rexglue 0.11: always false; the seat driver's SDL driver is the only backend.
bool InputBackendChanged();

// Follows left_out_controllers and leave_out_deck_controls, which the
// launcher and the in-game settings change: assigns the players again when
// they changed. Before the game the other controllers close up over one left
// out; in game they keep their players, and the game sees the one left out
// disconnect. Cheap when nothing changed, so call it every frame (UI thread).
void FollowPlayerSettings();

// The game has started (rexglue 0.11: the title launched): from now on a
// controller left out keeps the others' players (FollowPlayerSettings).
void GameStarted();

// The game moves controllers between its players (XamDeviceRemap, which Swap to
// User calls): each player (0-3) takes the controller of the player `remap`
// names for it, for the rest of the run. False, changing nothing, unless
// `remap` names each player once (or before there's an input system).
bool RemapPlayers(const PlayerRoute& remap);

// Play: applies the settings a last time and forgets which players the
// launcher saw connected, so the game's first reads announce them as at a
// start without the launcher (the SDK tells the game when a player connects,
// which it can't do before the runtime exists). The devices stay open for the
// game; ReadInputCaps and ReadInputState refuse from here on.
void ReadyInputForGame();

// Every device the input system has, in connection order, with the player
// each feeds: the player assignment's last view, taken whenever the devices
// change. Before the game (on the UI thread) it looks for devices first,
// since nothing else asks the input system yet; once the game runs, any thread.
std::vector<InputDevice> PlayerDevices();

// The subtype the game is to read for `user`'s device, which the input system
// reported as `reported`: a guitar becomes the kind guitar_type says, as it
// was when the game started (guitar_type.h). Anything else is left alone.
uint8_t GameGuitarSubtype(uint32_t user, uint8_t reported);

// (rexglue 0.11 port) Whether the game is to read `user` as disconnected
// although the SDK answers: player 1's slot always holds the SDK's keyboard and
// idle pad there, so a virtual instrument unplugged for a type change would
// never show, and RB3 only reads a pad's type when its slot connects. As on
// v0.10, where a virtual instrument had player 1's slot to itself. After the
// SDK's read, which brings the players up to date.
bool ReadsDisconnected(uint32_t user);

// The capabilities the game is to read for `user`'s device, which the input
// system reported as `reported`, where they change: an Xbox 360 drum kit SDL
// reads gets the flags and stick capabilities Windows reports for it, so RB3
// tells RB2-or-later kits from RB1 ones (xinput_caps.h). Nothing otherwise.
std::optional<Caps360> GameDrumCaps(uint32_t user, const Caps360& reported);

// What a player whose device reports itself no instrument plays as a guitar on
// (controller_type), for its frets and strums (gamepad_guitar.h).
enum class GuitarPad {
    kNone,      // an instrument, no device, or controller_type isn't a guitar
    kGamepad,   // a gamepad, with the keyboard or without
    kKeyboard,  // the keyboard alone, whose keys say themselves what they fret
};
GuitarPad GuitarPadOf(uint32_t user);
// the type the game read for `user`'s device, as the input system reported it
void NoteReportedSubtype(uint32_t user, uint8_t reported);

// One device's capabilities, or its state, as the game would read them on its
// player; nullopt once it's gone, or once the game has the input system. Read
// on a player the device doesn't feed, so the read can't change which of a
// player's devices the game reads first. Every read makes the SDK look for
// devices again, so read the capabilities when the device list is taken, and
// only the state every frame.
// rexglue 0.11: the seat driver reads a device's own state, in game too (the
// Instrument Lab), without touching any player's.
std::optional<Caps360> ReadInputCaps(uint64_t id);
std::optional<Gamepad360> ReadInputState(uint64_t id);

}
