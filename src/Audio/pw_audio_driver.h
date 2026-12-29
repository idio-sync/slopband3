#pragma once

#include <rex/module.h>

// band3's audio driver for the SDK (apu.driver "pipewire"): the SDK's mix of
// the game's sound, played by PipeWire's realtime thread (pw_audio.h) in place
// of the SDK's SDL driver. SetUpOutput picks it with pipewire_audio on.

namespace band3::audio {

inline constexpr const char* kPipeWireDriver = "pipewire";

// the module for App::OnRegisterModules; lives as long as the program
rex::IModule& Band3AudioModule();

// Opens the way the game's sound goes, as the settings say. Call once they've
// all applied and before the SDK picks its audio driver
// (Band3App::GetCrashOptions). Without PipeWire, SDL plays, with short buffers
// while the mics are monitored. Linux only.
void SetUpOutput();

// Ends what SetUpOutput opened. After the app's Shutdown, before main returns
// (pw_audio.h's Stop).
void StopOutput();

// The settings ask for another output than SetUpOutput set up, which band3
// opens at its next start. An output that couldn't be had doesn't count.
bool OutputChanged();

}
