// Checks the music visualizer's pure parts: when a venue becomes a visualizer
// venue (src/Video/video_venue.h), a song's channels from its songs.dta
// (src/Content/song_dta.h) and each part's loudness from them
// (visualizer_audio.h), its beats, sections and notes from its MIDI file
// (visualizer_song.h), its colours from its album art (visualizer_palette.h),
// the lyrics' text (visualizer_text.h) and the looks themselves
// (visualizer_styles.h).

#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>
#include "src/Content/song_dta.h"
#include "src/Video/milkdrop_presets.h"
#include "src/Video/mogg.h"
#include "src/Video/video_decoder.h"
#include "src/Video/video_venue.h"
#include "src/Video/visualizer_audio.h"
#include "src/Video/visualizer_palette.h"
#include "src/Video/visualizer_song.h"
#include "src/Video/visualizer_styles.h"
#include "src/Video/visualizer_text.h"

using namespace band3::visualizer;
using band3::lyrics::MidiEvent;
using band3::lyrics::MidiFile;
using band3::lyrics::MidiTrack;
namespace lyrics = band3::lyrics;

namespace {

std::vector<uint8_t> ReadBytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

MidiEvent On(uint32_t tick, uint8_t note) {
    MidiEvent e;
    e.tick = tick;
    e.kind = MidiEvent::Kind::kNoteOn;
    e.note = note;
    return e;
}
MidiEvent Text(uint32_t tick, std::string text) {
    MidiEvent e;
    e.tick = tick;
    e.kind = MidiEvent::Kind::kText;
    e.text = std::move(text);
    return e;
}

// 120 bpm (half a second a beat), four bars of 4/4 on the BEAT track, two
// sections, a few drum, guitar and bass notes
MidiFile TestMidi() {
    MidiFile midi;
    midi.ticks_per_quarter = 480;
    MidiTrack tempo;
    MidiEvent t;
    t.kind = MidiEvent::Kind::kTempo;
    t.us_per_quarter = 500000;
    tempo.events.push_back(t);
    midi.tracks.push_back(tempo);
    MidiTrack beat;
    beat.name = "BEAT";
    for (uint32_t b = 0; b < 16; b++) beat.events.push_back(On(b * 480, b % 4 == 0 ? 12 : 13));
    midi.tracks.push_back(beat);
    MidiTrack events;
    events.name = "EVENTS";
    events.events.push_back(Text(0, "[music_start]"));
    events.events.push_back(Text(1920, "[prc_verse_1]"));
    events.events.push_back(Text(5760, "[section chorus_2a]"));
    midi.tracks.push_back(events);
    MidiTrack drums;
    drums.name = "PART DRUMS";
    for (uint32_t b = 0; b < 8; b++) {
        drums.events.push_back(On(b * 480, b % 2 ? 97 : 96));
        drums.events.push_back(On(b * 480, 98));  // a cymbal with it: one chord
        drums.events.push_back(On(b * 480, 60));  // Easy's: not counted
    }
    midi.tracks.push_back(drums);
    MidiTrack guitar;
    guitar.name = "PART GUITAR";
    guitar.events.push_back(On(960, 97));
    guitar.events.push_back(On(1200, 99));
    midi.tracks.push_back(guitar);
    return midi;
}

}

TEST_CASE("a venue becomes a visualizer venue only when its song's video wasn't picked") {
    using band3::video::PickVisualizerVenue;
    using band3::video::VisualizerVenueInputs;
    VisualizerVenueInputs in;
    in.visualizers = true;
    in.chance = 100;
    in.roll = 0.99;
    CHECK(PickVisualizerVenue(in));
    // off, or never
    in.visualizers = false;
    CHECK_FALSE(PickVisualizerVenue(in));
    in.visualizers = true;
    in.chance = 0;
    in.roll = 0.0;
    CHECK_FALSE(PickVisualizerVenue(in));
    // half the time: by the roll
    in.chance = 50;
    in.roll = 0.49;
    CHECK(PickVisualizerVenue(in));
    in.roll = 0.5;
    CHECK_FALSE(PickVisualizerVenue(in));
    // a picked music video keeps its venue; a forced venue and the black background win
    in.roll = 0.0;
    in.music_video_picked = true;
    CHECK_FALSE(PickVisualizerVenue(in));
    in.music_video_picked = false;
    in.forced_venue = true;
    CHECK_FALSE(PickVisualizerVenue(in));
    in.forced_venue = false;
    in.black_background = true;
    CHECK_FALSE(PickVisualizerVenue(in));
}

