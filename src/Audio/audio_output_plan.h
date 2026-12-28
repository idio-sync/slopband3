#pragma once

// How band3 opens the audio output at startup, from the settings that decide
// it (pw_audio_driver.h's SetUpOutput). The SDK opens the output before the
// launcher shows, so Play restarts band3 when they ask for another one
// (launcher_start.h's RestartInputs::audio_changed).

namespace band3::audio {

struct OutputPlan {
    // through PipeWire itself (pw_audio.h), and its buffer, in frames; else SDL
    bool pipewire = false;
    int frames = 0;
    // SDL's devices on short buffers, for a monitored mic (usb_mic_capture.h's
    // ConfigureUsbMicAudioBuffers)
    bool short_buffers = false;

    bool operator==(const OutputPlan&) const = default;
};

struct OutputSettings {
    bool pipewire_audio = false;
    int pipewire_audio_frames = 0;
    bool usb_mics = false;
    bool usb_mic_monitor = false;
};

constexpr OutputPlan PlanOutput(const OutputSettings& s) {
    if (s.pipewire_audio) return {.pipewire = true, .frames = s.pipewire_audio_frames};
    return {.short_buffers = s.usb_mics && s.usb_mic_monitor};
}

}
