#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <rex/utility.h>

// pipewire_audio (Linux): band3 plays the game's sound and records its USB mics
// through PipeWire itself, in PipeWire's realtime thread, instead of through
// SDL. SDL runs each device on a normal-priority thread of its own and holds
// two buffers a side, so on a busy Steam Deck its buffers can't go below 512
// frames without the song clicking (usb_mic.h, kMonitorBufferFrames). Here the
// game's sound, the mics and the mics' monitoring (usb_mic_monitor) share one
// PipeWire group, one clock, at pipewire_audio_frames (256 by default, 5.3 ms),
// and each realtime callback only takes the game's mix, copies between
// lock-free rings and runs the mic effects: a monitored mic reaches the speakers about one buffer a side
// after it's recorded, plus each device's own headroom.
//
// pw_audio_driver.h hands the game's mix in; usb_mic_capture.cpp opens the
// mics here while it runs.

namespace band3::audio::pw {

// Connects to PipeWire, when pipewire_audio is on and band3 was built with it.
// Call once, before the SDK picks its audio driver. False leaves SDL to
// play and record everything, as without the setting.
bool Start();
bool Running();
// Ends the game's output and the mics: none of band3's callbacks runs from then
// on. Once, after the SDK's shutdown and before main returns; PipeWire's thread
// would go on calling into what exit is destroying.
void Stop();

// Fills interleaved stereo floats at 48 kHz, all of them, from PipeWire's
// realtime thread.
using GameFill = rex::MoveOnlyFunction<void(std::span<float> stereo)>;
// Plays the game's sound through the output, opening it first (again, when it
// was lost).
bool OpenGameOutput(GameFill fill);
// returns once the fill isn't running and won't again
void CloseGameOutput();
// the output stopped by itself: its stream failed, or PipeWire went away
bool GameOutputLost();

// Mics. `description` is the PipeWire source's description (what SDL calls the
// device); empty records the default source.
bool OpenMic(int slot, const std::string& description);
void CloseMic(int slot);
// the game's audio for `slot`, as 48 kHz mono 16-bit big-endian PCM, up to
// out.size() bytes; older audio than usb_mic::kMaxBacklog is dropped first
size_t ReadMic(int slot, std::span<uint8_t> out);

// Monitoring: whether `slot` is played to the speakers, the game's volume for
// it (0 while the game doesn't play it back) and the game's mic gain ratio
// (usb_mic::GainRatio), as the game's feed has it.
void SetMonitored(int slot, bool on);
void SetMonitorGain(int slot, float gain);
void SetMicRatio(int slot, float ratio);

struct MonitorStats {
    // what waited ahead of the newest monitored audio, in ms, and the most
    float queued_ms = 0;
    float queued_peak_ms = 0;
    // backlogs dropped (the output fell behind the mic)
    uint64_t drops = 0;
};
MonitorStats GetMonitorStats(int slot);
// what the output has played of `slot` since the last call, in samples, and its
// loudest sample (0-1): proof the monitored mic reaches the speakers
void TakeMonitorPlayed(int slot, uint64_t& samples, float& peak);
void ResetMonitorPeak(int slot);

}
