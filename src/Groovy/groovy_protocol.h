#pragma once

// Groovy_MiSTer's UDP protocol (github.com/psakhis/Groovy_MiSTer), as the
// user's own client, MiSTer_GroovyRelay (internal/groovy, internal/groovynet,
// internal/dataplane), speaks it: packets, the MiSTer's ACK, the field clock
// locked to its raster, and the field it scans each frame on. No sockets or
// threads here (groovy_sender.cpp has those), so it's unit-tested.
//
// A session: INIT (the one command answered, an ACK within 60 ms, 3 tries),
// SWITCHRES with the modeline, then a BLIT_FIELD_VSYNC per field (a header,
// then the field's bytes in bare 1472-byte datagrams), AUDIO when the ACK's
// audio bit asks for it, GET_STATUS after 2 s of nothing sent, CLOSE at the
// end. Every blit is answered with an ACK. With LZ4 on (INIT byte 1), every
// blit must be LZ4: the core reads the 8- and 9-byte headers as a compressed
// blit of size 0 (the relay's builder.go), so a missed field is never a
// "duplicate" header, only no blit (the core keeps showing what it has).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace band3::groovy {

inline constexpr uint16_t kPort = 32100;
// MTU 1500 less IP's 20 and UDP's 8
inline constexpr size_t kMaxDatagram = 1472;
// after a blit bigger than this, the next waits kCongestionWaitNs from the
// start of its payload (the relay's sender.go, after MiSTerCast)
inline constexpr size_t kCongestionBytes = 500000;
inline constexpr int64_t kCongestionWaitNs = 11'000'000;
// the relay paces a payload's datagrams at one per 20 us on average, in
// bursts of 32 (pacer.go)
inline constexpr int64_t kPaceNs = 20'000;
inline constexpr int kPaceBatch = 32;
// INIT's wait for its ACK, and its tries
inline constexpr int64_t kInitAckNs = 60'000'000;
inline constexpr int kInitTries = 3;
// GET_STATUS when nothing was sent for this long
inline constexpr int64_t kKeepaliveNs = 2'000'000'000;

enum Command : uint8_t {
    kClose = 1,
    kInit = 2,
    kSwitchres = 3,
    kAudio = 4,
    kGetStatus = 5,
    kBlitFieldVsync = 7,
    kGetVersion = 8,
};

// INIT's sound rate byte
inline constexpr uint8_t kSoundOff = 0, kSound48k = 3;
// INIT's RGB mode byte: 3 bytes a pixel, B G R (the relay's ffmpeg bgr24)
inline constexpr uint8_t kRgb888 = 0;

struct Modeline {
    double pclock_mhz = 0;
    uint16_t h_active = 0, h_begin = 0, h_end = 0, h_total = 0;
    // the whole frame's lines, also when interlaced (each field has half)
    uint16_t v_active = 0, v_begin = 0, v_end = 0, v_total = 0;
    uint8_t interlace = 0;

    bool Interlaced() const { return interlace != 0; }
    uint32_t FieldLines() const { return Interlaced() ? v_active / 2u : v_active; }
    // blits a second: the frame rate, twice that interlaced (one field a blit)
    double FieldRate() const {
        if (pclock_mhz <= 0 || !h_total || !v_total) return 0;
        const double rate = pclock_mhz * 1e6 / (double(h_total) * double(v_total));
        return Interlaced() ? rate * 2 : rate;
    }
    int64_t FieldPeriodNs() const {
        const double rate = FieldRate();
        return rate > 0 ? int64_t(1e9 / rate + 0.5) : 0;
    }
    int64_t LinePeriodNs() const {
        return pclock_mhz > 0 ? int64_t(double(h_total) / (pclock_mhz * 1e6) * 1e9) : 0;
    }
};

// The relay's NTSC 480i60 (builder.go, as MiSTerCast and Mistglow's
// modelines.dat): 59.94 fields a second, 720 x 240 a field
inline constexpr Modeline kNtsc480i{13.846, 720, 744, 809, 880, 480, 488, 494, 525, 1};
// and its PAL 576i50: 50 fields a second, 720 x 288 a field
inline constexpr Modeline kPal576i{13.5, 720, 732, 795, 864, 576, 580, 585, 625, 1};

// crt_video: the CRT's video standard
enum class CrtVideo : uint8_t { kNtsc, kPal };
// "ntsc", "pal"; false for anything else
inline bool ParseCrtVideo(const char* text, CrtVideo& out) {
    if (!text) return false;
    const std::string_view t(text);
    if (t == "ntsc") out = CrtVideo::kNtsc;
    else if (t == "pal") out = CrtVideo::kPal;
    else return false;
    return true;
}
inline const Modeline& ModelineOf(CrtVideo v) {
    return v == CrtVideo::kPal ? kPal576i : kNtsc480i;
}

