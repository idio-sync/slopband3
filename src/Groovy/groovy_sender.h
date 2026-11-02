#pragma once

// The CRT output (crt_output): band3's own Groovy_MiSTer client, ported from
// the user's MiSTer_GroovyRelay. One thread owns the UDP socket while the
// setting is on: INIT and SWITCHRES to NTSC 480i or PAL 576i (crt_video), then
// a field each tick of a
// clock locked to the MiSTer's raster (groovy_protocol.h's FieldClock), each
// the field the MiSTer scans it on (FieldParity) of the newest picture the
// native renderer finished (SubmitCrtPicture), and the game's sound
// (PushCrtAudio) a field's worth at a time while the MiSTer asks for it.
//
// Buffered: a picture waits for its tick rather than going out as it's read
// back, one field of delay for a steady CRT; a frame that misses its tick
// costs only itself (the tick sends the other field of the frame before). The
// game's frames are moved to finish crt_frame_lead_ms before the ticks
// (pacing::NudgeBeat), and while connected the game runs at the field rate
// (pacing::SetCrtCap) in place of frame_cap. Nothing here blocks the game's
// or the renderer's threads: they hand over and go on.
//
// A MiSTer that's off or away is asked again every 2 s (INIT); the game runs
// on its own cap meanwhile. Off: no thread, no copies.

#include <cstdint>
#include <string>
#include <vector>

#include "src/Groovy/crt_picture.h"

namespace band3::groovy {

// follows crt_output from Band3App::OnPostSetup to shutdown
void StartCrtOutput();
void StopCrtOutput();

// What the native renderer draws for the CRT this frame (its worker reads it
// each frame): nothing while `on` is false
struct CrtWanted {
    bool on = false;
    CrtAspect aspect = CrtAspect::kRelayout;
    PictureGeometry geometry;
    int safe_area = 90;  // percent, relayout's
    // the CRT picture's lines (crt_video): kCrtHeight, or kCrtHeightPal
    uint32_t height = kCrtHeight;
};
CrtWanted CrtFrameWanted();

// A finished kCrtWidth x CrtWanted::height RGBA picture (R in the low byte), read
// back at `ready_ns` (steady clock), for the next tick; a newer one replaces
// it. Swapped with `rgba` (which gets an old buffer back). Any thread.
void SubmitCrtPicture(std::vector<uint32_t>& rgba, int64_t ready_ns);

// One block of the game's final mix (crt_audio.h's FoldBlock input). Audio
// thread; cheap.
void PushCrtAudio(const uint8_t* planar_be);
// whether PushCrtAudio wants blocks now (output on, crt_audio)
bool CrtAudioWanted();

struct CrtStatus {
    enum class State : uint8_t { kOff, kNoAddress, kNoRenderer, kConnecting, kNoReply, kConnected };
    State state = State::kOff;
    std::string address;  // as resolved
    // ticks sent; of them carrying a picture newer than the last tick's
    // (`fresh`) or the same one again while the game ran (`repeats`: a frame
    // that missed its tick); pictures replaced before a tick took them
    // (`skipped`); fields moved to follow the core's field counter
    uint64_t fields = 0, fresh = 0, repeats = 0, skipped = 0, parity_flips = 0;
    uint64_t send_errors = 0;
    uint64_t bytes = 0;
    // the last field's size on the wire, and its LZ4 ms
    uint32_t last_field_bytes = 0;
    double last_lz4_ms = 0;
    // how far ahead of the MiSTer's raster the last echoed blit landed
    // (lines), and the ms since its last ACK
    int32_t lead_lines = 0;
    int64_t ack_age_ms = -1;
    // median ms from a picture's readback to its tick (crt_frame_lead_ms is
    // the target), over the last window; whether the game is paced by the CRT
    double slack_ms = 0;
    bool paced = false;
    // sound: frames kept, the resampling ratio, underruns and frames dropped
    uint32_t audio_kept = 0;
    double audio_ratio = 1;
    uint64_t audio_underruns = 0, audio_dropped = 0;
};
CrtStatus GetCrtStatus();
const char* CrtStateName(CrtStatus::State s);

// The harness's crt_shot: the last two fields sent woven into a
// kCrtWidth x `height` RGBA picture, and the newest picture before fielding;
// false if none was sent yet
bool CrtShot(std::vector<uint32_t>& woven, std::vector<uint32_t>& picture, uint32_t& height);

}  // namespace band3::groovy
