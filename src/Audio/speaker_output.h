#pragma once
#include <string>

// How many speakers the game's sound plays on. RB3 always mixes 5.1 (crowd in
// the rear speakers, parts of a song in the center one). The SDK opens the
// sound device with six channels where the device takes more than two, and
// folds the mix to stereo otherwise. The game's own Dolby Digital switch has no
// say in it (src/Game/av_settings_menu.h).
//
// Windows' devices take the channels their speaker setup has, so six means
// 5.1. On Linux, PulseAudio and PipeWire take six channels for any device and
// mix them down themselves, and SDL doesn't say what the speakers are: six only
// means that the system gets 5.1.

namespace band3::audio {

struct SpeakerOutput {
    // six channels go to the sound device; else two
    bool surround = false;
    // why it's stereo whatever the PC's speakers are: pipewire_audio plays in
    // stereo, or apu.force_stereo asks for it
    bool pipewire = false;
    bool forced_stereo = false;
    // this is the Windows build
    bool windows = false;

    bool operator==(const SpeakerOutput&) const = default;
};

// as band3 plays now, for the settings
SpeakerOutput CurrentSpeakerOutput();

// the settings row's value
inline std::string SpeakerValue(const SpeakerOutput& output) {
    if (!output.surround) return "Stereo";
    return output.windows ? "5.1 surround" : "Set by your system";
}

// and what its panel says
inline std::string SpeakerAbout(const SpeakerOutput& output) {
    if (output.surround && output.windows) {
        return "Rock Band 3's surround sound is playing in 5.1, following your sound device's "
               "speaker setup.";
    }
    if (output.surround) {
        return "band3 sends Rock Band 3's surround sound to your system in 5.1. Your system mixes it "
               "down if your sound device is set to stereo. For 5.1, choose a 5.1 surround profile "
               "for the device in your system's sound settings.";
    }
    const std::string stereo = "Rock Band 3's surround sound is mixed down to stereo, ";
    if (output.forced_stereo) {
        return stereo + "because apu.force_stereo is on (Advanced > SDK settings). For 5.1, turn it "
                        "off, then restart band3.";
    }
    if (output.pipewire) {
        return stereo + "because pipewire_audio only plays in stereo. For 5.1, turn it off, then "
                        "restart band3.";
    }
    return stereo + (output.windows
                         ? "following the speaker setup of Windows' default sound device. For 5.1, "
                           "set that device to 5.1 Surround in Windows' sound settings, then "
                           "restart band3."
                         : "because your default sound device only takes stereo. For 5.1, choose a "
                           "5.1 surround profile for it in your system's sound settings, then "
                           "restart band3.");
}

}  // namespace band3::audio
