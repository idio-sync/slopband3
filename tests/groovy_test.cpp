// Checks the CRT output's Groovy_MiSTer client without a MiSTer
// (src/Groovy): packets byte for byte as MiSTer_GroovyRelay's builder_test.go
// and ack_test.go have them, the raster correction and field clock, the field
// each frame carries, the picture's placement, fields and
// flicker filter, the calibration pattern, and the sound's fold, resampling
// and field sizes; and LZ4 round trips the fields.

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <vector>

#include "src/Groovy/crt_audio.h"
#include "src/Groovy/crt_picture.h"
#include "src/Groovy/groovy_protocol.h"
#include "src/ThirdParty/lz4/lz4.h"

using namespace band3::groovy;

namespace {

uint16_t U16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t U32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

Ack AckFor(uint32_t echo, uint16_t vcount_echo, uint32_t fpga_frame, uint16_t fpga_vcount,
           uint8_t status = 0) {
    uint8_t p[13];
    std::memcpy(p, &echo, 4);
    std::memcpy(p + 4, &vcount_echo, 2);
    std::memcpy(p + 6, &fpga_frame, 4);
    std::memcpy(p + 10, &fpga_vcount, 2);
    p[12] = status;
    return *ParseAck(p, 13);
}

}  // namespace

TEST_CASE("INIT, SWITCHRES, BLIT and AUDIO are laid out as the relay's") {
    CHECK(InitPacket(true, kSound48k, 2, kRgb888) == std::array<uint8_t, 5>{2, 1, 3, 2, 0});
    CHECK(InitPacket(false, kSoundOff, 0, kRgb888) == std::array<uint8_t, 5>{2, 0, 0, 0, 0});

    const auto s = SwitchresPacket(kNtsc480i);
    CHECK(s[0] == kSwitchres);
    double pclock;
    std::memcpy(&pclock, &s[1], 8);
    CHECK(pclock == 13.846);
    const uint16_t want[8] = {720, 744, 809, 880, 480, 488, 494, 525};
    for (int i = 0; i < 8; i++) CHECK(U16(&s[9 + 2 * i]) == want[i]);
    CHECK(s[25] == 1);

    uint8_t h[13];
    REQUIRE(BlitHeader(h, 42, 1, 0, std::nullopt) == 8);
    CHECK(h[0] == kBlitFieldVsync);
    CHECK(U32(&h[1]) == 42);
    CHECK(h[5] == 1);
    CHECK(U16(&h[6]) == 0);
    REQUIRE(BlitHeader(h, 44, 0, 0, 120000u) == 12);
    CHECK(U32(&h[8]) == 120000);

    CHECK(AudioHeader(3204) == std::array<uint8_t, 3>{4, 0x84, 0x0c});
}

TEST_CASE("an ACK is 13 bytes, its status bits named") {
    const Ack a = AckFor(42, 100, 50, 120, 0x40);
    CHECK(a.frame_echo == 42);
    CHECK(a.vcount_echo == 100);
    CHECK(a.fpga_frame == 50);
    CHECK(a.fpga_vcount == 120);
    CHECK(a.AudioReady());
    CHECK_FALSE(a.F1());
    CHECK(AckFor(1, 0, 0, 0, 0x20).F1());
    uint8_t short_one[10] = {};
    CHECK_FALSE(ParseAck(short_one, sizeof(short_one)));
}

TEST_CASE("480i runs at 59.94 fields a second") {
    CHECK(kNtsc480i.FieldRate() == doctest::Approx(59.94).epsilon(0.0005));
    CHECK(kNtsc480i.FieldLines() == 240);
    CHECK(kNtsc480i.FieldPeriodNs() == doctest::Approx(16683333).epsilon(0.001));
    CHECK(kNtsc480i.LinePeriodNs() == doctest::Approx(63556).epsilon(0.001));
}

