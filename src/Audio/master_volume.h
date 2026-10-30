#pragma once
#include <cstddef>
#include <cstdint>

// band3's own volume over everything it plays: the game's final mix (the
// XAudioSubmitRenderDriverFrame hook, src/Hooks/groovy_audio.cpp, before the
// CRT output copies it) and the mic monitor (usb_mic_capture.cpp). Home
// Assistant's Volume and Mute set it. It lasts until band3 closes: every start
// is at 100 % and unmuted, so a mute forgotten can't silence the next one. The
// SDK's audio_mute is apart from it and stays as it is.

namespace band3::audio {

// 0-100, held to it
void SetVolume(int percent);
void SetMuted(bool muted);
int Volume();
bool Muted();
// what the sound is multiplied by now: 1 at 100 % unmuted
float MasterGain();

// The gain for `percent` (0-100): (percent/100)^2, so the slider's top half
// isn't all loud; 0 when muted.
float GainFor(int percent, bool muted);

// `count` big-endian floats at `data` (the game's mix, as the guest has it)
// multiplied by `gain` in place; the largest magnitude after, for the meter
float ScaleBigEndianFloats(uint8_t* data, size_t count, float gain);

// the largest sample magnitude of the last block of the game's mix, after the
// gain (the test harness's state shows it: test runs are muted)
void NoteMixPeak(float peak);
float MixPeak();

}  // namespace band3::audio