TEST_CASE("a song's parts' channels are read from its songs.dta") {
    const std::string dta = R"(
(othersong (name "x") (song (name "songs/othersong/othersong") (tracks ((bass (0 1))))))
(MySong
   (name "My Song")
   (song
      (name "songs/mysong/mysong")
      (tracks
         ((drum (0 1 2 3))
          (bass 4)
          (guitar (5 6))
          (vocals (7))
          (keys ())))
      (crowd_channels 10 11)
      (pans (-1 1 -1 1 0 -1 1 0 0 0 -1 1))))
(nosongtracks (song (name "songs/nst/nst")))
)";
    const auto tracks = band3::content::SongTracks(dta, "mysong");
    REQUIRE(tracks);
    REQUIRE(tracks->parts.size() == 4);  // keys' empty list left out
    CHECK(tracks->parts[0].first == "drum");
    CHECK(tracks->parts[0].second == std::vector<int>{0, 1, 2, 3});
    CHECK(tracks->parts[1].second == std::vector<int>{4});
    CHECK(tracks->parts[3].first == "vocals");
    CHECK(tracks->crowd == std::vector<int>{10, 11});
    CHECK_FALSE(band3::content::SongTracks(dta, "nosongtracks"));
    CHECK_FALSE(band3::content::SongTracks(dta, "missing"));
    // the rest of the file still reads as songs
    CHECK(band3::content::ParseSongsDta(dta).size() == 3);

    // backing: what no part or the crowd has
    const StemMap map = StemsFor(tracks, 12);
    CHECK(map.channels[kDrums] == std::vector<int>{0, 1, 2, 3});
    CHECK(map.channels[kBass] == std::vector<int>{4});
    CHECK(map.channels[kGuitar] == std::vector<int>{5, 6});
    CHECK(map.channels[kVocals] == std::vector<int>{7});
    CHECK(map.channels[kKeys].empty());
    CHECK(map.channels[kBacking] == std::vector<int>{8, 9});
    CHECK(map.crowd == std::vector<int>{10, 11});
    // without tracks, all of it is backing
    const StemMap none = StemsFor(std::nullopt, 3);
    CHECK(none.channels[kBacking] == std::vector<int>{0, 1, 2});
}

TEST_CASE("each part's loudness follows its own channels") {
    // two channels at 1 kHz: drums a 100 Hz tone in its second half, bass a
    // quiet one throughout, and a crowd channel that's left out
    StemMap map;
    map.channels[kDrums] = {0};
    map.channels[kBass] = {1};
    map.crowd = {2};
    FeatureBuilder builder(map);
    const int rate = 8000, seconds = 2;
    std::vector<float> samples(size_t(3) * rate * seconds);
    for (int i = 0; i < rate * seconds; i++) {
        const float tone = std::sin(2 * 3.14159265f * 100 * float(i) / float(rate));
        samples[size_t(i)] = i >= rate ? tone : 0.0f;
        samples[size_t(rate * seconds + i)] = 0.05f * tone;
        samples[size_t(2 * rate * seconds + i)] = tone;
    }
    builder.Add({.rate = rate, .channels = 3, .frames = rate * seconds, .samples = samples.data()});
    const AudioFeatures f = builder.Finish();
    CHECK(f.levels.size() == size_t(AudioFeatures::kRate * seconds));
    CHECK(f.present[kDrums]);
    CHECK(f.present[kBass]);
    CHECK_FALSE(f.present[kGuitar]);
    // the drums: silent, then loud
    CHECK(f.At(0.5).level[kDrums] < 0.05f);
    CHECK(f.At(1.5).level[kDrums] > 0.9f);
    // the quiet bass is scaled to its own loudest, so it moves as much
    CHECK(f.At(1.5).level[kBass] > 0.9f);
    // the mix's lows rise with the louder tone (each band scaled to its own loudest)
    CHECK(f.At(0.5).band[kLow] < 0.5f);
    CHECK(f.At(1.5).band[kLow] > 0.9f);
    // silence outside
    CHECK(f.At(-1).level[kDrums] == 0);
    CHECK(f.At(10).level[kDrums] == 0);
}

