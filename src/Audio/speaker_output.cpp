#include "speaker_output.h"

#include <rex/apu/audio_driver.h>
#include <rex/apu/audio_system.h>

#include "pw_audio_driver.h"

namespace band3::audio {

SpeakerOutput CurrentSpeakerOutput() {
    SpeakerOutput output;
#ifdef _WIN32
    output.windows = true;
#endif
    rex::apu::IAudioSystem* audio = REX_AUDIO();
    if (!audio) return output;
    rex::apu::AudioSettings& settings = audio->GetSettings();
    output.surround = audio->GetOutputChannels() == rex::apu::kAudioFrameChannels;
    output.pipewire = settings.driver.Get() == kPipeWireDriver;
    output.forced_stereo = settings.force_stereo.Get();
    return output;
}

}  // namespace band3::audio
