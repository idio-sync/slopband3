#include "src/Audio/song_mix.h"
#include <algorithm>
#include <cmath>

namespace band3::audio::song_mix {

float FaderDb(int percent) {
    percent = std::clamp(percent, 0, 100);
    if (percent == 0) return kSilentDb;
    return 20.0f * std::log10(static_cast<float>(percent) / 100.0f);
}

}  // namespace band3::audio::song_mix
