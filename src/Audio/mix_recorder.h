#pragma once
// The test harness's `record_audio`: keeps the game's final mix for a few
// seconds and writes it as a WAV, so a test can check what was heard (a sound
// cue, a level) without anyone listening. Fed from XAudioSubmitRenderDriverFrame
// (src/Hooks/groovy_audio.cpp) before band3's volume and the mute, so a muted
// test run records too.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace band3::audio {

// XAudio's output: 48 kHz, blocks of 256 frames in six planes (FL FR C LFE BL BR)
inline constexpr int kMixRate = 48000;
inline constexpr size_t kMixBlockFrames = 256;

// Stereo from one block: L = FL + 0.707 (C + BL), R = FR + 0.707 (C + BR), LFE left out;
// appends 2 * kMixBlockFrames floats (L R interleaved)
void DownmixBlock(const float* planes, std::vector<float>& out);

// Starts keeping the mix for `seconds` (replacing a recording under way)
void StartMixRecording(double seconds);
// Whether the recording has all its frames
bool MixRecordingDone();
// Writes what was kept as a 16-bit stereo WAV; returns an error, or empty
std::string SaveMixRecording(const std::filesystem::path& path);

// One block from the audio hook: six planes of 256 big-endian floats
void NoteMixBlock(const uint8_t* big_endian_planes);

}  // namespace band3::audio