std::array<uint8_t, 5> InitPacket(bool lz4, uint8_t sound_rate, uint8_t sound_channels,
                                  uint8_t rgb_mode);
// 26 bytes: pclock as a little-endian float64, the eight timings as u16, then
// interlace
std::array<uint8_t, 26> SwitchresPacket(const Modeline& m);
// BLIT_FIELD_VSYNC's header into `out` (13 bytes room): [7, frame u32, field,
// vsync u16], then with `lz4_size` its u32 (12 bytes) else raw (8). Returns
// its length.
size_t BlitHeader(uint8_t* out, uint32_t frame, uint8_t field, uint16_t vsync,
                  std::optional<uint32_t> lz4_size);
std::array<uint8_t, 3> AudioHeader(uint16_t bytes);

// The MiSTer's 13-byte reply to INIT, GET_STATUS and each blit
struct Ack {
    uint32_t frame_echo = 0;    // the last blit's frame, 0 for INIT and GET_STATUS
    uint16_t vcount_echo = 0;   // its vsync line
    uint32_t fpga_frame = 0;    // the frame (field, interlaced) scanned now
    uint16_t fpga_vcount = 0;   // and the line
    uint8_t status = 0;
    bool VramReady() const { return status & 0x01; }
    bool Synced() const { return status & 0x04; }
    bool Frameskip() const { return status & 0x08; }
    bool Vblank() const { return status & 0x10; }
    bool F1() const { return status & 0x20; }      // the field scanned now
    bool AudioReady() const { return status & 0x40; }  // wants AUDIO
};
std::optional<Ack> ParseAck(const uint8_t* data, size_t size);

// The relay's raster correction (plane.go's rasterCorrection, after
// MiSTerCast): how far the field clock's next tick should move so blits keep
// the lead they had, half the measured error, clamped to half a field. Only
// for an ACK echoing a blit newer than `last_echo` (the one last corrected
// from).
std::optional<int64_t> RasterCorrectionNs(const Ack& a, const Modeline& m, uint32_t last_echo);

// Ticks on an absolute timeline in steady-clock ns, each at its slot's
// scheduled time, never the thread's wake time (plane.go's fieldClock): timer
// lateness doesn't add up, and a wake more than a period late starts again
// from now (the MiSTer already repeated what it missed).
class FieldClock {
 public:
    FieldClock() = default;
    FieldClock(int64_t start_ns, int64_t period_ns)
        : period_(period_ns), slot_(start_ns), next_(start_ns + period_ns) {}
    int64_t Next() const { return next_; }
    int64_t Period() const { return period_; }
    // the tick due at Next() fired at `now`
    void Fired(int64_t now) {
        slot_ = next_;
        if (now - slot_ > period_) slot_ = now;
        next_ = slot_ + period_;
    }
    // the next tick moved by `correction` (the latest in a slot wins)
    void Correct(int64_t correction) { next_ = slot_ + period_ + correction; }

 private:
    int64_t period_ = 0, slot_ = 0, next_ = 0;
};

// Which field each blit carries. The core scans frame N on the raster field
// its frame count says: F1 is fpga_frame & 1 from INIT on, and field 1 is the
// picture's odd rows on the raster's odd lines. Raw hides a wrong field (the
// core reads its field buffers by frame number, so it only shows a field
// late), but LZ4 scans the blit's own pixels as they're decoded, so a wrong
// field puts every row on the line next to its own. So a frame's field comes
// from its number, never from when an ACK landed: the lock puts ACKs on a
// field's edge, either side of it. Each ACK's frame and field are read
// together, and only tell if the core's field counter restarted, which a mode
// change on the MiSTer does without zeroing its frame count. `want` 1 (the
// field order setting) sends every field to the other lines.
class FieldParity {
 public:
    explicit FieldParity(uint8_t want = 0) : want_(want & 1) {}
    void SetWant(uint8_t want) { want_ = want & 1; }
    // the field frame `frame` carries (and its rows of the picture)
    uint8_t Take(uint32_t frame) const;
    // an ACK's fpga_frame and F1; true if the fields had to move
    bool Observe(uint32_t fpga_frame, bool f1);
    uint64_t Flips() const { return flips_; }

 private:
    uint8_t want_ = 0;
    uint8_t raster_ = 0;  // fpga_frame ^ F1
    uint64_t flips_ = 0;
};

// What a datagram payload of `bytes` waits before datagram `sent` (1-based)
// of `total`, from its first's start: the pacing deadline after each batch,
// else none (pacer.go). 0: send it now.
inline int64_t PaceDeadlineNs(int sent, int total) {
    if (sent <= 0 || sent >= total || sent % kPaceBatch != 0) return 0;
    return int64_t(sent) * kPaceNs;
}

}  // namespace band3::groovy