TEST_CASE("the raster correction is the relay's: half the error, at most half a field") {
    // blit 11 (echo) was for frame 10's start; the FPGA is 20 lines past it
    // (in the halved units interlaced): the next tick comes 10 lines sooner
    const int64_t line = kNtsc480i.LinePeriodNs();
    const Ack late = AckFor(11, 0, 10, 40);
    const auto c = RasterCorrectionNs(late, kNtsc480i, 0);
    REQUIRE(c);
    CHECK(*c == -10 * line);
    // an echo already corrected from, or none, moves nothing
    CHECK_FALSE(RasterCorrectionNs(late, kNtsc480i, 11));
    CHECK_FALSE(RasterCorrectionNs(AckFor(0, 0, 10, 40), kNtsc480i, 0));
    // far out: clamped
    const auto far = RasterCorrectionNs(AckFor(11, 0, 30, 0), kNtsc480i, 0);
    REQUIRE(far);
    CHECK(*far == -kNtsc480i.FieldPeriodNs() / 2);
}

TEST_CASE("the field clock ticks on its own timeline") {
    FieldClock c(1000, 100);
    CHECK(c.Next() == 1100);
    c.Fired(1130);  // woke late: the next is still a period after the slot
    CHECK(c.Next() == 1200);
    c.Correct(-7);
    CHECK(c.Next() == 1193);
    c.Fired(1193);
    CHECK(c.Next() == 1293);
    c.Fired(1600);  // more than a period late: starts from now
    CHECK(c.Next() == 1700);
}

TEST_CASE("each frame carries the field it's scanned on") {
    // the core scans frame N on raster field N & 1, in step with fpga_frame:
    // ACKs from before a session's first field and at both sides of a field's
    // edge all say so, wherever the lock puts them
    FieldParity p(0);
    CHECK_FALSE(p.Observe(0, false));
    for (uint32_t f = 1; f <= 40; f++) {
        CHECK(p.Take(f) == (f & 1));
        CHECK_FALSE(p.Observe(f, (f & 1) != 0));
        CHECK_FALSE(p.Observe(f - 1, ((f - 1) & 1) != 0));
    }
    CHECK(p.Flips() == 0);
    // a frame the clock skipped changes nothing: the next is still its own
    CHECK(p.Take(45) == 1);
    CHECK(p.Take(46) == 0);
}

TEST_CASE("the core's field counter restarting moves the fields with it") {
    // a mode change on the MiSTer zeroes its field but not its frame count
    FieldParity p(0);
    CHECK(p.Take(11) == 1);
    CHECK(p.Observe(11, false));
    CHECK(p.Flips() == 1);
    CHECK(p.Take(11) == 0);
    CHECK(p.Take(12) == 1);
    CHECK_FALSE(p.Observe(12, true));
    CHECK(p.Flips() == 1);
}

TEST_CASE("the other field order sends every field to the other lines") {
    FieldParity p(1);
    CHECK(p.Take(1) == 0);
    CHECK(p.Take(2) == 1);
    p.SetWant(0);
    CHECK(p.Take(1) == 1);
}

TEST_CASE("pacing waits after each burst of 32 datagrams, cumulatively") {
    CHECK(PaceDeadlineNs(1, 200) == 0);
    CHECK(PaceDeadlineNs(32, 200) == 32 * kPaceNs);
    CHECK(PaceDeadlineNs(64, 200) == 64 * kPaceNs);
    CHECK(PaceDeadlineNs(64, 64) == 0);  // the last: nothing follows
}

TEST_CASE("the picture rect follows the relay's size and offsets") {
    CHECK(PictureRect({}) == CrtRect{0, 0, 720, 480});
    CHECK(PictureRect({90, 90, 0, 0}) == CrtRect{36, 24, 648, 432});
    // offsets in pixels and field lines; sizes kept to 80..100
    CHECK(PictureRect({100, 100, 10, -5}) == CrtRect{10, -10, 720, 480});
    CHECK(PictureRect({50, 120, 0, 0}) == CrtRect{72, 0, 576, 480});
    // an odd top line is made even, so both fields have the same lines
    CHECK(PictureRect({100, 95, 0, 0}).y % 2 == 0);
}

