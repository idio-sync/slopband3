#pragma once
#include <atomic>
#include <bit>
#include <cstdint>

// The game's envelope generator deleted while XAudio2 still holds it
// (src/Hooks/voice_gc.cpp).
//
// Every voice RB3 plays has one effect, an EnvelopeGenerator (an ATG
// CSampleXAPOBase), made with `new` and handed to CreateSourceVoice. XAudio2
// holds two references to it (its IXAPO and its IXAPOParameters), so a
// playing voice's generator has a count of 3. When a voice is done,
// Voice::dispose passes it to the voice thread (StartVoiceThreadEntry), which
// calls DestroyVoice and then deletes the generator outright, through its
// deleting destructor, whatever its count.
//
// DestroyVoice puts the voice's filters on the engine's pending queue and then
// drains the queue (CX2Engine::DestroyPendingFilters), whose filter destructor
// calls the effect's UnlockForProcess and then releases both references.
// Usually that happens inside DestroyVoice, so the delete finds a count of 1.
// But XAudio2 calls on other threads drain the same queue: when the game's
// thread takes the filter first (as the menu music's stream is destroyed,
// MetaMusic::Poll), DestroyVoice returns with the queue empty and the voice
// thread deletes the generator while the game's thread is still to call it.
// The 148-byte pool block keeps the pool's free-list link where the vtable
// was, so the call goes to a heap address: "Call to invalid or unregistered
// function" in LEAPCORE::CBaseSWFilter's destructor, and band3 aborts. Seen
// once in about ten runs of tests/game/quit_button.b3t; every run crashed with
// the voice thread held back 30 ms before it drains the queue.
//
// So a delete while another reference is held drops the game's reference
// instead, and the effect is freed by the last Release, XAudio2's, as COM
// intends. A delete with only the game's reference left frees it as before.

namespace band3::voice_gc {

// CXAPOBase's m_cRef: the reference count, 1 from its constructor
constexpr uint32_t kRefCount = 28;
// the deleting destructor's flags: bit 0 frees the memory
constexpr uint32_t kDeleteMemory = 1;

// What the envelope generator's deleting destructor does with this call.
enum class Delete {
    kRun,      // the game's destructor, as it is
    kRelease,  // only one reference dropped: someone else still holds it
};

// refs: its reference count now
constexpr Delete Decide(uint32_t flags, uint32_t refs) {
    return (flags & kDeleteMemory) && refs > 1 ? Delete::kRelease : Delete::kRun;
}

// Drops one reference from the big-endian count at `word` (guest memory) if
// the delete is to become a release, atomically against the guest's own
// AddRef and Release (lwarx/stwcx., recompiled as a compare-and-swap of the
// word); returns what to do. When the count reaches 1 meanwhile (XAudio2's
// Release got in first), the destructor runs.
inline Delete DropReference(uint32_t* word, uint32_t flags) {
    static_assert(std::endian::native == std::endian::little);
    std::atomic_ref<uint32_t> count(*word);
    uint32_t seen = count.load();
    for (;;) {
        const uint32_t refs = std::byteswap(seen);
        if (Decide(flags, refs) == Delete::kRun) return Delete::kRun;
        if (count.compare_exchange_weak(seen, std::byteswap(refs - 1))) return Delete::kRelease;
    }
}

}  // namespace band3::voice_gc