#ifdef BAND3_HAVE_FFMPEG
TEST_CASE("a mogg's channels are decoded apart") {
    const std::vector<uint8_t> mogg = ReadBytes(std::string(BAND3_ROOT_DIR) + "/tests/data/sync_clicks.mogg");
    REQUIRE(!mogg.empty());
    const auto header = band3::video::ParseMoggHeader(mogg);
    REQUIRE(header);
    // a part for each of its four channels: tones in two, two silent
    StemMap map;
    map.channels[kDrums] = {0};
    map.channels[kBass] = {1};
    map.channels[kGuitar] = {2};
    map.channels[kKeys] = {3};
    FeatureBuilder builder(map);
    int channels = 0;
    std::string error;
    REQUIRE_MESSAGE(band3::video::DecodeOggVorbis(std::span(mogg).subspan(header->ogg_offset), 60.0,
                                                  [&](const band3::video::AudioBlock& block) {
                                                      channels = block.channels;
                                                      builder.Add(block);
                                                  },
                                                  error),
                    error);
    CHECK(channels == 4);
    const AudioFeatures f = builder.Finish();
    CHECK(std::abs(double(f.levels.size()) - 15 * AudioFeatures::kRate) < AudioFeatures::kRate / 2);
    int present = 0;
    for (const int part : {kDrums, kBass, kGuitar, kKeys}) present += f.present[size_t(part)] ? 1 : 0;
    CHECK(present == 2);
}
#endif

TEST_CASE("a song's beats, bars, sections and notes come from its MIDI file") {
    const SongChart chart = ChartFromMidi(TestMidi());
    REQUIRE(chart.beats.size() == 16);
    CHECK(chart.beats[1] == doctest::Approx(0.5));
    REQUIRE(chart.bars.size() == 4);
    CHECK(chart.bars[1] == doctest::Approx(2.0));
    REQUIRE(chart.sections.size() == 2);
    CHECK(chart.sections[0].name == "verse 1");
    CHECK(chart.sections[0].start == doctest::Approx(2.0));
    CHECK(chart.sections[1].name == "chorus 2a");
    // a chord is one note; Easy's notes aren't Expert's
    CHECK(chart.notes[kDrums].size() == 8);
    CHECK(chart.kicks.size() == 4);
    CHECK(chart.snares.size() == 4);
    CHECK(chart.cymbals.size() == 8);
    REQUIRE(chart.notes[kGuitar].size() == 2);
    CHECK(chart.notes[kGuitar][0] == doctest::Approx(1.0));
    CHECK(chart.notes[kGuitar][1] == doctest::Approx(1.25));
    CHECK(chart.notes[kBass].empty());

    const BeatClock c = BeatAt(chart, 2.25);
    CHECK(c.beat == 4);
    CHECK(c.beat_phase == doctest::Approx(0.5));
    CHECK(c.bar == 1);
    CHECK(c.bar_phase == doctest::Approx(0.125));
    CHECK(c.beat_length == doctest::Approx(0.5));
    // past the last beat, at its length
    CHECK(BeatAt(chart, 9.0).beat == 18);
    // before the first, too
    CHECK(BeatAt(chart, -1.0).beat == -2);

    CHECK(SectionAt(chart, 1.0) == -1);
    CHECK(SectionAt(chart, 3.0) == 0);
    CHECK(SectionAt(chart, 7.0) == 1);
    CHECK(SinceLast(chart.kicks, 1.1) == doctest::Approx(0.1));
    CHECK(SinceLast(chart.kicks, -0.5) > 1000);
    CHECK(CountIn(chart.notes[kDrums], 0.0, 1.0) == 2);

    CHECK(SectionName("[prc_gtr_solo]") == "gtr solo");
    CHECK(SectionName("[section verse_2]") == "verse 2");
    CHECK(SectionName("[coda]").empty());
}

