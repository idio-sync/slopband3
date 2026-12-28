#pragma once
#include <cstddef>
#include <cstdint>

// band3's own volume over everything it plays: the game's final mix (the
// XAudioSubmitRenderDriverFrame hook, src/Hooks/groovy_audio.cpp, before the
// CRT output copies it) and the mic monitor (usb_mic_capture.cpp). Home
// Assistant's Volume and Mute set it. It lasts until band3 closes: every start
// is at 100 % and unmuted, so a mute forgotten can't silence the next one. The
// SDK's audio_mute is apart from it and stays as it is.
//
// On top of it, the saved volume setting (game_volume, the launcher's Audio >
// Output > Volume): a plain multiplier, 100 = the game's own level, up to
// kMaxLevel. Above 100 the game's mix is soft-limited so it doesn't clip.

namespace band3::audio {

constexpr int kMaxLevel = 200;

// game_volume, 0-kMaxLevel percent, held to it; 100 until set
void SetLevel(int percent);
int Level();

// `sample` unchanged up to 0.8 in magnitude, and above it bent smoothly
// toward 1, never past it
float SoftLimit(float sample);

// 0-100, held to it
void SetVolume(int percent);
void SetMuted(bool muted);
int Volume();
bool Muted();
// what the sound is multiplied by now: GainFor(Volume(), Muted()) times
// Level()/100; 1 at 100 % unmuted and a level of 100
float MasterGain();

// The gain for `percent` (0-100): (percent/100)^2, so the slider's top half
// isn't all loud; 0 when muted.
float GainFor(int percent, bool muted);

// `count` big-endian floats at `data` (the game's mix, as the guest has it)
// multiplied by `gain` in place, through SoftLimit when `gain` is over 1; the
// largest magnitude after, for the meter
float ScaleBigEndianFloats(uint8_t* data, size_t count, float gain);

// the largest sample magnitude of the last block of the game's mix, after the
// gain (the test harness's state shows it: test runs are muted)
void NoteMixPeak(float peak);
float MixPeak();

}  // namespace band3::audio
