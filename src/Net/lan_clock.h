#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// LAN Play's stage 2: a muted LAN guest whose players listen to the host's speakers
// runs its song at the host's song time, as heard. ClockEstimate turns the clock
// channel's timestamped exchanges into the host's clock as seen from the guest;
// Follower turns that and the host's song time into a correction to the guest's own
// song time. Pure logic, no sockets or game; the clock channel and the hook that
// applies the correction are elsewhere.
namespace band3::lan {

// One exchange, NTP-style, each time on its own side's monotonic clock in µs:
// t0 the guest sent it, t1 the host received it, t2 the host replied, t3 the guest
// received the reply.
struct ClockSample {
    int64_t t0, t1, t2, t3;
};

// The host's clock minus the guest's. A sample's offset is off by half the
// difference between its two legs' delays, so only the quarter of the kept samples
// with the shortest round trips count: a delay on one leg (a busy host, Wi-Fi
// retrying) lengthens the round trip too, which puts that sample out.
class ClockEstimate {
public:
    static constexpr size_t kKept = 32;
    static constexpr size_t kMinSamples = 4;

    // Keeps the last kKept; one whose reply came back before its request left, or
    // was sent before it was received, can't be real and is ignored
    void Add(const ClockSample&);
    // Host minus guest, µs: the median of the shortest-round-trip quarter.
    // nullopt under kMinSamples.
    std::optional<int64_t> OffsetUs() const;
    // The same quarter's median round trip (time on the wire, the host's reply
    // time taken out), µs
    std::optional<int64_t> RoundTripUs() const;

private:
    struct Kept {
        int64_t offset_us, round_trip_us;
    };
    // the shortest-round-trip quarter, by round trip; empty under kMinSamples
    std::vector<Kept> Best() const;

    std::vector<Kept> samples_;  // a ring of kKept, next_ the oldest once full
    size_t next_ = 0;
};

// The host's song time at a host instant, as the clock channel carries it
struct HostSongTime {
    int64_t host_us;      // host's monotonic clock
    double song_ms;
    bool playing;         // a song is running (not paused, not between songs)
    double audio_lag_ms;  // the host's audio calibration
};

// Keeps a guest's song time on the host's, as heard: a player hears song time minus
// the audio lag of the PC making the sound, so the guest runs at
//   host song time - host audio lag + own audio lag
// which keeps the guest's own screen calibration true. The first update with a
// song on both sides jumps to it; after that the correction slews by at most 0.2%
// of the time passed (crt_audio.h's kMaxDrift), and an error over 50 ms (a stall)
// jumps again.
class Follower {
public:
    static constexpr double kMaxSlew = 0.002;  // ms of correction per ms passed
    static constexpr double kJumpMs = 50.0;

    // guest_now_us is the guest's monotonic clock; offset_us, ClockEstimate's.
    // The host's song time is carried from host.host_us to now at rate 1 while it's
    // playing. While either side isn't playing, the correction holds.
    // Returns the correction in ms to add to the guest's song time.
    double Update(int64_t guest_now_us, double guest_song_ms, bool guest_playing,
                  const HostSongTime& host, int64_t offset_us, double own_audio_lag_ms);
    // Own (corrected) song time minus the target at the last update that followed;
    // 0 before one
    double ErrorMs() const { return error_ms_; }
    // Since Reset: the largest error the guest ran with, before an update put it
    // right (the start's skew, before the first jump, left out), in ms
    double WorstErrorMs() const { return worst_ms_; }
    int Jumps() const { return jumps_; }
    // A new song
    void Reset() { *this = Follower{}; }

private:
    double correction_ms_ = 0, error_ms_ = 0, worst_ms_ = 0;
    int jumps_ = 0;
    bool following_ = false;  // a jump has been made
    std::optional<int64_t> last_us_;
};

}  // namespace band3::lan
