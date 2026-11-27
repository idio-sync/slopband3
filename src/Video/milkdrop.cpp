#include "src/Video/milkdrop.h"

#include <rex/logging/logger.h>

#include <algorithm>
#include <chrono>

namespace band3::visualizer {

namespace {

// drawn at twice the look's size, then each 2 x 2 averaged: smoother lines
constexpr int kSupersample = 2;
// a preset whose frames take longer than this, on average over its first
// kTimedFrames, is passed over: it would hold the venue's drawing back
constexpr double kSlowMs = 22.0;
constexpr int kTimedFrames = 45;
// a preset's blend into the next
constexpr double kBlendSeconds = 2.5;

std::string PathText(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

}

Milkdrop::Milkdrop() = default;

Milkdrop::~Milkdrop() {
    if (pm_ && api_) api_->destroy(pm_);
}

void Milkdrop::Failed(const char* preset, const char* message, void* self) {
    auto* m = static_cast<Milkdrop*>(self);
    REXLOG_WARN("MilkDrop preset {} failed: {}", preset ? preset : "?", message ? message : "?");
    if (preset) m->bad_.insert(std::filesystem::path(std::u8string(
                    reinterpret_cast<const char8_t*>(preset))));
    // the next frame picks another
    m->shown_.clear();
}

bool Milkdrop::Ready(std::string& error) {
    if (tried_) {
        error = error_;
        return pm_ != nullptr;
    }
    tried_ = true;
    api_ = video::LoadProjectm(error_);
    if (!api_) {
        error = error_ = "projectM isn't there (" + error_ + ")";
        return false;
    }
    gl_ = std::make_unique<video::OffscreenGl>();
    if (!gl_->Create(error_)) {
        error = error_ = "no OpenGL context for it: " + error_;
        gl_.reset();
        return false;
    }
    pm_ = api_->create();
    if (!pm_) {
        error = error_ = "projectM couldn't start (OpenGL 3.3 needed)";
        gl_.reset();
        return false;
    }
    // band3 picks the presets and when they change
    api_->set_preset_locked(pm_, true);
    api_->set_preset_duration(pm_, 1e9);
    api_->set_hard_cut_enabled(pm_, false);
    api_->set_soft_cut_duration(pm_, kBlendSeconds);
    api_->set_aspect_correction(pm_, true);
    api_->set_fps(pm_, 60);
    api_->set_preset_switch_failed_event_callback(pm_, &Milkdrop::Failed, this);
    describe_ = std::string("projectM") + (api_->opengl_render_frame_fbo ? "" : " 4.1") + ", " +
                gl_->Describe();
    return true;
}

bool Milkdrop::Bad(const std::filesystem::path& preset) const { return bad_.count(preset) > 0; }

bool Milkdrop::Render(const std::filesystem::path& preset,
                      const std::vector<std::filesystem::path>& textures, double t,
                      std::span<const float> pcm, int w, int h, std::vector<Rgb>& out) {
    if (!pm_ || w <= 0 || h <= 0) return false;
    const int pw = w * kSupersample, ph = h * kSupersample;
    std::string error;
    if (!gl_->Size(pw, ph, !api_->opengl_render_frame_fbo, error)) {
        REXLOG_WARN("MilkDrop: {}", error);
        return false;
    }
    if (pw != pm_w_ || ph != pm_h_) {
        api_->set_window_size(pm_, size_t(pw), size_t(ph));
        pm_w_ = pw;
        pm_h_ = ph;
    }
    if (preset != shown_) {
        if (api_->set_texture_search_paths && !textures.empty()) {
            std::vector<std::string> text;
            for (const auto& p : textures) text.push_back(PathText(p));
            std::vector<const char*> paths;
            for (const auto& s : text) paths.push_back(s.c_str());
            api_->set_texture_search_paths(pm_, paths.data(), paths.size());
        }
        api_->load_preset_file(pm_, PathText(preset).c_str(), !shown_.empty());
        // Failed may have run, and cleared it: the next frame picks another
        if (!bad_.count(preset)) shown_ = preset;
        timed_frames_ = 0;
        timed_ms_ = 0;
    }

    // the mix since the last frame, in projectM's pieces
    const unsigned int most = std::max(1u, api_->pcm_get_max_samples());
    for (size_t at = 0; at + 1 < pcm.size();) {
        const unsigned int frames = unsigned(std::min<size_t>(most, (pcm.size() - at) / 2));
        api_->pcm_add_float(pm_, pcm.data() + at, frames, 2);
        at += size_t(frames) * 2;
    }
    // the song's clock moving on, never back (a restart starts it afresh)
    if (!started_ || t < last_t_ - 0.5) {
        started_ = true;
    } else {
        clock_ += std::clamp(t - last_t_, 0.0, 0.25);
    }
    last_t_ = t;
    if (api_->set_frame_time) api_->set_frame_time(pm_, clock_);

    const auto begun = std::chrono::steady_clock::now();
    if (api_->opengl_render_frame_fbo) {
        api_->opengl_render_frame_fbo(pm_, gl_->Framebuffer());
    } else {
        api_->opengl_render_frame(pm_);
    }
    if (!gl_->Read(rgba_)) return false;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count();
    if (++timed_frames_ <= kTimedFrames) {
        timed_ms_ += ms;
        if (timed_frames_ == kTimedFrames && timed_ms_ / kTimedFrames > kSlowMs) {
            REXLOG_INFO("MilkDrop preset {} takes {:.1f} ms a frame: passed over",
                        PathText(shown_), timed_ms_ / kTimedFrames);
            bad_.insert(shown_);
        }
    }

    // each 2 x 2 averaged, its rows top first (OpenGL's are bottom first)
    out.resize(size_t(w) * size_t(h));
    const float k = 1.0f / (255.0f * kSupersample * kSupersample);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int r = 0, g = 0, b = 0;
            for (int sy = 0; sy < kSupersample; sy++) {
                const int row = ph - 1 - (y * kSupersample + sy);
                const uint8_t* px = &rgba_[(size_t(row) * size_t(pw) + size_t(x * kSupersample)) * 4];
                for (int sx = 0; sx < kSupersample; sx++, px += 4) {
                    r += px[0];
                    g += px[1];
                    b += px[2];
                }
            }
            out[size_t(y) * size_t(w) + size_t(x)] = {float(r) * k, float(g) * k, float(b) * k};
        }
    }
    return true;
}

}
