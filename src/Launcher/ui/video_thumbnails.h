#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <rex/ui/immediate_drawer.h>
#include "skin.h"
#include "src/Video/ytdlp.h"

// The Music Videos screen's thumbnails, and its videos' sizes: a picture from a video file (a frame a
// way in, the busiest of a few, kept in its folder's .sync as
// <shortname>.thumb.jpg so it's read once), or a search result's from its
// site (YouTube's, from the video's id). Read on a thread of its own, the
// last asked first; textures made on the UI thread (Poll), and the least
// lately shown let go past a few dozen. A video's size is read from its file
// on the same thread, after any picture waiting, and kept in .sync as
// <shortname>.size.

namespace band3::launcher::ui {

struct Thumbnail {
    enum class State { kLoading, kReady, kNone };
    State state = State::kNone;
    const rex::ui::ImmediateTexture* texture = nullptr;
    // its shown width over its height
    float aspect = 16.0f / 9.0f;
};

struct VideoSize {
    int width = 0, height = 0;
};

// "1080p", "4K", ...: the lines of its shorter side, as videos are named
std::string SizeLabel(const VideoSize& size);

class VideoThumbnails {
public:
    explicit VideoThumbnails(const Skin& skin);
    ~VideoThumbnails();
    VideoThumbnails(const VideoThumbnails&) = delete;
    VideoThumbnails& operator=(const VideoThumbnails&) = delete;

    // once a frame, on the UI thread: the pictures read since become textures
    void Poll();
    // a video file's picture; `written` (its file's time) tells a replaced one apart
    Thumbnail OfFile(const std::filesystem::path& video, int64_t written);
    // a search result's picture from its site; kNone where band3 can't tell
    // where it is (not YouTube's)
    Thumbnail OfResult(const video::YtCandidate& candidate);
    // a video file's picture size; nullopt until it's read, or if it can't be
    std::optional<VideoSize> SizeOf(const std::filesystem::path& video, int64_t written);

    struct Shared;

private:
    struct Entry {
        Thumbnail::State state = Thumbnail::State::kLoading;
        std::unique_ptr<rex::ui::ImmediateTexture> texture;
        float aspect = 16.0f / 9.0f;
        int last_used = 0;
    };
    // `kind`: the worker's job kind
    Thumbnail Ask(const std::string& key, int kind, const std::string& where);
    // the worker, once; under the shared mutex
    void Start();
    void Trim();

    const Skin& skin_;
    std::shared_ptr<Shared> shared_;
    std::map<std::string, Entry> entries_;
    // nullopt: being read, or unreadable
    std::map<std::string, std::optional<VideoSize>> sizes_;
};

// YouTube's thumbnail for a result of its, "" for any other site's
std::string ResultThumbnailUrl(const video::YtCandidate& candidate);

}