TEST_CASE("without a BEAT track, beats are the tempo map's quarter notes") {
    MidiFile midi = TestMidi();
    midi.tracks.erase(midi.tracks.begin() + 1);
    const SongChart chart = ChartFromMidi(midi);
    REQUIRE(chart.beats.size() >= 13);
    CHECK(chart.beats[2] == doctest::Approx(1.0));
    CHECK(chart.bars[1] == doctest::Approx(2.0));
}

TEST_CASE("a palette is the album art's strongest colours, lifted") {
    // mostly red, a quarter blue
    const int w = 64, h = 64;
    std::vector<uint8_t> rgba(size_t(w) * h * 4);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t* p = &rgba[(size_t(y) * w + size_t(x)) * 4];
            const bool blue = x >= 48;
            p[0] = blue ? 20 : 150;
            p[1] = 10;
            p[2] = blue ? 160 : 20;
            p[3] = 255;
        }
    }
    const Palette p = PaletteFromImage(rgba.data(), w, h, "song");
    float hue, sat, val;
    ToHsv(p.colors[0], hue, sat, val);
    CHECK((hue < 0.05f || hue > 0.95f));  // red first
    CHECK(val >= 0.85f);                   // lifted to a glow
    ToHsv(p.colors[1], hue, sat, val);
    CHECK(hue == doctest::Approx(0.66).epsilon(0.05));  // then the blue
    // the ground is dim
    ToHsv(p.dark, hue, sat, val);
    CHECK(val < 0.2f);

    // grey art: the shortname's own hues, the same each time
    std::vector<uint8_t> grey(size_t(w) * h * 4, 128);
    const Palette g = PaletteFromImage(grey.data(), w, h, "song");
    const Palette again = PaletteFor("song");
    CHECK(g.colors[0].r == again.colors[0].r);
    CHECK(PaletteFor("other").colors[0].r != again.colors[0].r);

    const Picture small = ShrinkPicture(rgba.data(), w, h, 8);
    REQUIRE(small.size == 8);
    CHECK(small.At(0, 0).r > 0.5f);
    CHECK(small.At(7, 0).b > 0.5f);
}

namespace {

double MeanLuma(const Picture& p) {
    double sum = 0;
    for (const Rgb& c : p.pixels) sum += 0.3 * c.r + 0.59 * c.g + 0.11 * c.b;
    return p.pixels.empty() ? 0 : sum / double(p.pixels.size());
}

// a dark grey cover, as a black-and-white photo is: a gradient from 8 to 72
std::vector<uint8_t> DarkCover(int w, int h) {
    std::vector<uint8_t> rgba(size_t(w) * h * 4);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t* p = &rgba[(size_t(y) * w + size_t(x)) * 4];
            p[0] = p[1] = p[2] = uint8_t(8 + 64 * (x + y) / (w + h - 2));
            p[3] = 255;
        }
    }
    return rgba;
}

}  // namespace

TEST_CASE("album art is levelled: a dark cover lifted, its blacks kept, a bright one not darkened") {
    const int w = 64, h = 64;
    const std::vector<uint8_t> dark = DarkCover(w, h);
    Picture art = ShrinkPicture(dark.data(), w, h, 32);
    const double before = MeanLuma(art);
    REQUIRE(before < 0.2);
    LevelPicture(art);
    CHECK(MeanLuma(art) >= 0.35);
    float darkest = 1, brightest = 0;
    for (const Rgb& c : art.pixels) {
        darkest = std::min(darkest, c.r);
        brightest = std::max(brightest, c.r);
    }
    CHECK(darkest < 0.1f);     // still black where it was blackest
    CHECK(brightest > 0.9f);   // its range stretched to white
    for (const Rgb& c : art.pixels) CHECK(c.r == doctest::Approx(c.g));  // still grey

    // a bright, colourful cover: no darker than it was
    std::vector<uint8_t> bright(size_t(w) * h * 4);
    for (int i = 0; i < w * h; i++) {
        bright[size_t(i) * 4 + 0] = uint8_t(120 + (i % 7) * 18);
        bright[size_t(i) * 4 + 1] = uint8_t(60 + (i % 5) * 30);
        bright[size_t(i) * 4 + 2] = 200;
        bright[size_t(i) * 4 + 3] = 255;
    }
    Picture colourful = ShrinkPicture(bright.data(), w, h, 32);
    const double colourful_before = MeanLuma(colourful);
    LevelPicture(colourful);
    CHECK(MeanLuma(colourful) >= colourful_before - 0.02);

    // a flat cover (one colour) has no range to stretch: it stays one colour,
    // lifted, never divided by nothing
    std::vector<uint8_t> flat(size_t(w) * h * 4, 40);
    Picture one = ShrinkPicture(flat.data(), w, h, 8);
    const Rgb was = one.At(0, 0);
    LevelPicture(one);
    CHECK(std::isfinite(one.At(3, 3).r));
    CHECK(one.At(3, 3).r >= was.r);
    CHECK(one.At(3, 3).r == doctest::Approx(one.At(0, 7).r));
}

