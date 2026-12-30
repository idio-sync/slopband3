// The CRT output's sound (src/Groovy/groovy_sender.h): the game's final mix,
// copied as it leaves for the PC's sound device. XAudioSubmitRenderDriverFrame
// (driver r3, samples r4) hands the SDK each 256-frame block of XAudio's 5.1
// output, six planes of big-endian floats (FL FR C LFE BL BR); the SDK plays
// it, or not with audio_mute, which this is before. Only copied while the CRT
// output wants sound. band3's own volume (src/Audio/master_volume.h) is
// applied to the block first, so the CRT gets the same sound as the PC. A LAN
// guest listening to its host's speakers (lan::MuteGuest) is silenced here too,
// after that volume and without changing it.

#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>

#include <atomic>

#include "src/Audio/master_volume.h"
#include "src/Audio/mix_low_pass.h"
#include "src/Audio/mix_recorder.h"
#include "src/Groovy/groovy_sender.h"
#include "src/Net/lan_play.h"
#include "src/Party/queue_preview.h"
#include "src/Video/visualizer.h"
#include "src/sdk_export.h"
#include "src/settings.h"

namespace {
// a block: 256 frames of six channels
constexpr size_t kBlockSamples = 256 * 6;

// whether the last block was a LAN guest's, silenced: logged as it changes
std::atomic<bool> g_lan_muted{false};
}

extern "C" REX_FUNC(__imp__XAudioSubmitRenderDriverFrame)
{
    static band3::SdkFunction* const sdk = band3::SdkExport("__imp__XAudioSubmitRenderDriverFrame");
    const uint32_t samples = ctx.r4.u32;
    const bool lan_mute = band3::lan::MuteGuest();
    if (g_lan_muted.exchange(lan_mute) != lan_mute) {
        REXLOG_INFO("lan: {} this game's sound: {}", lan_mute ? "muting" : "unmuting",
                    lan_mute ? "a LAN guest hears its host's speakers"
                             : "not listening to a LAN host now");
    }
    // the queue screen's preview is muffled
    static band3::audio::MixLowPass low_pass;
    if (samples) low_pass.Process(base + samples, band3::party_queue::Previewing());
    // the test harness's record_audio: the game's mix, before band3's volume and the mute
    if (samples) band3::audio::NoteMixBlock(base + samples);
    // a visualizer following the mix, for a song whose audio it couldn't read ahead
    if (samples && band3::visualizer::WantsMix()) band3::visualizer::NoteMix(base + samples);
    if (samples) {
        // the saved volume, followed as it changes (the mic monitor's gain reads it too)
        band3::audio::SetLevel(REXCVAR_GET(game_volume));
        // the mute as a gain of 0 on top of band3's volume, so the CRT copy below
        // is silent too and the meter reads 0
        const float gain = band3::audio::MasterGain() * (lan_mute ? 0.0f : 1.0f);
        band3::audio::NoteMixPeak(band3::audio::ScaleBigEndianFloats(base + samples, kBlockSamples, gain));
    }
    if (samples && band3::groovy::CrtAudioWanted()) band3::groovy::PushCrtAudio(base + samples);
    if (sdk) sdk(ctx, base);
}
