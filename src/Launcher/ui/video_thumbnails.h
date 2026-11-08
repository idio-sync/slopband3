#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <rex/ui/immediate_drawer.h>
#include "skin.h"
#include "src/Video/ytdlp.h"

// The Music Videos screen's thumbnails: a picture from a video file (a frame a
// way in, the busiest of a few, kept in its folder's .sync as
// <shortname>.thumb.jpg so it's read once), or a search result's from its
// site (YouTube's, from the video's id). Read on a thread of its own, the
// last asked first; textures made on the UI thread (Poll), and the least
// lately shown let go past a few dozen.

namespace band3::launcher::ui {

struct Thumbnail {
    enum class State { kLoading, kReady, kNone };
    State state = State::kNone;
    const rex::ui::ImmediateTexture* texture = nullptr;
    // its shown width over its height
    float aspect = 16.0f / 9.0f;
};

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

    struct Shared;

private:
    struct Entry {
        Thumbnail::State state = Thumbnail::State::kLoading;
        std::unique_ptr<rex::ui::ImmediateTexture> texture;
        float aspect = 16.0f / 9.0f;
        int last_used = 0;
    };
    Thumbnail Ask(const std::string& key, bool file, const std::string& where);
    void Trim();

    const Skin& skin_;
    std::shared_ptr<Shared> shared_;
    std::map<std::string, Entry> entries_;
};

// YouTube's thumbnail for a result of its, "" for any other site's
std::string ResultThumbnailUrl(const video::YtCandidate& candidate);

}
