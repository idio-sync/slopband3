#include "video_thumbnails.h"
#include <imgui.h>
#include "src/sdk_compat/filesystem.h"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include "src/Net/album_art.h"
#include "src/Net/web_client.h"
#include "src/Video/sync_cache.h"
#include "src/Video/video_decoder.h"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
// this file's own, static: milo.cpp's reads only PNGs, album_art.cpp's writer is its own
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#include "src/ThirdParty/stb/stb_image.h"
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "src/ThirdParty/stb/stb_image_write.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

namespace band3::launcher::ui {

namespace fs = std::filesystem;

namespace {

// a thumbnail's most: 16:9 at this
constexpr int kWidth = 320, kHeight = 180;
// how far into a video its frames are looked at, in turn, the first busy
// enough taken (the start's often black, a title or a label's logo)
constexpr double kFrameTimes[] = {40.0, 20.0, 75.0, 0.0};
constexpr double kBusyEnough = 45.0;
// the requests kept waiting: older ones are let go, asked again once shown again
constexpr size_t kMaxWaiting = 6;
// sizes: every video's, for a list shown by size
constexpr size_t kMaxSizesWaiting = 4096;
// textures kept, the least lately shown let go past it
constexpr size_t kMaxKept = 48;
// a thumbnail's bytes at most, from a site
constexpr size_t kMaxDownload = 2 << 20;

struct Job {
    enum class Kind { kFile, kSite, kSize };
    std::string key;
    Kind kind = Kind::kFile;
    std::string where;  // the video's path (UTF-8), or the picture's address
};

struct Done {
    std::string key;
    std::optional<http::Image> image;
};

struct SizeDone {
    std::string key;
    std::optional<VideoSize> size;
};

// whether `cache` was written since `video` was
bool Fresh(const fs::path& cache, const fs::path& video) {
    std::error_code a, b;
    const auto cache_time = fs::last_write_time(cache, a);
    const auto video_time = fs::last_write_time(video, b);
    return !a && !b && cache_time >= video_time;
}

void SaveSize(const fs::path& video, uint32_t w, uint32_t h) {
    std::error_code ec;
    fs::create_directories(video::SyncFolder(video), ec);
    std::ofstream(video::SizePath(video), std::ios::binary | std::ios::trunc) << w << "x" << h << "\n";
}

std::optional<VideoSize> ReadSize(const fs::path& video, bool can_decode) {
    const fs::path cache = video::SizePath(video);
    if (Fresh(cache, video)) {
        VideoSize size;
        char x = 0;
        std::ifstream in(cache, std::ios::binary);
        if (in >> size.width >> x >> size.height && x == 'x' && size.width > 0 && size.height > 0) return size;
    }
    if (!can_decode) return std::nullopt;
    std::string error;
    const std::unique_ptr<video::VideoDecoder> decoder = video::OpenVideo(video, error);
    uint32_t w = 0, h = 0;
    if (!decoder || !decoder->StoredSize(w, h)) return std::nullopt;
    SaveSize(video, w, h);
    return VideoSize{int(w), int(h)};
}

std::optional<http::Image> DecodeJpeg(const std::string& bytes) {
    int w = 0, h = 0, channels = 0;
    stbi_uc* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), int(bytes.size()), &w,
                                          &h, &channels, 4);
    if (!data) return std::nullopt;
    http::Image image;
    image.width = w;
    image.height = h;
    image.rgba.assign(data, data + size_t(w) * size_t(h) * 4);
    stbi_image_free(data);
    return image;
}

std::string ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// how much there is to see in a frame: its brightness's spread, none for a
// dark one
double Busyness(const video::RgbFrame& f) {
    double sum = 0, sum2 = 0;
    size_t n = 0;
    for (size_t i = 0; i < f.pixels.size(); i += 7) {
        const uint32_t p = f.pixels[i];
        const double y = 0.299 * ((p >> 16) & 255) + 0.587 * ((p >> 8) & 255) + 0.114 * (p & 255);
        sum += y;
        sum2 += y * y;
        n++;
    }
    if (n == 0) return 0;
    const double mean = sum / double(n);
    if (mean < 16) return 0;
    return std::sqrt(std::max(0.0, sum2 / double(n) - mean * mean));
}

