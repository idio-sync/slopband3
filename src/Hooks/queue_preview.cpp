// The party queue's next song previewed in the Music Library
// (src/Party/queue_preview.h), by the game's own SongPreview, which finds,
// mounts, mixes and loops it as it does the highlighted song's.

#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <cstdint>
#include <string>
#include "generated/band3_init.h"
#include "src/Game/Symbol.h"
#include "src/Party/queue_preview.h"

extern "C" void __imp__MusicLibrary__CheckSongPreview(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MusicLibrary__OnExit(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__MusicLibrary__StartSongPreview(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__SongPreview__PrepareSong(PPCContext& ctx, uint8_t* base);
REX_EXTERN(MusicLibrary__ClearSongPreview);
REX_EXTERN(SongPreview__Start);
REX_EXTERN(SongMgr__SongAudioData);
REX_EXTERN(SymbolToAudioType);

namespace {

constexpr uint32_t kMusicLibrary_Preview = 180;  // SongPreview*
constexpr uint32_t kSongPreview_SongMgr = 44;
constexpr uint32_t kSongPreview_Stream = 48;
constexpr uint32_t kSongInfo_FindTrackChannel = 24;  // in its vtable
constexpr uint32_t kStream_SetVolume = 80;           // in its vtable
constexpr uint32_t kTrackChannels_Channels = 4;      // vector<int>: begin, end
constexpr double kSilentDb = -96.0;

// the song SongPreview was given for the queue, on the game's thread
std::string g_song;
uint32_t g_symbol = 0;  // its shortname's Symbol

// a guest call from a hook: a stack below the caller's frame, with its r13
PPCContext CallContext(const PPCContext& ctx) {
    PPCContext call{};
    call.r1.u64 = ctx.r1.u32 - 0x200;
    call.r13 = ctx.r13;
    return call;
}

// the virtual at `offset` of r3's object; the macro calls with `ctx`
void CallVirtual(PPCContext& ctx, uint8_t* base, uint32_t offset) {
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(ctx.r3.u32) + offset));
}

// silences the vocals' channels in the stream just opened
void MuteVocals(PPCContext& ctx, uint8_t* base, uint32_t preview, uint32_t song) {
    const uint32_t stream = REX_LOAD_U32(preview + kSongPreview_Stream);
    if (!stream) return;
    PPCContext call = CallContext(ctx);
    call.r3.u64 = band3::Symbol(ctx, base, "vocals").value(base);
    SymbolToAudioType(call, base);
    const uint32_t vocals = call.r3.u32;

    // SongMgr::SongAudioData(SongMgr*, Symbol) -> SongInfo*
    call = CallContext(ctx);
    call.r3.u64 = REX_LOAD_U32(preview + kSongPreview_SongMgr);
    call.r4.u64 = song;
    SongMgr__SongAudioData(call, base);
    const uint32_t info = call.r3.u32;
    if (!info) return;
    // SongInfo::FindTrackChannel(SongInfo*, SongInfoAudioType) -> TrackChannels*,
    // null for a song without vocals
    call = CallContext(ctx);
    call.r3.u64 = info;
    call.r4.u64 = vocals;
    CallVirtual(call, base, kSongInfo_FindTrackChannel);
    const uint32_t track = call.r3.u32;
    if (!track) return;
    const uint32_t begin = REX_LOAD_U32(track + kTrackChannels_Channels);
    const uint32_t end = REX_LOAD_U32(track + kTrackChannels_Channels + 4);
    for (uint32_t at = begin; at < end; at += 4) {
        // Stream::SetVolume(Stream*, int channel, float dB)
        call = CallContext(ctx);
        call.r3.u64 = stream;
        call.r4.u64 = REX_LOAD_U32(at);
        call.f1.f64 = kSilentDb;
        CallVirtual(call, base, kStream_SetVolume);
    }
}

}  // namespace

// stops whatever preview is playing, itself
extern "C" REX_FUNC(MusicLibrary__OnExit) {
    band3::party_queue::SetSongListOpen(false);
    g_song.clear();
    __imp__MusicLibrary__OnExit(ctx, base);
}

// MusicLibrary::CheckSongPreview(MusicLibrary*), each frame, for a while
// after OnExit too, with parts of it gone: starts the highlighted song's preview once it's been highlighted a while
extern "C" REX_FUNC(MusicLibrary__CheckSongPreview) {
    const uint32_t library = ctx.r3.u32;
    if (band3::party_queue::Previewing()) {
        if (const std::string song = band3::party_queue::PreviewSong(); song != g_song) {
            g_song = song;
            g_symbol = band3::Symbol(ctx, base, song.c_str()).value(base);
            REXLOG_INFO("Party queue: previewing {}", song);
        }
        // SongPreview::Start(SongPreview*, Symbol): nothing for the song it's on
        PPCContext call = CallContext(ctx);
        call.r3.u64 = REX_LOAD_U32(library + kMusicLibrary_Preview);
        call.r4.u64 = g_symbol;
        SongPreview__Start(call, base);
        return;
    }
    if (!g_song.empty()) {
        // back to the highlighted song's
        g_song.clear();
        PPCContext call = CallContext(ctx);
        call.r3.u64 = library;
        MusicLibrary__ClearSongPreview(call, base);
        call = CallContext(ctx);
        call.r3.u64 = library;
        __imp__MusicLibrary__StartSongPreview(call, base);
    }
    __imp__MusicLibrary__CheckSongPreview(ctx, base);
}

// MusicLibrary::StartSongPreview(MusicLibrary*), as the highlight moves: stops
// the preview playing, and the queue moves the highlight itself to pick its song
extern "C" REX_FUNC(MusicLibrary__StartSongPreview) {
    if (!g_song.empty()) return;
    __imp__MusicLibrary__StartSongPreview(ctx, base);
}

// SongPreview::PrepareSong(SongPreview*, Symbol): opens the song's stream and
// sets its channels' volumes
extern "C" REX_FUNC(SongPreview__PrepareSong) {
    const uint32_t preview = ctx.r3.u32, song = ctx.r4.u32;
    __imp__SongPreview__PrepareSong(ctx, base);
    if (!g_song.empty() && song == g_symbol) MuteVocals(ctx, base, preview, song);
}
