// Checks auto-sync's taking of a song's sound as it plays
// (src/Video/auto_sync.cpp, built with tests/stubs in the SDK's place), for a
// song whose package can't be read: a play left early, one to the end, and an
// offset set by hand between them. The song is made-up drum-like hits; its
// video has it 2.5 s in, then, from 110 s of it, 12.5 s in.

#include <doctest/doctest.h>
#include <rex/logging/logger.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <numbers>
#include <span>
#include <string>
#include <thread>
#include <vector>
#include "src/Video/auto_sync.h"
#include "src/Video/music_video.h"
#include "src/Video/song_audio.h"
#include "src/Video/sync_cache.h"
#include "src/Video/video_files.h"
#include "src/settings.h"

bool FLAGS_music_video_auto_sync = true;

namespace {

using namespace band3::video;
namespace fs = std::filesystem;

std::mutex g_mutex;
std::condition_variable g_logged;
std::vector<std::string> g_log;
std::optional<VideoFile> g_playing;
uint64_t g_song = 0;

}

void TestLog(std::string line) {
    std::lock_guard lock(g_mutex);
    g_log.push_back(std::move(line));
    g_logged.notify_all();
}

// music_video.cpp's player and song_audio_package.cpp's reader, as auto-sync
// sees them
namespace band3::video {

bool MusicVideosOn() { return true; }

std::optional<VideoFile> CurrentMusicVideo(uint64_t& song) {
    std::lock_guard lock(g_mutex);
    song = g_song;
    return g_playing;
}

void SetMusicVideoSegments(uint64_t song, double start, std::vector<VideoSegment> later, double rate) {
    std::lock_guard lock(g_mutex);
    if (song != g_song || !g_playing) return;
    g_playing->start_time = start;
    g_playing->start_time_set = true;
    g_playing->segments = std::move(later);
    g_playing->rate = rate;
}

SongAudioResult PackageSongEnvelope(std::string_view, std::vector<float>&, std::string&) {
    return SongAudioResult::kEncrypted;
}

}

namespace {

constexpr int kRate = 32000;
constexpr double kSongSeconds = 170.0;

std::vector<float> MakeSong() {
    uint32_t s = 7;
    const auto next = [&s] {
        s = s * 1664525u + 1013904223u;
        return float(s >> 8) / float(1u << 24);
    };
    std::vector<float> out(size_t(kSongSeconds * kRate), 0.0f);
    for (double t = 0.1; t < kSongSeconds - 1.0; t += 0.08 + 0.35 * next()) {
        const size_t at = size_t(t * kRate);
        const double freq = next() < 0.4f ? 60.0 : 200.0 + 1800.0 * next();
        for (size_t i = 0; i < size_t(kRate * 0.25) && at + i < out.size(); i++)
            out[at + i] += float(0.5 * std::exp(-double(i) / (kRate * 0.04)) *
                                 std::sin(2.0 * std::numbers::pi * freq * double(i) / kRate));
    }
    return out;
}

const std::vector<float>& Song() {
    static const std::vector<float> song = MakeSong();
    return song;
}

struct Fixture {
    fs::path folder = fs::temp_directory_path() / "band3_auto_sync_test";
    fs::path video = folder / "asong.mp4";

    Fixture() {
        fs::remove_all(folder);
        fs::create_directories(folder);
        std::ofstream(video) << "a picture alone";
        // its soundtrack: the song 2.5 s in, 10 s of quiet put in at 110 s of it
        const std::vector<float>& song = Song();
        std::vector<float> sound(size_t(2.5 * kRate), 0.0f);
        const auto cut = song.begin() + long(110 * kRate);
        sound.insert(sound.end(), song.begin(), cut);
        sound.insert(sound.end(), size_t(10 * kRate), 0.0f);
        sound.insert(sound.end(), cut, song.end());
        EnvelopeBuilder envelope(kRate);
        envelope.Add(sound);
        REQUIRE(SaveEnvelope(VideoEnvelopePath(video), envelope.Frames(), FileStamp(video)));
    }
    ~Fixture() {
        // no song playing, as the next test starts
        std::lock_guard lock(g_mutex);
        g_playing.reset();
        g_song++;
        std::error_code ec;
        fs::remove_all(folder, ec);
    }

    static bool Logged(std::string_view part) {
        std::unique_lock lock(g_mutex);
        return g_logged.wait_for(lock, std::chrono::seconds(30), [&] {
            return std::any_of(g_log.begin(), g_log.end(),
                               [&](const std::string& l) { return l.find(part) != std::string::npos; });
        });
    }

