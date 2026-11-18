#pragma once
#include <cstdint>
#include <span>

// Watches whether the game still hears the USB mics it is fed (Hooks/mic_health.cpp).
//
// The game can stop scoring vocals while band3 keeps feeding the mic: seen on
// 2026-11-12 after a wireless controller dropped out mid-song, and neither
// replugging the mic nor the next song brought it back, only a restart. The log
// lines this adds say which part of the game's mic stopped: the MicXbox not
// running (Singer::Poll then skips its pitch), its gains, or the pitch detector
// hearing nothing.

namespace band3::audio {

// From Hooks/usb_mic.cpp's Feed: the PCM (big-endian 16-bit, after band3's gain)
// that slot `slot` just handed the game.
void NoteMicHealthFed(int slot, std::span<const uint8_t> pcm);

// Hooks/usb_mic.cpp: the guest MicXbox slot `slot`'s audio goes to, 0 until
// band3 first feeds it.
uint32_t UsbMicGameMic(int slot);

}