TEST_CASE("the album art look shows a dark cover, not a dark smudge") {
    const int w = 64, h = 64;
    const std::vector<uint8_t> dark = DarkCover(w, h);
    Picture art = ShrinkPicture(dark.data(), w, h, 32);
    LevelPicture(art);
    const Palette palette = PaletteFor("song");
    FrameInputs in;
    in.palette = &palette;
    in.art = &art;
    in.band_shown = true;  // the dimmest case: the band in front
    in.t = 20;
    Renderer r;
    band3::video::RgbFrame frame;
    r.Render(Style::kAlbumArt, in, 160, 90, frame);
    double sum = 0;
    for (const uint32_t px : frame.pixels)
        sum += (0.3 * (px >> 16 & 0xFF) + 0.59 * (px >> 8 & 0xFF) + 0.11 * (px & 0xFF)) / 255.0;
    // was about 0.03 for such a cover (0.42 of it, under the band's 0.75 and
    // the highways' dimming)
    CHECK(sum / double(frame.pixels.size()) > 0.12);
}

TEST_CASE("lyrics are drawn in band3's font") {
    const std::vector<uint8_t> ttf =
        ReadBytes(std::string(BAND3_ROOT_DIR) + "/src/ThirdParty/montserrat/Montserrat-ExtraBold.ttf");
    REQUIRE(!ttf.empty());
    TextFont font;
    REQUIRE(font.Load(ttf, 48));
    const float one = font.Width("Rock", 1.0f);
    CHECK(one > 48);
    CHECK(font.Width("Rock", 2.0f) == doctest::Approx(one * 2));
    // Latin-1, in UTF-8
    CHECK(font.Width("B\xC3\xB6", 1.0f) > font.Width("B", 1.0f));
    std::vector<Rgb> image(size_t(200) * 60);
    font.Draw(image, 200, 60, "Rock", 10, 45, 1.0f, Rgb{1, 0, 0}, 1.0f);
    float red = 0;
    for (const Rgb& c : image) red += c.r;
    CHECK(red > 100);
    size_t at = 0;
    CHECK(NextCodepoint("\xE2\x80\xBF", at) == 0x203F);
    CHECK(at == 3);
}

TEST_CASE("styles by name, around, and picked for a song") {
    for (int i = 0; i < int(Style::kCount); i++) {
        const Style s = Style(i);
        CHECK(ParseStyle(StyleName(s)) == s);
    }
    CHECK_FALSE(ParseStyle("auto"));
    CHECK(StepStyle(Style::kSpectrum, 1) == Style::kMilkdrop);
    CHECK(StepStyle(Style::kMilkdrop, 1) == Style::kAlbumArt);
    CHECK(StepStyle(Style::kAlbumArt, -1) == Style::kMilkdrop);
    CHECK(ParseIntensity("wild") == Intensity::kWild);
    CHECK(ParseIntensity("bogus") == Intensity::kNormal);

    std::set<Style> with_band, without;
    for (int i = 0; i < 200; i++) {
        const std::string name = "song" + std::to_string(i);
        for (const char* genre : {"Metal", "Pop/Dance/Electronic", "Indie Rock", "Rock", ""}) {
            with_band.insert(AutoStyle(name, genre, true, true));
            without.insert(AutoStyle(name, genre, false, true));
            // no lyrics: never the lyrics
            CHECK(AutoStyle(name, genre, false, false) != Style::kLyrics);
        }
        // the same each time
        CHECK(AutoStyle(name, "Metal", false, true) == AutoStyle(name, "Metal", false, true));
    }
    // in front of the band, neither the busy warp nor the lyrics
    CHECK_FALSE(with_band.count(Style::kWarp));
    CHECK_FALSE(with_band.count(Style::kLyrics));
    // every look but MilkDrop's, which needs projectM and presets
    CHECK(without.size() == size_t(Style::kCount) - 1);
    CHECK_FALSE(without.count(Style::kMilkdrop));
    std::set<Style> with_presets, band_with_presets;
    for (int i = 0; i < 200; i++) {
        const std::string name = "song" + std::to_string(i);
        for (const char* genre : {"Metal", "Pop/Dance/Electronic", "Indie Rock", ""}) {
            with_presets.insert(AutoStyle(name, genre, false, true, true));
            band_with_presets.insert(AutoStyle(name, genre, true, true, true));
        }
    }
    CHECK(with_presets.count(Style::kMilkdrop));
    // too busy in front of the band, as the warp is
    CHECK_FALSE(band_with_presets.count(Style::kMilkdrop));
}

