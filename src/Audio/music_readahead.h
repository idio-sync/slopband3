#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Reads a song's audio ahead of the game (music_read_ahead).
//
// The game streams a song's mogg from disk as it plays, and its file reads
// block: Synth::Poll -> VorbisReader::Poll -> File::ReadAsync ends in
// NtReadFile on the game's main thread, which answers once the bytes are
// there. A song already in the system's file cache takes microseconds. One
// that isn't goes to the drive, a block every second or so, and an NVMe drive
// left alone that long goes into its low-power state: the read that wakes it
// took 34 ms on a Steam Deck (2026-12-30, 1 ms otherwise), and the game's
// frame with it: 50 ms in place of 17, seen as a hitch. It's worst with a song
// partly in the cache, as the drive sleeps while the game plays through what's
// there (7 to 10 such frames in two songs; none reading ahead).
//
// So each read the music's reader makes is noted, and a thread of band3's
// reads the megabytes after it, through a handle of its own, into the
// system's file cache; the bytes are thrown away. The game's own reads are as
// they were, and find them there.

namespace band3::audio {

// Which bytes to read next, from the reads the game makes. A file read from
// one place to the next is a stream; the first of a stream's reads ask for
// little, as it may be something else's (a block of another file in the same
// archive), and a long one for up to kMostAhead.
class ReadAheadPlan {
public:
    static constexpr uint64_t kMostAhead = 4 << 20;
    // a stream's reads may leave out a block the game already has, or start a
    // little back
    static constexpr uint64_t kSkip = 1 << 20, kBack = 256 << 10;
    // A stream left alone this long (a pause, the menus, the next song where
    // the last one's reads ahead went past its end) is read ahead of again:
    // the system may have let go of what was ready. If not, that costs a copy.
    static constexpr double kStaleSeconds = 5;

    struct Range {
        uint64_t begin = 0, end = 0;
        bool operator==(const Range&) const = default;
    };

    // The game reads `size` bytes of `file` at `offset`, at `seconds` on a
    // steady clock: the bytes to have ready next, if any. They are taken as
    // read from then on.
    std::optional<Range> Read(std::string_view file, uint64_t offset, uint64_t size,
                              double seconds) {
        if (!size) return std::nullopt;
        const uint64_t end = offset + size;
        now_++;
        Stream* s = nullptr;
        for (Stream& have : streams_)
            if (have.used && have.file == file && offset + kBack >= have.end &&
                offset <= have.end + kSkip)
                s = &have;
        if (!s) {
            s = &*std::min_element(streams_.begin(), streams_.end(),
                                   [](const Stream& a, const Stream& b) { return a.used < b.used; });
            *s = Stream{.file = std::string(file), .end = end, .ready = end, .run = size, .used = now_,
                        .seconds = seconds};
            return std::nullopt;
        }
        s->used = now_;
        s->run += size;
        s->end = std::max(s->end, end);
        if (seconds - s->seconds > kStaleSeconds) s->ready = s->end;
        s->seconds = seconds;
        s->ready = std::max(s->ready, s->end);
        const uint64_t ahead = std::min(kMostAhead, s->run * 2);
        if (s->ready - s->end > ahead / 2) return std::nullopt;
        const Range want{s->ready, s->end + ahead};
        s->ready = want.end;
        return want;
    }

private:
    struct Stream {
        std::string file;
        uint64_t end = 0;    // where the game's last read ended
        uint64_t ready = 0;  // read ahead up to here
        uint64_t run = 0;    // bytes read one after another
        uint64_t used = 0;   // by now_, 0 never
        double seconds = 0;  // when last read
    };
    std::array<Stream, 4> streams_;
    uint64_t now_ = 0;
};

// at shutdown, while the title's files can still be read: ends the thread
void StopMusicReadAhead();

}  // namespace band3::audio
