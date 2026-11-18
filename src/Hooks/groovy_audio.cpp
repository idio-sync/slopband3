// The CRT output's sound (src/Groovy/groovy_sender.h): the game's final mix,
// copied as it leaves for the PC's sound device. XAudioSubmitRenderDriverFrame
// (driver r3, samples r4) hands the SDK each 256-frame block of XAudio's 5.1
// output, six planes of big-endian floats (FL FR C LFE BL BR); the SDK plays
// it, or not with audio_mute, which this is before. Only copied while the CRT
// output wants sound. band3's own volume (src/Audio/master_volume.h) is
// applied to the block first, so the CRT gets the same sound as the PC.

#include <rex/ppc/hook.h>

#include "src/Audio/master_volume.h"
#include "src/Groovy/groovy_sender.h"
#include "src/sdk_export.h"

namespace {
// a block: 256 frames of six channels
constexpr size_t kBlockSamples = 256 * 6;
}

extern "C" REX_FUNC(__imp__XAudioSubmitRenderDriverFrame)
{
    static band3::SdkFunction* const sdk = band3::SdkExport("__imp__XAudioSubmitRenderDriverFrame");
    const uint32_t samples = ctx.r4.u32;
    if (samples) {
        band3::audio::NoteMixPeak(
            band3::audio::ScaleBigEndianFloats(base + samples, kBlockSamples, band3::audio::MasterGain()));
    }
    if (samples && band3::groovy::CrtAudioWanted()) band3::groovy::PushCrtAudio(base + samples);
    if (sdk) sdk(ctx, base);
}