TEST_CASE("each style draws, behind the highways, and the flash limit holds") {
    const SongChart chart = ChartFromMidi(TestMidi());
    const Palette palette = PaletteFor("song");
    std::vector<uint8_t> rgba(size_t(16) * 16 * 4, 200);
    const Picture art = ShrinkPicture(rgba.data(), 16, 16, 16);
    const std::vector<uint8_t> ttf =
        ReadBytes(std::string(BAND3_ROOT_DIR) + "/src/ThirdParty/montserrat/Montserrat-ExtraBold.ttf");
    TextFont font;
    REQUIRE(font.Load(ttf, 48));
    lyrics::Line line;
    line.start_ms = 0;
    line.end_ms = 4000;
    line.syllables = {{0, 1000, "Hel", true, false}, {1000, 2000, "lo", false, false},
                      {2000, 4000, "world", false, false}};

    FrameInputs in;
    in.palette = &palette;
    in.art = &art;
    in.font = &font;
    in.line = &line;
    in.present = {true, true, true, true, true, false};
    in.audio.level.fill(0.8f);
    in.audio.band.fill(0.6f);
    in.hit.fill(0.7f);
    in.kick = 1;
    in.band_shown = false;
    const int w = 160, h = 90;
    for (int i = 0; i < int(Style::kCount); i++) {
        CAPTURE(StyleName(Style(i)));
        Renderer r;
        band3::video::RgbFrame frame;
        // a few frames, for the warp's trails and the spectrum's bars
        for (int f = 0; f < 5; f++) {
            in.t = 1.5 + f / 30.0;
            in.beat = BeatAt(chart, in.t);
            r.Render(Style(i), in, w, h, frame);
        }
        REQUIRE(frame.width == uint32_t(w));
        REQUIRE(frame.pixels.size() == size_t(w) * h);
        double total = 0;
        for (const uint32_t px : frame.pixels) total += (px >> 16 & 0xFF) + (px >> 8 & 0xFF) + (px & 0xFF);
        CHECK(total > 0);
        CHECK((frame.pixels[0] >> 24) == 0xFF);
    }

    // the wall lit all over, the strobe on: the highways' place (low in the
    // middle) is dimmer than the sides
    {
        Renderer r;
        band3::video::RgbFrame frame;
        FrameInputs flat = in;
        flat.lights.strobe = 4;
        flat.intensity = Intensity::kWild;
        flat.t = 0.0;  // the strobe's lit part
        r.Render(Style::kLedWall, flat, w, h, frame);
        const std::vector<Rgb>& img = r.Image();
        const auto luma = [&](int x, int y) {
            const Rgb& c = img[size_t(y) * w + size_t(x)];
            return c.r + c.g + c.b;
        };
        float middle = 0, side = 0;
        for (int y = h * 3 / 4; y < h; y++) {
            for (int x = 0; x < 10; x++) {
                middle += luma(w / 2 - 5 + x, y);
                side += luma(x, y);
            }
        }
        CHECK(middle < side);
    }

    // with no flashing, the strobe's flash rises no faster than the limit
    {
        Renderer r;
        band3::video::RgbFrame frame;
        FrameInputs dark = in;
        dark.audio.level.fill(0);
        dark.audio.band.fill(0);
        dark.hit.fill(0);
        dark.kick = 0;
        dark.present.fill(false);
        dark.no_flashing = true;
        dark.t = 10.0;
        r.Render(Style::kBand, dark, w, h, frame);
        const auto mean = [&] {
            double sum = 0;
            for (const Rgb& c : r.Image()) sum += 0.3 * c.r + 0.59 * c.g + 0.11 * c.b;
            return sum / double(r.Image().size());
        };
        const double before = mean();
        // everything at once: loud, every part hit, the strobe
        FrameInputs bright = in;
        bright.no_flashing = true;
        bright.lights.strobe = 4;
        bright.t = 10.0 + 1.0 / 30;
        r.Render(Style::kBand, bright, w, h, frame);
        CHECK(mean() - before <= 0.3 / 30 + 1e-4);
    }
}