TEST_CASE("each aspect mode places the 16:9 picture as a 4:3 TV would") {
    const PictureGeometry full;
    // letterbox: 3/4 of the height, centred, on even lines
    const CrtPlacement lb = PlaceCrtPicture(CrtAspect::kLetterbox, full);
    CHECK(lb.dst == CrtRect{0, 60, 720, 360});
    CHECK(lb.src[0] == 0.0f);
    CHECK(lb.src[2] == 1.0f);
    // crop and relayout's own: the middle 3/4 across
    const CrtPlacement crop = PlaceCrtPicture(CrtAspect::kCrop, full);
    CHECK(crop.dst == CrtRect{0, 0, 720, 480});
    CHECK(crop.src[0] == doctest::Approx(0.125));
    CHECK(crop.src[2] == doctest::Approx(0.875));
    const CrtPlacement relayout = PlaceCrtPicture(CrtAspect::kRelayout, full);
    CHECK(relayout.dst == crop.dst);
    CHECK(relayout.src[0] == doctest::Approx(0.125));
    // relayout of the title: a little more of the picture across
    const CrtPlacement title =
        PlaceCrtPicture(CrtAspect::kRelayout, full, 1280, 720, kCrtHeight, 1.404);
    CHECK(title.dst == crop.dst);
    CHECK(title.src[0] == doctest::Approx((1 - 1.404 / (16.0 / 9)) / 2));
    // anamorphic fills it
    const CrtPlacement ana = PlaceCrtPicture(CrtAspect::kAnamorphic, full);
    CHECK(ana.dst == CrtRect{0, 0, 720, 480});
    CHECK(ana.src[0] == 0.0f);
    // a 21:9 window (native_fill_window): letterbox shows its 16:9 middle
    const CrtPlacement wide = PlaceCrtPicture(CrtAspect::kLetterbox, full, 2520, 1080);
    CHECK(wide.src[0] == doctest::Approx((1 - (16.0 / 9) / (2520.0 / 1080)) / 2));
    CHECK(wide.src[1] == 0.0f);
}

TEST_CASE("a field takes alternate lines, B G R, filtered with its neighbours") {
    std::vector<uint32_t> rgba(size_t(kCrtWidth) * kCrtHeight);
    // line y's red is y % 256, green 10, blue 20
    for (uint32_t y = 0; y < kCrtHeight; y++)
        for (uint32_t x = 0; x < kCrtWidth; x++)
            rgba[size_t(y) * kCrtWidth + x] = 0xff000000u | 20u << 16 | 10u << 8 | (y % 256);
    std::vector<uint8_t> bgr;
    PackField(rgba.data(), 0, FlickerFilter::kOff, bgr);
    REQUIRE(bgr.size() == size_t(kCrtWidth) * 240 * 3);
    CHECK(bgr[0] == 20);  // B
    CHECK(bgr[1] == 10);  // G
    CHECK(bgr[2] == 0);   // R of line 0
    CHECK(bgr[size_t(kCrtWidth) * 3 * 5 + 2] == 10);  // field line 5 is line 10
    PackField(rgba.data(), 1, FlickerFilter::kOff, bgr);
    CHECK(bgr[2] == 1);  // field 1 starts at line 1
    // light, 1-6-1: line 11 is (10 + 6 * 11 + 12) / 8 = 11; a lone bright
    // line spreads an eighth to each side
    PackField(rgba.data(), 1, FlickerFilter::kLight, bgr);
    CHECK(bgr[size_t(kCrtWidth) * 3 * 5 + 2] == 11);
    std::vector<uint32_t> line(size_t(kCrtWidth) * kCrtHeight, 0xff000000u);
    for (uint32_t x = 0; x < kCrtWidth; x++) line[size_t(100) * kCrtWidth + x] = 0xff0000ffu;
    PackField(line.data(), 0, FlickerFilter::kLight, bgr);
    CHECK(bgr[size_t(kCrtWidth) * 3 * 50 + 2] == 191);  // line 100: 6/8 of 255
    PackField(line.data(), 1, FlickerFilter::kLight, bgr);
    CHECK(bgr[size_t(kCrtWidth) * 3 * 49 + 2] == 32);   // line 99: 1/8
    CHECK(bgr[size_t(kCrtWidth) * 3 * 50 + 2] == 32);   // line 101
    PackField(line.data(), 0, FlickerFilter::kFull, bgr);
    CHECK(bgr[size_t(kCrtWidth) * 3 * 50 + 2] == 128);  // 1-2-1: half
}