// the frame at its shown shape, kWidth x kHeight at most, each pixel the
// average of those it covers
http::Image Shrink(const video::RgbFrame& f) {
    const float aspect = float(f.width) * f.pixel_aspect / float(f.height);
    int w = int(std::lround(kHeight * aspect)), h = kHeight;
    if (w > kWidth) {
        w = kWidth;
        h = std::max(1, int(std::lround(kWidth / aspect)));
    }
    w = std::max(w, 1);
    http::Image out;
    out.width = w;
    out.height = h;
    out.rgba.resize(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; y++) {
        const uint32_t y0 = uint32_t(uint64_t(y) * f.height / uint32_t(h));
        const uint32_t y1 = std::max(y0 + 1, uint32_t(uint64_t(y + 1) * f.height / uint32_t(h)));
        for (int x = 0; x < w; x++) {
            const uint32_t x0 = uint32_t(uint64_t(x) * f.width / uint32_t(w));
            const uint32_t x1 = std::max(x0 + 1, uint32_t(uint64_t(x + 1) * f.width / uint32_t(w)));
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (uint32_t sy = y0; sy < y1 && sy < f.height; sy++) {
                for (uint32_t sx = x0; sx < x1 && sx < f.width; sx++) {
                    const uint32_t p = f.pixels[size_t(sy) * f.width + sx];
                    r += (p >> 16) & 255;
                    g += (p >> 8) & 255;
                    b += p & 255;
                    n++;
                }
            }
            uint8_t* o = &out.rgba[(size_t(y) * size_t(w) + size_t(x)) * 4];
            n = std::max(n, 1u);
            o[0] = uint8_t(r / n);
            o[1] = uint8_t(g / n);
            o[2] = uint8_t(b / n);
            o[3] = 255;
        }
    }
    return out;
}

void SaveJpeg(const fs::path& path, const http::Image& image) {
    std::string bytes;
    const auto append = [](void* context, void* data, int size) {
        static_cast<std::string*>(context)->append(static_cast<const char*>(data), size_t(size));
    };
    if (!stbi_write_jpg_to_func(append, &bytes, image.width, image.height, 4, image.rgba.data(), 85)) return;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path temp = path;
    temp += ".partial";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        if (!out) return;
    }
    fs::rename(temp, path, ec);
}

std::optional<http::Image> FromFile(const fs::path& video, bool can_decode) {
    const fs::path thumb = video::ThumbnailPath(video);
    if (Fresh(thumb, video)) {
        if (auto image = DecodeJpeg(ReadFile(thumb))) return image;
    }
    if (!can_decode) return std::nullopt;
    std::string error;
    std::unique_ptr<video::VideoDecoder> decoder = video::OpenVideo(video, error);
    if (!decoder) return std::nullopt;
    // its size too, while it's open
    if (uint32_t w = 0, h = 0; decoder->StoredSize(w, h) && !Fresh(video::SizePath(video), video)) SaveSize(video, w, h);
    // a little bigger than the thumbnail, so its pixels are averages
    decoder->ShrinkFor(kWidth * 3 / 2, kHeight * 3 / 2, video::Fit::kFit, 16.0f / 9.0f);
    std::optional<video::RgbFrame> best;
    double best_score = -1;
    for (const double t : kFrameTimes) {
        video::RgbFrame frame;
        if (!decoder->Seek(t) || !decoder->Read(frame) || frame.width == 0 || frame.height == 0) continue;
        const double score = Busyness(frame);
        if (score > best_score) {
            best_score = score;
            best = std::move(frame);
        }
        if (best_score >= kBusyEnough) break;
    }
    if (!best) return std::nullopt;
    http::Image image = Shrink(*best);
    SaveJpeg(thumb, image);
    return image;
}

std::optional<http::Image> FromSite(const std::string& url) {
    const web::Reply reply = web::Get(url, kMaxDownload);
    if (reply.status != 200 || reply.body.empty() || reply.cut) return std::nullopt;
    return DecodeJpeg(reply.body);
}

}

struct VideoThumbnails::Shared {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Job> waiting;  // the last asked at the back
    std::vector<Done> done;
    std::vector<std::string> dropped;
    // sizes, after any picture
    std::deque<Job> sizes_waiting;
    std::vector<SizeDone> sizes_done;
    std::vector<std::string> sizes_dropped;
    bool stop = false;
    bool started = false;
};

namespace {

void Work(std::shared_ptr<VideoThumbnails::Shared> shared) {
    std::string error;
    const bool can_decode = video::StartVideoThread(error);
    for (;;) {
        Job job;
        {
            std::unique_lock lock(shared->mutex);
            shared->wake.wait(lock, [&] {
                return shared->stop || !shared->waiting.empty() || !shared->sizes_waiting.empty();
            });
            if (shared->stop) break;
            std::deque<Job>& from = shared->waiting.empty() ? shared->sizes_waiting : shared->waiting;
            job = std::move(from.back());
            from.pop_back();
        }
        if (job.kind == Job::Kind::kSize) {
            std::optional<VideoSize> size = ReadSize(rex::string::to_path(job.where), can_decode);
            std::lock_guard lock(shared->mutex);
            shared->sizes_done.push_back({std::move(job.key), size});
            continue;
        }
        std::optional<http::Image> image =
            job.kind == Job::Kind::kFile ? FromFile(rex::string::to_path(job.where), can_decode) : FromSite(job.where);
        std::lock_guard lock(shared->mutex);
        shared->done.push_back({std::move(job.key), std::move(image)});
    }
    if (can_decode) video::EndVideoThread();
}

}

std::string ResultThumbnailUrl(const video::YtCandidate& c) {
    const bool youtube = c.url.find("youtube.com") != std::string::npos || c.url.find("youtu.be") != std::string::npos;
    if (!youtube || c.id.size() != 11) return {};
    for (const char ch : c.id) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                        ch == '-' || ch == '_';
        if (!ok) return {};
    }
    // 320 x 180, without the bars the bigger ones have
    return "https://i.ytimg.com/vi/" + c.id + "/mqdefault.jpg";
}

