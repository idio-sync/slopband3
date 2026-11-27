#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "src/Video/picture_convert.h"
#include "src/Video/visualizer_audio.h"
#include "src/Video/visualizer_palette.h"
#include "src/Video/visualizer_song.h"
#include "src/Video/visualizer_text.h"

// The music visualizer's looks (visualizer.h), each drawn a frame at a time
// from what's happening in the song at its clock: its beat and section, each
// part's loudness and notes, the venue's lights, the band's overdrive, and
// the song's colours. Every look is kept behind the highways: their part of
// the screen, and the vocals' lane along the top, are dimmed, so the notes
// read over any of them. Nothing here needs the game.

namespace band3::visualizer {

enum class Style : int {
    kAlbumArt,  // the album art, blurred and drifting, pulsing to the beat
    kBand,      // a light for each part where its player stands
    kWarp,      // swirling feedback, pushed by the drums and bass
    kLyrics,    // the lead vocals' lines, big and faint, lit as they're sung
    kLedWall,   // a stage's LED wall: patterns that change on the bar
    kSpectrum,  // an arena screen's bars, a group for each part
    kMilkdrop,  // MilkDrop presets, played by projectM (milkdrop.h)
    kCount
};

// "album_art", "band"...; nullopt for "auto" or anything else
std::optional<Style> ParseStyle(std::string_view name);
std::string_view StyleName(Style style);
// the next (or previous, `step` -1) look, around
Style StepStyle(Style style, int step);

enum class Intensity { kCalm, kNormal, kWild };
Intensity ParseIntensity(std::string_view name);

// The look picked for a song with visualizer_style auto: the same each time
// for a song, from those that suit its genre ("Metal", "Pop/Dance/Electronic"
// as the Music Library names them) and the band being shown or not. The
// lyrics one only for a song with lyrics, and only with the band hidden; the
// milkdrop one only with projectM and presets (`milkdrop`), and only with the
// band hidden.
Style AutoStyle(std::string_view shortname, std::string_view genre, bool band_shown,
                bool has_lyrics, bool milkdrop = false);

// what the venue's lights show (the Stage Kit's state, stagekit.h): how many
// of each colour's eight lights are lit, 0..1, its strobe 0 (off) to 4, its fog
struct StageLights {
    float red = 0, yellow = 0, green = 0, blue = 0;
    int strobe = 0;
    bool fog = false;
    bool Any() const { return red + yellow + green + blue > 0; }
};

struct FrameInputs {
    double t = 0;  // the song's clock, seconds
    BeatClock beat;
    int section = -1;             // SectionAt's
    std::string_view section_name;
    double since_section = 1e9;   // seconds since it began
    AudioFrame audio;             // each part's loudness, the mix's bands
    std::array<float, kPartCount> hit{};  // each part's last note, 1 as it's hit and falling
    float kick = 0, snare = 0, cymbal = 0;
    std::array<bool, kPartCount> present{};  // the parts the song has
    StageLights lights;
    bool overdrive = false;     // the band's overdrive is on
    float streak_break = 0;     // 1 as a player's streak breaks, falling
    const lyrics::Line* line = nullptr;  // the line sung now or next (LineAt)
    const lyrics::Line* next_line = nullptr;
    const Palette* palette = nullptr;
    const Picture* art = nullptr;  // null without album art
    const TextFont* font = nullptr;
    // the milkdrop look's picture, drawn elsewhere at the look's size; null
    // without one (the warp stands in)
    const std::vector<Rgb>* external = nullptr;
    Intensity intensity = Intensity::kNormal;
    bool no_flashing = false;
    bool band_shown = true;
};

// Draws the looks. Kept from frame to frame for those with a memory (the
// warp's trails, the spectrum's falling peaks, the flash limit), and for a
// fade between looks when the style changes.
class Renderer {
public:
    // a frame of `style` at w x h (16:9, stretched over the screen), into `out`
    void Render(Style style, const FrameInputs& in, int w, int h, video::RgbFrame& out);

    // the picture as drawn last, before it's made an RgbFrame (for tests)
    const std::vector<Rgb>& Image() const { return image_; }

private:
    void DrawAlbumArt(const FrameInputs& in);
    void DrawBand(const FrameInputs& in);
    void DrawWarp(const FrameInputs& in, float dt);
    void DrawLyrics(const FrameInputs& in);
    void DrawLedWall(const FrameInputs& in);
    void DrawSpectrum(const FrameInputs& in, float dt);
    void Finish(const FrameInputs& in, float dt);

    int w_ = 0, h_ = 0;
    std::vector<Rgb> image_;
    std::vector<Rgb> trail_;   // the warp's last frame
    std::vector<Rgb> fade_;    // the last look's last frame, while fading from it
    float fade_left_ = 0;      // seconds of the fade to go
    std::optional<Style> last_style_;
    double last_t_ = -1e9;
    std::vector<float> peaks_;  // the spectrum's
    std::vector<float> bars_;
    float shown_luma_ = 0;      // the flash limit's
    std::vector<float> mask_;   // the highways' and vocals' dimming, for this size
};

}
