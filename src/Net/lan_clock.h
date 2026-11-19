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

    // A round trip longer than this isn't a LAN's
    static constexpr int64_t kMaxRoundTripUs = 1000000;

    // Keeps the last kKept; one whose reply came back before its request left, or
    // was sent before it was received, or with a round trip under 0 or over
    // kMaxRoundTripUs, can't be real and is ignored, as is one whose sums don't fit
    // in 64 bits (the host's times are whatever its packet says)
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
// song on both sides jumps to it; after that the correction slews by at most
// max_slew of the time passed, and an error over 50 ms (a stall) jumps again once
// it has lasted jump_hold_ms of the guest's time, the slew working on it meanwhile.
// 0.2% by default (crt_audio.h's kMaxDrift), no hold; a muted LAN guest uses
// kLanGuestSlew, kLanGuestJumpHoldMs and kLanGuestMaxFirstJumpMs.
class Follower {
public:
    static constexpr double kMaxSlew = 0.002;  // ms of correction per ms passed
    // 10 ms a second: stage 0 saw the song clock step 7-11 ms at a time (lost audio
    // blocks, device stalls), which 0.2% takes 3.5-5.5 s to work off; a muted
    // guest's screen moving 1% faster or slower is still unseen
    static constexpr double kLanGuestSlew = 0.01;
    // An audio device stall stands one game's song clock still for 1.3-2 s while
    // the other's runs on: the error passes 50 ms every other frame, and without a
    // hold each pass jumps (15-20 jumps a stall in Task 7's runs), each one moving
    // a muted guest's picture. A host's sample up to 100 ms stale is carried on at
    // rate 1 meanwhile, so a frozen host makes a sawtooth that this outlasts too.
    static constexpr double kLanGuestJumpHoldMs = 150.0;
    static constexpr double kJumpMs = 50.0;

    // The song's first jump is how far apart the two songs started, tens of ms;
    // seconds is another song (the guest was kicked, or the host left), whose
    // clock a muted guest mustn't take
    static constexpr double kLanGuestMaxFirstJumpMs = 2000.0;

    // max_first_jump_ms 0: any first jump is made
    explicit Follower(double max_slew = kMaxSlew, double jump_hold_ms = 0,
                      double max_first_jump_ms = 0)
        : max_slew_(max_slew), jump_hold_ms_(jump_hold_ms), max_first_jump_ms_(max_first_jump_ms) {}

    // guest_now_us is the guest's monotonic clock; offset_us, ClockEstimate's.
    // The host's song time is carried from host.host_us to now at rate 1 while it's
    // playing. While either side isn't playing, or any of the times isn't finite,
    // the correction holds. A first jump over max_first_jump_ms isn't made, nor is
    // anything after it until Reset: the correction stays 0 for the song.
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
    // The first jump this song wouldn't make (target minus own song time, ms), or
    // nullopt
    std::optional<double> RefusedMs() const { return refused_ms_; }
    // A new song; the slew, the hold and the first jump's limit stay
    void Reset() { *this = Follower{max_slew_, jump_hold_ms_, max_first_jump_ms_}; }

private:
    double max_slew_, jump_hold_ms_, max_first_jump_ms_;
    std::optional<double> refused_ms_;
    double correction_ms_ = 0, error_ms_ = 0, worst_ms_ = 0;
    int jumps_ = 0;
    bool following_ = false;  // a jump has been made
    std::optional<int64_t> last_us_;
    // the guest time the error went over kJumpMs and has stayed over since
    std::optional<int64_t> over_since_us_;
};

// The means of a value over whole windows of time (a second by default), as the
// clock channel reports the follower's error: one frame's error is the frame's
// jitter, a second's mean is where the guest sits. A window starts at its first
// sample and closes at the first sample a window's length later, so a gap (a
// pause) closes it with what it had.
class WindowMean {
public:
    explicit WindowMean(int64_t window_us = 1000000) : window_us_(window_us) {}

    void Add(int64_t now_us, double value);
    // The last closed window's mean; nullopt before one closed
    std::optional<double> Last() const { return last_; }
    // The largest closed window's mean either side of 0, as a size; 0 before one
    double WorstAbs() const { return worst_; }
    void Reset() { *this = WindowMean{window_us_}; }

private:
    int64_t window_us_;
    int64_t start_us_ = 0;
    double sum_ = 0;
    int count_ = 0;
    std::optional<double> last_;
    double worst_ = 0;
};

}  // namespace band3::lan