VideoThumbnails::VideoThumbnails(const Skin& skin) : skin_(skin), shared_(std::make_shared<Shared>()) {}

VideoThumbnails::~VideoThumbnails() {
    // the thread's let go, not waited on: it may be in a download
    std::lock_guard lock(shared_->mutex);
    shared_->stop = true;
    shared_->wake.notify_all();
}

void VideoThumbnails::Poll() {
    std::vector<Done> done;
    std::vector<std::string> dropped;
    std::vector<SizeDone> sizes_done;
    std::vector<std::string> sizes_dropped;
    {
        std::lock_guard lock(shared_->mutex);
        done.swap(shared_->done);
        dropped.swap(shared_->dropped);
        sizes_done.swap(shared_->sizes_done);
        sizes_dropped.swap(shared_->sizes_dropped);
    }
    // a size let go is asked again; one that can't be read stays unknown
    for (const std::string& key : sizes_dropped) sizes_.erase(key);
    for (SizeDone& d : sizes_done) {
        if (const auto it = sizes_.find(d.key); it != sizes_.end()) it->second = d.size;
    }
    for (const std::string& key : dropped) {
        const auto it = entries_.find(key);
        if (it != entries_.end() && it->second.state == Thumbnail::State::kLoading) entries_.erase(it);
    }
    for (Done& d : done) {
        const auto it = entries_.find(d.key);
        if (it == entries_.end()) continue;
        Entry& e = it->second;
        if (d.image && d.image->width > 0 && d.image->height > 0) {
            e.texture = skin_.MakeTexture(*d.image);
            e.aspect = float(d.image->width) / float(d.image->height);
        }
        e.state = e.texture ? Thumbnail::State::kReady : Thumbnail::State::kNone;
    }
    Trim();
}

Thumbnail VideoThumbnails::OfFile(const fs::path& video, int64_t written) {
    return Ask("file:" + std::to_string(written) + ":" + rex::string::PathToUTF8(video), int(Job::Kind::kFile),
               rex::string::PathToUTF8(video));
}

Thumbnail VideoThumbnails::OfResult(const video::YtCandidate& candidate) {
    const std::string url = ResultThumbnailUrl(candidate);
    if (url.empty()) return {};
    return Ask("web:" + url, int(Job::Kind::kSite), url);
}

std::optional<VideoSize> VideoThumbnails::SizeOf(const fs::path& video, int64_t written) {
    std::string key = std::to_string(written) + ":" + rex::string::PathToUTF8(video);
    const auto it = sizes_.find(key);
    if (it != sizes_.end()) return it->second;
    sizes_.emplace(key, std::nullopt);
    std::lock_guard lock(shared_->mutex);
    shared_->sizes_waiting.push_back({std::move(key), Job::Kind::kSize, rex::string::PathToUTF8(video)});
    while (shared_->sizes_waiting.size() > kMaxSizesWaiting) {
        shared_->sizes_dropped.push_back(std::move(shared_->sizes_waiting.front().key));
        shared_->sizes_waiting.pop_front();
    }
    Start();
    shared_->wake.notify_one();
    return std::nullopt;
}

std::string SizeLabel(const VideoSize& size) {
    const int lines = std::min(size.width, size.height);
    if (lines >= 2000) return std::min(size.width, size.height) >= 4000 ? "8K" : "4K";
    return std::to_string(lines) + "p";
}

void VideoThumbnails::Start() {
    if (shared_->started) return;
    shared_->started = true;
    std::thread(Work, shared_).detach();
}

Thumbnail VideoThumbnails::Ask(const std::string& key, int kind, const std::string& where) {
    const int frame = ImGui::GetFrameCount();
    auto it = entries_.find(key);
    if (it == entries_.end()) {
        it = entries_.emplace(key, Entry{}).first;
        std::lock_guard lock(shared_->mutex);
        shared_->waiting.push_back({key, Job::Kind(kind), where});
        while (shared_->waiting.size() > kMaxWaiting) {
            shared_->dropped.push_back(std::move(shared_->waiting.front().key));
            shared_->waiting.pop_front();
        }
        Start();
        shared_->wake.notify_one();
    }
    Entry& e = it->second;
    e.last_used = frame;
    return {e.state, e.texture.get(), e.aspect};
}

void VideoThumbnails::Trim() {
    if (entries_.size() <= kMaxKept) return;
    std::vector<std::pair<int, std::string>> by_use;
    // not one drawn lately: the GPU may still have a frame of it to draw
    const int recent = ImGui::GetFrameCount() - 10;
    for (const auto& [key, e] : entries_) {
        if (e.state != Thumbnail::State::kLoading && e.last_used < recent) by_use.emplace_back(e.last_used, key);
    }
    std::sort(by_use.begin(), by_use.end());
    const size_t excess = entries_.size() - kMaxKept * 3 / 4;
    for (size_t i = 0; i < by_use.size() && i < excess; i++) entries_.erase(by_use[i].second);
}

}