TEST_CASE("fields round-trip through LZ4 as the core decodes them") {
    std::vector<uint32_t> rgba;
    CalibrationPattern({}, rgba);
    std::vector<uint8_t> bgr;
    PackField(rgba.data(), 0, FlickerFilter::kLight, bgr);
    std::vector<char> packed(size_t(LZ4_compressBound(int(bgr.size()))));
    const int n = LZ4_compress_default(reinterpret_cast<const char*>(bgr.data()), packed.data(),
                                       int(bgr.size()), int(packed.size()));
    REQUIRE(n > 0);
    CHECK(size_t(n) < bgr.size() / 4);  // the pattern is mostly black
    std::vector<uint8_t> back(bgr.size());
    CHECK(LZ4_decompress_safe(packed.data(), reinterpret_cast<char*>(back.data()), n,
                              int(back.size())) == int(bgr.size()));
    CHECK(back == bgr);
}

TEST_CASE("the calibration pattern has its border and safe areas where the relay's are") {
    std::vector<uint32_t> rgba;
    CalibrationPattern({}, rgba);
    REQUIRE(rgba.size() == size_t(kCrtWidth) * kCrtHeight);
    const uint32_t white = 0xff000000u | 235u << 16 | 235u << 8 | 235u;
    CHECK(rgba[0] == white);                             // the border's corner
    CHECK(rgba[size_t(240) * kCrtWidth + 360] == white);  // the centre cross
    // 95%: yellow, 2.5% in; 90%: cyan, 5% in
    const uint32_t yellow = 0xff000000u | 0u << 16 | 200u << 8 | 235u;
    const uint32_t cyan = 0xff000000u | 235u << 16 | 200u << 8 | 0u;
    CHECK(rgba[size_t(240 + 7) * kCrtWidth + 18] == yellow);
    CHECK(rgba[size_t(240 + 7) * kCrtWidth + 36] == cyan);
    // shrunk to 90%: the border moves in with it
    CalibrationPattern({90, 90, 0, 0}, rgba);
    CHECK(rgba[0] == 0xff000000u);
    CHECK(rgba[size_t(24) * kCrtWidth + 36] == white);
}

TEST_CASE("the 5.1 mix folds to stereo with the SDK's weights") {
    // one block: FL 0.5, FR -0.5, C 0.2, LFE 1, BL 0.1, BR 0
    std::vector<uint8_t> block(size_t(kMixChannels) * kMixFrames * 4);
    const float v[6] = {0.5f, -0.5f, 0.2f, 1.0f, 0.1f, 0.0f};
    for (int c = 0; c < kMixChannels; c++) {
        uint32_t u;
        std::memcpy(&u, &v[c], 4);
        for (int i = 0; i < kMixFrames; i++) {
            uint8_t* p = &block[(size_t(c) * kMixFrames + i) * 4];
            p[0] = uint8_t(u >> 24), p[1] = uint8_t(u >> 16), p[2] = uint8_t(u >> 8), p[3] = uint8_t(u);
        }
    }
    std::vector<float> out;
    FoldBlock(block.data(), Fold{}, out);
    REQUIRE(out.size() == size_t(kMixFrames) * 2);
    const Fold f;
    CHECK(out[0] == doctest::Approx((0.5f + f.center * 0.2f + f.surround * 0.1f) * f.scale));
    CHECK(out[1] == doctest::Approx((-0.5f + f.center * 0.2f) * f.scale));
}

