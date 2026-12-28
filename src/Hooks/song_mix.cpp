#include "src/Audio/song_mix.h"
#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include <rex/types.h>
#include <array>
#include <bit>
#include <cstdint>
#include <vector>
#include "generated/band3_init.h"
#include "src/Game/Symbol.h"
#include "src/settings.h"

// The song mix: mix_drums, mix_bass, mix_guitar, mix_keys, mix_vocals and
// mix_backing. A song's recording is a stream of channels, a few to each part,
// and the game mixes each through a group of faders whose decibels add up. This
// puts one more fader on each channel, with the part's level, so the game's own
// (a missed note's mute, its volume sliders, a drum fill) work as they did. A
// group's local faders go with it, so there's nothing to free.
//
// The crowd's channels (a live recording's singalong) are the game's Crowd
// slider's, and stay out of it.
//
// rb3-xenon, src/system/beatmatch/MasterAudio.cpp, SongInfo.h, and
// src/system/synth/Faders.cpp. Offsets are TU5's, checked in the recompiled
// code (generated/).

extern "C" void __imp__MasterAudio__SetupTracks(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__Poll(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MasterAudio__dt(PPCContext& ctx, uint8_t* base);
REX_EXTERN(FaderGroup__AddLocal);
REX_EXTERN(Fader__SetVal);

namespace {

namespace mix = band3::audio::song_mix;

constexpr uint32_t kMasterAudio_Stream = 56;  // Stream* mSongStream
// MasterAudio::Poll is SynthPollable's, whose part of a MasterAudio is at +48
constexpr uint32_t kMasterAudio_Pollable = 48;

// Stream's and SongInfo's virtual functions, by vtable offset
constexpr uint32_t kVt_ChannelFaders = 192;    // FaderGroup& ChannelFaders(int channel)
constexpr uint32_t kVt_GetTracks = 16;         // const std::vector<TrackChannels>&
constexpr uint32_t kVt_GetVols = 48;           // const std::vector<float>&, one a channel
constexpr uint32_t kVt_GetCrowdChannels = 56;  // const std::vector<int>&

// TrackChannels
constexpr uint32_t kTrackChannelsSize = 16;
constexpr uint32_t kTrack_AudioType = 0;
constexpr uint32_t kTrack_Channels = 4;  // std::vector<int>

// more than any song has: a bad vector isn't walked
constexpr uint32_t kMaxChannels = 64;

struct ChannelFader {
    uint32_t fader;
    mix::Part part;
};

// the song's MasterAudio, our faders on its channels, and the levels they're
// at. The game's thread only.
uint32_t g_audio = 0;
std::vector<ChannelFader> g_faders;
std::array<int, mix::kPartCount> g_levels{};

std::array<int, mix::kPartCount> Levels() {
    // in Part's order
    return {REXCVAR_GET(mix_drums), REXCVAR_GET(mix_bass),   REXCVAR_GET(mix_guitar),
            REXCVAR_GET(mix_keys),  REXCVAR_GET(mix_vocals), REXCVAR_GET(mix_backing)};
}

// a context for calling the game from a hook: a stack below the hooked frame
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x200;
    call.r13 = ctx.r13;
    return call;
}

uint32_t CallVirtual(const PPCContext& outer, uint8_t* base, uint32_t object, uint32_t offset,
                     uint32_t arg = 0) {
    PPCContext ctx = CallContext(outer);
    ctx.r3.u64 = object;
    ctx.r4.u64 = arg;
    const uint32_t vtable = REX_LOAD_U32(object);
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(vtable + offset));
    return ctx.r3.u32;
}

// the ints of the std::vector<int> at `vector`
std::vector<uint32_t> Ints(uint8_t* base, uint32_t vector) {
    std::vector<uint32_t> out;
    const uint32_t begin = REX_LOAD_U32(vector), end = REX_LOAD_U32(vector + 4);
    if (end < begin || (end - begin) / 4 > kMaxChannels) return out;
    for (uint32_t at = begin; at < end; at += 4) out.push_back(REX_LOAD_U32(at));
    return out;
}

void SetFader(const PPCContext& outer, uint8_t* base, const ChannelFader& channel) {
    PPCContext call = CallContext(outer);
    call.r3.u64 = channel.fader;
    call.f1.f64 = mix::FaderDb(g_levels[size_t(channel.part)]);
    Fader__SetVal(call, base);
}

void Forget() {
    g_audio = 0;
    g_faders.clear();
}

void AddFaders(PPCContext& ctx, uint8_t* base, uint32_t audio, uint32_t info) {
    Forget();
    const uint32_t stream = REX_LOAD_U32(audio + kMasterAudio_Stream);
    if (!stream || !info) return;

    // every channel is backing until a track has it
    const uint32_t vols = CallVirtual(ctx, base, info, kVt_GetVols);
    const uint32_t channels = (REX_LOAD_U32(vols + 4) - REX_LOAD_U32(vols)) / 4;
    if (channels == 0 || channels > kMaxChannels) return;
    std::vector<mix::Part> parts(channels, mix::Part::kBacking);
    std::vector<bool> crowd(channels, false);

    const uint32_t tracks = CallVirtual(ctx, base, info, kVt_GetTracks);
    const uint32_t begin = REX_LOAD_U32(tracks), end = REX_LOAD_U32(tracks + 4);
    if (end < begin || (end - begin) / kTrackChannelsSize > kMaxChannels) return;
    for (uint32_t track = begin; track < end; track += kTrackChannelsSize) {
        const mix::Part part = mix::PartOf(REX_LOAD_U32(track + kTrack_AudioType));
        for (const uint32_t channel : Ints(base, track + kTrack_Channels)) {
            if (channel < channels) parts[channel] = part;
        }
    }
    for (const uint32_t channel : Ints(base, CallVirtual(ctx, base, info, kVt_GetCrowdChannels))) {
        if (channel < channels) crowd[channel] = true;
    }

    const uint32_t name = band3::Symbol(ctx, base, "band3_mix").value(base);
    std::array<int, mix::kPartCount> count{};
    g_levels = Levels();
    for (uint32_t channel = 0; channel < channels; channel++) {
        if (crowd[channel]) continue;
        const uint32_t group = CallVirtual(ctx, base, stream, kVt_ChannelFaders, channel);
        if (!group) continue;
        PPCContext call = CallContext(ctx);
        call.r3.u64 = group;
        call.r4.u64 = name;
        FaderGroup__AddLocal(call, base);
        if (!call.r3.u32) continue;
        g_faders.push_back({call.r3.u32, parts[channel]});
        count[size_t(parts[channel])]++;
        SetFader(ctx, base, g_faders.back());
    }
    g_audio = audio;
    REXLOG_INFO("song mix: {} channels: drums {}, bass {}, guitar {}, keys {}, vocals {}, backing "
                "{}; at {}, {}, {}, {}, {} and {}%",
                channels, count[0], count[1], count[2], count[3], count[4], count[5], g_levels[0],
                g_levels[1], g_levels[2], g_levels[3], g_levels[4], g_levels[5]);
}

}  // namespace

// MasterAudio::SetupTracks(SongInfo*, PlayerTrackConfigList*): the song's
// stream is there, with its channels and the game's faders on them
extern "C" REX_FUNC(MasterAudio__SetupTracks) {
    const uint32_t audio = ctx.r3.u32, info = ctx.r4.u32;
    __imp__MasterAudio__SetupTracks(ctx, base);
    AddFaders(ctx, base, audio, info);
}

extern "C" REX_FUNC(MasterAudio__Poll) {
    if (g_audio && ctx.r3.u32 == g_audio + kMasterAudio_Pollable) {
        const auto levels = Levels();
        if (levels != g_levels) {
            const auto before = g_levels;
            g_levels = levels;
            for (const ChannelFader& channel : g_faders) {
                const size_t part = size_t(channel.part);
                if (before[part] != levels[part]) SetFader(ctx, base, channel);
            }
        }
    }
    __imp__MasterAudio__Poll(ctx, base);
}

// the stream goes with it, and the faders with that
extern "C" REX_FUNC(MasterAudio__dt) {
    if (ctx.r3.u32 == g_audio) Forget();
    __imp__MasterAudio__dt(ctx, base);
}
