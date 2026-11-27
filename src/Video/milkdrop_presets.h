#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "src/Video/visualizer_song.h"

// Which MilkDrop preset the visualizer's milkdrop style (milkdrop.h) shows
// when: the presets folder's .milk files, a new one at each of the song's
// practice sections (none sooner than a while after the last, so a run of
// short sections doesn't flicker through them), and every sixteen bars in a
// song without sections. Each song goes through them in an order of its own,
// the same each time it's played. Nothing here needs the game.

namespace band3::visualizer {

// the least time a preset shows before a section changes it
inline constexpr double kMinPresetSeconds = 12.0;

// the .milk files in `folder` and the folders under it, by their path in it
// ("Fractal/x.milk", '/' between folders), sorted; none without the folder
std::vector<std::string> FindPresets(const std::filesystem::path& folder);

// the song times a new preset starts at: the sections' starts at least
// kMinPresetSeconds apart, else every sixteenth bar's
std::vector<double> PresetCuts(const SongChart& chart);

// which of the song's stretches between cuts t is in: -1 before the first;
// without cuts (no chart), every half minute's
int64_t PresetSegment(const std::vector<double>& cuts, double t);

// The preset for a song's stretch, of `count`: the song's own order through
// them, never the same twice running (with two or more), passing over those
// `skip` says (presets that failed or ran too slowly) while any are left.
size_t PresetFor(std::string_view shortname, int64_t segment, size_t count,
                 const std::function<bool(size_t)>& skip = {});

// The game's mix for projectM, stereo frames from the audio thread to the
// visualizer's: the newest kept, the oldest dropped past `capacity` frames.
class PcmRing {
public:
    explicit PcmRing(size_t capacity) : capacity_(capacity) {}
    void Push(const float* stereo, size_t frames);
    // every frame kept, oldest first, into `out` (replacing what it had)
    void Take(std::vector<float>& out);

private:
    std::mutex mutex_;
    size_t capacity_;
    std::vector<float> frames_;  // interleaved L R
};

}
