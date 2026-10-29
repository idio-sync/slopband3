#include "groovy_protocol.h"

#include <algorithm>
#include <cstring>

namespace band3::groovy {

namespace {

void Put16(uint8_t* p, uint16_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
}
void Put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (8 * i));
}
uint16_t Get16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t Get32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

}  // namespace

std::array<uint8_t, 5> InitPacket(bool lz4, uint8_t sound_rate, uint8_t sound_channels,
                                  uint8_t rgb_mode) {
    return {kInit, uint8_t(lz4 ? 1 : 0), sound_rate, sound_channels, rgb_mode};
}

std::array<uint8_t, 26> SwitchresPacket(const Modeline& m) {
    std::array<uint8_t, 26> p{};
    p[0] = kSwitchres;
    uint64_t bits;
    std::memcpy(&bits, &m.pclock_mhz, sizeof(bits));
    for (int i = 0; i < 8; i++) p[1 + i] = uint8_t(bits >> (8 * i));
    const uint16_t t[8] = {m.h_active, m.h_begin, m.h_end, m.h_total,
                           m.v_active, m.v_begin, m.v_end, m.v_total};
    for (int i = 0; i < 8; i++) Put16(&p[9 + 2 * i], t[i]);
    p[25] = m.interlace;
    return p;
}

size_t BlitHeader(uint8_t* out, uint32_t frame, uint8_t field, uint16_t vsync,
                  std::optional<uint32_t> lz4_size) {
    out[0] = kBlitFieldVsync;
    Put32(&out[1], frame);
    out[5] = field;
    Put16(&out[6], vsync);
    if (!lz4_size) return 8;
    Put32(&out[8], *lz4_size);
    return 12;
}

std::array<uint8_t, 3> AudioHeader(uint16_t bytes) {
    return {kAudio, uint8_t(bytes), uint8_t(bytes >> 8)};
}

std::optional<Ack> ParseAck(const uint8_t* data, size_t size) {
    if (size != 13) return std::nullopt;
    Ack a;
    a.frame_echo = Get32(data);
    a.vcount_echo = Get16(data + 4);
    a.fpga_frame = Get32(data + 6);
    a.fpga_vcount = Get16(data + 10);
    a.status = data[12];
    return a;
}

std::optional<int64_t> RasterCorrectionNs(const Ack& a, const Modeline& m, uint32_t last_echo) {
    const int64_t line = m.LinePeriodNs();
    if (line <= 0 || a.frame_echo == 0 || a.frame_echo == last_echo || !m.v_total)
        return std::nullopt;
    uint64_t sent = uint64_t(a.frame_echo - 1) * m.v_total + a.vcount_echo;
    uint64_t scanned = uint64_t(a.fpga_frame) * m.v_total + a.fpga_vcount;
    if (m.Interlaced()) {
        sent >>= 1;
        scanned >>= 1;
    }
    // half the measured error, as the upstream sender applies it
    const int64_t lines = (int64_t(sent) - int64_t(scanned)) / 2;
    const int64_t half = m.FieldPeriodNs() / 2;
    return std::clamp(lines * line, -half, half);
}

uint8_t FieldParity::Take(uint32_t frame) {
    const uint8_t field = next_;
    Sent& s = sent_[frame % kHistory];
    s.frame = frame;
    s.field = field;
    s.ok = true;
    next_ ^= 1;
    return field;
}

bool FieldParity::Observe(uint32_t frame, bool f1) {
    const Sent& s = sent_[frame % kHistory];
    if (!s.ok || s.frame != frame) return false;
    const uint8_t relation = uint8_t(s.field ^ (f1 ? 1 : 0));
    if (relation == want_) {
        against_ = 0;
        return false;
    }
    if (++against_ < kLockSamples) return false;
    // every blit since has the wrong field: the next takes the other one
    next_ ^= 1;
    against_ = 0;
    flips_++;
    // what was sent before the flip can't be judged against the new
    // alternation
    for (Sent& old : sent_) old.ok = false;
    return true;
}

}  // namespace band3::groovy
