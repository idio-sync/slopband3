#include "src/Video/milkdrop_presets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <system_error>

namespace band3::visualizer {

namespace {

constexpr int kBarsPerPreset = 16;
constexpr double kSecondsWithoutChart = 30.0;

uint64_t Hash(std::string_view text, uint64_t salt) {
    uint64_t h = 1469598103934665603ull ^ salt;  // FNV-1a
    for (const char c : text) {
        h ^= uint8_t(c);
        h *= 1099511628211ull;
    }
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return h;
}

}

std::vector<std::string> FindPresets(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return out;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string ext = it->path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](char c) { return char(std::tolower(uint8_t(c))); });
        if (ext != ".milk") continue;
        out.push_back(fs::relative(it->path(), folder, ec).generic_string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<double> PresetCuts(const SongChart& chart) {
    std::vector<double> cuts;
    for (const Section& s : chart.sections) {
        if (cuts.empty() || s.start - cuts.back() >= kMinPresetSeconds) cuts.push_back(s.start);
    }
    if (!cuts.empty()) return cuts;
    for (size_t i = 0; i < chart.bars.size(); i += kBarsPerPreset) cuts.push_back(chart.bars[i]);
    return cuts;
}

int64_t PresetSegment(const std::vector<double>& cuts, double t) {
    if (cuts.empty()) return int64_t(std::floor(std::max(0.0, t) / kSecondsWithoutChart));
    return int64_t(std::upper_bound(cuts.begin(), cuts.end(), t) - cuts.begin()) - 1;
}

size_t PresetFor(std::string_view shortname, int64_t segment, size_t count,
                 const std::function<bool(size_t)>& skip) {
    if (count == 0) return 0;
    if (count == 1) return 0;
    // a start and a step of the song's own; a step that's no multiple of the
    // count never lands on the same preset twice running
    const uint64_t start = Hash(shortname, 1) % count;
    const uint64_t step = 1 + Hash(shortname, 2) % (count - 1);
    const uint64_t s = uint64_t(segment + 1);  // -1 (before the first cut) is the first
    size_t pick = size_t((start + (s % count) * step) % count);
    if (skip) {
        for (size_t tried = 0; tried < count && skip(pick); tried++) pick = (pick + 1) % count;
    }
    return pick;
}

void PcmRing::Push(const float* stereo, size_t frames) {
    std::lock_guard lock(mutex_);
    frames_.insert(frames_.end(), stereo, stereo + frames * 2);
    if (frames_.size() > capacity_ * 2)
        frames_.erase(frames_.begin(), frames_.end() - ptrdiff_t(capacity_ * 2));
}

void PcmRing::Take(std::vector<float>& out) {
    std::lock_guard lock(mutex_);
    out.swap(frames_);
    frames_.clear();
}

}
