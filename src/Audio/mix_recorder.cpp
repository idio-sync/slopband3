#include "src/Audio/mix_recorder.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>

namespace band3::audio {

namespace {

std::mutex g_mutex;
std::vector<float> g_frames;   // L R interleaved
size_t g_wanted = 0;           // frames to keep; 0 when not recording
std::atomic<bool> g_recording{false};

void PutU32(std::ofstream& f, uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); }
void PutU16(std::ofstream& f, uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); }

}  // namespace

void DownmixBlock(const float* planes, std::vector<float>& out) {
    constexpr float kSide = 0.70710678f;
    const float* fl = planes;
    const float* fr = planes + kMixBlockFrames;
    const float* c = planes + 2 * kMixBlockFrames;
    const float* bl = planes + 4 * kMixBlockFrames;
    const float* br = planes + 5 * kMixBlockFrames;
    for (size_t i = 0; i < kMixBlockFrames; ++i) {
        out.push_back(fl[i] + kSide * (c[i] + bl[i]));
        out.push_back(fr[i] + kSide * (c[i] + br[i]));
    }
}

void StartMixRecording(double seconds) {
    std::lock_guard lock(g_mutex);
    g_frames.clear();
    g_wanted = static_cast<size_t>(std::max(0.0, seconds) * kMixRate);
    g_frames.reserve(g_wanted * 2 + 2 * kMixBlockFrames);
    g_recording = g_wanted > 0;
}

bool MixRecordingDone() {
    std::lock_guard lock(g_mutex);
    return g_frames.size() / 2 >= g_wanted;
}

void NoteMixBlock(const uint8_t* big_endian_planes) {
    if (!g_recording.load(std::memory_order_relaxed)) return;
    float planes[6 * kMixBlockFrames];
    for (size_t i = 0; i < 6 * kMixBlockFrames; ++i) {
        const uint8_t* b = big_endian_planes + 4 * i;
        const uint32_t v = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
        planes[i] = std::bit_cast<float>(v);
    }
    std::lock_guard lock(g_mutex);
    if (g_frames.size() / 2 >= g_wanted) {
        g_recording = false;
        return;
    }
    DownmixBlock(planes, g_frames);
}

std::string SaveMixRecording(const std::filesystem::path& path) {
    std::vector<int16_t> pcm;
    {
        std::lock_guard lock(g_mutex);
        g_recording = false;
        const size_t n = std::min(g_frames.size(), g_wanted * 2);
        pcm.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const float s = std::clamp(g_frames[i], -1.0f, 1.0f);
            pcm.push_back(static_cast<int16_t>(std::lrint(s * 32767.0f)));
        }
    }
    std::ofstream f(path, std::ios::binary);
    if (!f) return "couldn't write " + path.string();
    const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2);
    f.write("RIFF", 4);
    PutU32(f, 36 + bytes);
    f.write("WAVEfmt ", 8);
    PutU32(f, 16);
    PutU16(f, 1);                 // PCM
    PutU16(f, 2);                 // stereo
    PutU32(f, kMixRate);
    PutU32(f, kMixRate * 4);      // bytes per second
    PutU16(f, 4);                 // block align
    PutU16(f, 16);
    f.write("data", 4);
    PutU32(f, bytes);
    f.write(reinterpret_cast<const char*>(pcm.data()), bytes);
    return f ? std::string() : "couldn't write " + path.string();
}

}  // namespace band3::audio