TEST_CASE("MilkDrop presets: found in folders, a new one each long enough section") {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "band3_milkdrop_presets_test";
    fs::remove_all(root);
    fs::create_directories(root / "Fractal" / "Deep");
    fs::create_directories(root / "textures");
    for (const char* f : {"b.milk", "a.MILK", "Fractal/Deep/c.milk", "notes.txt", "textures/x.jpg"})
        std::ofstream(root / f) << "x";
    CHECK(FindPresets(root) == std::vector<std::string>{"Fractal/Deep/c.milk", "a.MILK", "b.milk"});
    CHECK(FindPresets(root / "missing").empty());
    fs::remove_all(root);

    // sections 12 s apart or more: a run of short ones is one stretch
    SongChart chart;
    chart.sections = {{0, "intro"}, {5, "verse 1"}, {14, "verse 2"}, {20, "chorus"}, {40, "solo"}};
    for (int b = 0; b < 40; b++) chart.bars.push_back(b * 2.0);
    const std::vector<double> cuts = PresetCuts(chart);
    CHECK(cuts == std::vector<double>{0, 14, 40});
    CHECK(PresetSegment(cuts, -1) == -1);
    CHECK(PresetSegment(cuts, 13.9) == 0);
    CHECK(PresetSegment(cuts, 14) == 1);
    CHECK(PresetSegment(cuts, 99) == 2);
    // without sections, every sixteen bars
    chart.sections.clear();
    CHECK(PresetCuts(chart) == std::vector<double>{0, 32, 64});
    // without a chart, every half minute
    CHECK(PresetSegment({}, 59) == 1);

    // a song's order: the same each time, never the same twice running, its own
    std::set<size_t> seen;
    for (int64_t seg = -1; seg < 40; seg++) {
        const size_t a = PresetFor("song", seg, 50);
        CHECK(a < 50);
        CHECK(a == PresetFor("song", seg, 50));
        CHECK(a != PresetFor("song", seg + 1, 50));
        seen.insert(a);
    }
    CHECK(seen.size() > 20);
    bool differs = false;
    for (int64_t seg = 0; seg < 10; seg++) differs |= PresetFor("song", seg, 50) != PresetFor("other", seg, 50);
    CHECK(differs);
    // the bad ones passed over, while any are left
    const size_t first = PresetFor("song", 3, 50);
    CHECK(PresetFor("song", 3, 50, [&](size_t k) { return k == first; }) != first);
    CHECK(PresetFor("song", 3, 50, [](size_t) { return true; }) < 50);
    CHECK(PresetFor("song", 3, 1) == 0);
    CHECK(PresetFor("song", 3, 0) == 0);
}

TEST_CASE("the mix reaches projectM newest first, the oldest dropped") {
    PcmRing ring(4);
    const float a[] = {1, 1, 2, 2, 3, 3};
    ring.Push(a, 3);
    const float b[] = {4, 4, 5, 5};
    ring.Push(b, 2);
    std::vector<float> out;
    ring.Take(out);
    CHECK(out == std::vector<float>{2, 2, 3, 3, 4, 4, 5, 5});
    ring.Take(out);
    CHECK(out.empty());
}
