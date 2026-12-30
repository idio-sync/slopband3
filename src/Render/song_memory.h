#pragma once

#include <cstdint>

// The GPU memory a song's later shots need, set aside while it loads
// (native_view_song_memory), Vulkan only.
//
// SDL_gpu places textures and buffers in memory blocks of 16 MB (what's up to
// 2 MB) and of 64 MB or more (the rest). When something fits in no block, SDL
// takes another, and marks every block with more than one gap to be tidied:
// each of the next frames that present then copies one block's contents
// elsewhere on the presenting thread, 10 to 30 ms of CPU with SDL's submit lock
// held, which the renderer's submissions wait for. In a song a camera cut that
// shows textures of new size classes did that, and 5 to 8 frames ran late
// (a Steam Deck, 20th Century Boy, 2026-12-29). What was let go doesn't matter,
// only that a new block is needed; SDL has no setting for it.
//
// So once the song's buffers are made, band3 fills blocks with textures, keeps
// them kHoldSeconds while SDL tidies (behind the loading, as before), then lets
// go all but one a block. That one keeps SDL from giving the block back, and
// the song's textures go in the room beside it.
//
// Meshes need a block of their own now and then: the arena is only appended
// to, and once full it starts over in new buffers (PlaceInArena), 90 MB in a
// song. With a full band that was one to four minutes apart, 3 or 4 repeated
// frames each time (2026-12-29). So a second pair of buffers is made with the
// fills, and the arena moves between the two.
namespace band3::render::song_memory {

struct Fill {
    // a BC3 texture this wide and high without mips takes edge * edge bytes
    uint32_t edge;
    // that many fill one of SDL's blocks
    uint32_t per_block;
    uint32_t blocks;

    constexpr uint32_t count() const { return per_block * blocks; }
    constexpr uint64_t bytes() const { return uint64_t(edge) * edge * count(); }
};

// 20th Century Boy's first 35 s after its loading made about 95 MB of texture
// arrays over 2 MB and 15 MB of smaller ones, some of it in gaps left
constexpr Fill kFills[] = {{4096, 4, 2}, {1024, 16, 1}};

constexpr double kHoldSeconds = 1.0;

// Whether the `i`th texture of a fill stays through the song. SDL uses up the
// gaps they fit in first, so a new block may start at any `i`; with every
// per_block'th kept, each block that's filled has one, wherever it starts, and
// so does the last, if less than full.
constexpr bool Stays(const Fill& f, uint32_t i) { return i % f.per_block == f.per_block - 1; }

// Whether the arena's buffers a rebuild replaced are its next spare: not when
// it had to grow, since the next one wouldn't fit in them.
constexpr bool KeepAsSpare(uint32_t old_verts, uint32_t old_indices, uint32_t new_verts,
                           uint32_t new_indices) {
    return old_verts >= new_verts && old_indices >= new_indices;
}

enum class Step {
    kNone,
    kTake,      // make the fills
    kSettle,    // wait for the GPU: SDL tidies a block only with no upload to it
                // under way, and band3 uploads each frame, so without this one
                // could wait its turn until well into the song (13.8 s, seen)
    kOpen,      // let go those that don't stay
    kGiveBack,  // let go the rest
};

// What to do after a frame. Not thread-safe.
class Plan {
public:
    // `wanted`: in a song, with the setting on; `ready`: its buffers, which
    // would use the room up, are made; `now` in seconds
    Step Next(bool wanted, bool ready, double now) {
        if (!wanted) {
            const bool had = state_ == State::kFull || state_ == State::kOpened;
            state_ = State::kIdle;
            return had ? Step::kGiveBack : Step::kNone;
        }
        if (state_ == State::kIdle && ready) {
            state_ = State::kFull;
            since_ = now;
            return Step::kTake;
        }
        if (state_ == State::kFull && now - since_ >= kHoldSeconds) {
            state_ = State::kOpened;
            return Step::kOpen;
        }
        if (state_ == State::kFull) return Step::kSettle;
        return Step::kNone;
    }

    // the fills couldn't be made: not tried again this song
    void Failed() { state_ = State::kFailed; }
    // the device went, and the textures with it
    void Reset() { state_ = State::kIdle; }

private:
    enum class State { kIdle, kFull, kOpened, kFailed };
    State state_ = State::kIdle;
    double since_ = 0;
};

}  // namespace band3::render::song_memory