    // the song played for `seconds`, then left; whether its sound was wanted
    bool Play(double seconds) {
        bool synced = false;
        {
            std::lock_guard lock(g_mutex);
            g_log.clear();
            g_song++;
            g_playing = FindVideo({folder}, "asong");
            g_playing->song_seconds = kSongSeconds;
            synced = g_playing->start_time_set;
        }
        SyncBeforePlaying();
        if (!synced) REQUIRE(Logged("syncing as it plays"));
        if (!SongAudioWanted()) return false;
        const uint64_t song = SongGeneration();
        SongAudioBegin(song, kRate);
        const std::span<const float> all = std::span(Song()).first(size_t(seconds * kRate));
        const size_t first = size_t(46 * kRate);
        SongAudio(song, all.first(first));
        // as long as it plays on, the first stretch has been matched
        if (!synced) REQUIRE(Logged(", saved to"));
        for (size_t at = first; at < all.size(); at += 4096)
            SongAudio(song, all.subspan(at, std::min<size_t>(4096, all.size() - at)));
        EndSongCapture();
        return true;
    }

    std::optional<double> Start() const { return FindStartTime(ReadIni(video)); }
    std::vector<VideoSegment> Later() const {
        return ParseSegments(FindIniValue(ReadIni(video), "video_segments").value_or(""));
    }
    size_t Kept() const { return EnvelopeFrames(SongEnvelopePath(video)); }
};

}

TEST_CASE("a song left early is taken again, and its later cuts found once it's played through") {
    Fixture f;
    REQUIRE(f.Play(80));
    REQUIRE(f.Logged("over the whole song as it played"));
    REQUIRE(f.Start());
    CHECK(*f.Start() == doctest::Approx(2.5).epsilon(0.02));
    CHECK(f.Later().empty());
    // to its end: the cut at 110 s
    REQUIRE(f.Play(kSongSeconds));
    REQUIRE(f.Logged("over the whole song as it played"));
    CHECK(*f.Start() == doctest::Approx(2.5).epsilon(0.02));
    REQUIRE(f.Later().size() == 1);
    CHECK(f.Later()[0].song_start == doctest::Approx(110).epsilon(0.02));
    REQUIRE(f.Later()[0].offset);
    CHECK(*f.Later()[0].offset == doctest::Approx(12.5).epsilon(0.02));
    // and then there's no more to take
    CHECK_FALSE(f.Play(kSongSeconds));
}

TEST_CASE("a song left earlier than the last time keeps what that one found") {
    Fixture f;
    REQUIRE(f.Play(140));
    REQUIRE(f.Logged("over the whole song as it played"));
    REQUIRE(f.Later().size() == 1);
    const std::string ini = ReadIni(f.video);
    const size_t kept = f.Kept();
    REQUIRE(f.Play(70));
    REQUIRE(f.Logged("left no later than a play before"));
    CHECK(ReadIni(f.video) == ini);
    CHECK(f.Kept() == kept);
}

TEST_CASE("a synced song's first stretch isn't matched again over what the longer play found") {
    Fixture f;
    REQUIRE(f.Play(80));
    REQUIRE(f.Logged("over the whole song as it played"));
    const auto last = LoadResult(ResultPath(f.video));
    REQUIRE(last);
    CHECK(last->coverage > 0.5);
    // too little of it for a match of its own at its end
    REQUIRE(f.Play(50));
    // nothing's begun; were it, this is time enough for it
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const auto now = LoadResult(ResultPath(f.video));
    REQUIRE(now);
    CHECK(ResultText(*now) == ResultText(*last));
}

TEST_CASE("an offset set by hand after a song's left early is kept when it's played through") {
    Fixture f;
    REQUIRE(f.Play(80));
    REQUIRE(f.Logged("over the whole song as it played"));
    REQUIRE(WriteStartTime(f.video, 2.9));
    REQUIRE(f.Play(kSongSeconds));
    REQUIRE(f.Logged("set by hand, kept"));
    CHECK(*f.Start() == doctest::Approx(2.9));
    CHECK(f.Later().empty());
}

TEST_CASE("a later part moved by hand is kept when the song's played through") {
    Fixture f;
    REQUIRE(f.Play(140));
    REQUIRE(f.Logged("over the whole song as it played"));
    std::vector<VideoSegment> later = f.Later();
    REQUIRE(later.size() == 1);
    *later[0].offset += 0.05;
    REQUIRE(WriteIniValues(f.video, {{"video_segments", FormatSegments(later)}}));
    const std::string ini = ReadIni(f.video);
    REQUIRE(f.Play(kSongSeconds));
    REQUIRE(f.Logged("set by hand, kept"));
    CHECK(ReadIni(f.video) == ini);
}