TEST_CASE("59.94 fields carry 800 or 801 frames, 48000 a second") {
    double carry = 0;
    size_t total = 0;
    for (int i = 0; i < 5994; i++) {
        const size_t n = FieldFrames(kNtsc480i.FieldRate(), carry);
        CHECK((n == 800 || n == 801));
        total += n;
    }
    CHECK(double(total) == doctest::Approx(48000.0 * 5994 / kNtsc480i.FieldRate()).epsilon(1e-6));
}

TEST_CASE("the sound resamples to stay near its target, within 0.2%") {
    CrtAudio a;
    std::vector<float> tone(4000 * 2);
    for (size_t i = 0; i < tone.size() / 2; i++)
        tone[2 * i] = tone[2 * i + 1] = 0.5f * std::sin(double(i) * 0.05);
    std::vector<uint8_t> pcm;
    // the PC's device a little fast: 801 frames in for each 800 out
    for (int field = 0; field < 3000; field++) {
        a.Push(tone.data(), 801);
        a.Take(800, pcm);
        CHECK(pcm.size() == 800 * 4);
    }
    CHECK(a.Ratio() > 1.0);
    CHECK(a.Ratio() <= 1.0 + CrtAudio::kMaxDrift + 1e-9);
    // it settles rather than growing without end
    CHECK(a.Kept() < CrtAudio::kTarget + CrtAudio::kFullSwing);
    CHECK(a.Dropped() == 0);
    // and runs dry as silence, counted
    CrtAudio dry;
    dry.Take(800, pcm);
    CHECK(dry.Underruns() == 1);
    CHECK(pcm[0] == 0);
}

TEST_CASE("PAL is the relay's 576i at 50 fields a second") {
    CHECK(kPal576i.FieldRate() == doctest::Approx(50.0));
    CHECK(kPal576i.FieldLines() == 288);
    const auto s = SwitchresPacket(kPal576i);
    double pclock;
    std::memcpy(&pclock, &s[1], 8);
    CHECK(pclock == 13.5);
    const uint16_t want[8] = {720, 732, 795, 864, 576, 580, 585, 625};
    for (int i = 0; i < 8; i++) CHECK(U16(&s[9 + 2 * i]) == want[i]);
    CrtVideo v = CrtVideo::kNtsc;
    CHECK(ParseCrtVideo("pal", v));
    CHECK(v == CrtVideo::kPal);
    CHECK(&ModelineOf(v) == &kPal576i);
    CHECK(ParseCrtVideo("ntsc", v));
    CHECK(&ModelineOf(v) == &kNtsc480i);
    CHECK_FALSE(ParseCrtVideo("secam", v));
    // 50 fields carry 960 frames of 48 kHz sound each
    double carry = 0;
    CHECK(FieldFrames(kPal576i.FieldRate(), carry) == 960);
}

TEST_CASE("a PAL picture is 720 x 576: its letterbox, fields and pattern") {
    const CrtPlacement lb =
        PlaceCrtPicture(CrtAspect::kLetterbox, {}, 1280, 720, kCrtHeightPal);
    CHECK(lb.dst == CrtRect{0, 72, 720, 432});
    std::vector<uint32_t> rgba;
    CalibrationPattern({}, rgba, kCrtHeightPal);
    REQUIRE(rgba.size() == size_t(kCrtWidth) * kCrtHeightPal);
    std::vector<uint8_t> bgr;
    PackField(rgba.data(), 1, FlickerFilter::kLight, bgr, kCrtHeightPal);
    CHECK(bgr.size() == size_t(kCrtWidth) * 288 * 3);
    // the pattern's border along the bottom line, now 575
    const uint32_t white = 0xff000000u | 235u << 16 | 235u << 8 | 235u;
    CHECK(rgba[size_t(575) * kCrtWidth + 360] == white);
}
