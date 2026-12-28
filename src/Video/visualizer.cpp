#include "src/Video/visualizer.h"

#include <rex/logging/logger.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "kMontserratExtraBold.h"
#include "src/Audio/mix_recorder.h"
#include "src/Lights/stagekit.h"
#include "src/Net/album_art.h"
#include "src/Net/http_game.h"
#include "src/Net/http_server.h"
#include "src/Net/lyrics.h"
#include "src/Video/milkdrop.h"
#include "src/Video/milkdrop_presets.h"
#include "src/Video/picture_convert.h"
#include "src/Video/song_audio.h"
#include "src/Video/video_decoder.h"
#include "src/Video/video_files.h"
#include "src/Video/visualizer_audio.h"
#include "src/Video/visualizer_palette.h"
#include "src/Video/visualizer_song.h"
#include "src/Video/visualizer_styles.h"
#include "src/Video/visualizer_text.h"
#include "src/config.h"
#include "src/notices.h"
#include "src/paths.h"
#include "src/settings.h"

namespace band3::visualizer {

namespace {

using Clock = std::chrono::steady_clock;

// the screen's shape, which the planes are stretched over
constexpr float kScreenAspect = 16.0f / 9.0f;
// the widest the looks are drawn at before they're scaled up to the planes:
// soft light scales up well, and a frame takes a few milliseconds
constexpr uint32_t kDrawWidth = 480;
// the album art's size for the album art look: half the cover's 256, soft
// enlarged but still the cover
constexpr int kArtSize = 128;
// how fast a note's flare falls, a second
constexpr double kHitFall = 7.0, kDrumFall = 9.0;
// the lyrics' font's baked size
constexpr float kFontPixels = 64.0f;
// the ini key a song's own look is kept under
constexpr char kIniKey[] = "visualizer";
// and its own MilkDrop preset, by its path in the presets folder
constexpr char kPresetIniKey[] = "visualizer_preset";
// the game's mix kept for projectM: a quarter second at 48 kHz
constexpr size_t kPcmFrames = audio::kMixRate / 4;

int64_t Now() { return Clock::now().time_since_epoch().count(); }
double SecondsSince(int64_t then) {
    return std::chrono::duration<double>(Clock::duration(Now() - then)).count();
}

// what's known of the song, a step at a time
struct SongData {
    std::string shortname;
    SongChart chart;
    bool chart_read = false;
    Palette palette;
    Picture art;
    std::string genre;
    std::optional<Style> own_style;  // its .ini's
    // the MilkDrop presets, where they are, when they change, and the song's own
    std::filesystem::path presets_folder;
    std::shared_ptr<const std::vector<std::string>> presets;
    std::vector<double> cuts;
    std::optional<std::string> own_preset;
    AudioFeatures audio;
    bool live = false;  // its audio can't be read ahead: the mix as it plays
};

std::atomic<bool> g_venue{false};
std::atomic<uint64_t> g_lights{0};
std::atomic<int64_t> g_streak_broken{0};
std::atomic<int64_t> g_last_frame{0};
std::atomic<bool> g_want_mix{false};
std::mutex g_overdrive_mutex;
std::set<uint32_t> g_overdrive;  // the streak meters in overdrive
std::mutex g_live_mutex;
LiveBands g_live;
PcmRing g_pcm(kPcmFrames);
// projectM couldn't start: the milkdrop look's left out of the key's and auto's picks
std::atomic<bool> g_milkdrop_failed{false};

std::string_view Label(Style style) {
    switch (style) {
        case Style::kAlbumArt: return "Album art";
        case Style::kBand: return "A light for each player";
        case Style::kWarp: return "Warp";
        case Style::kLyrics: return "Lyrics";
        case Style::kLedWall: return "LED wall";
        case Style::kSpectrum: return "Spectrum bars";
        case Style::kMilkdrop: return "MilkDrop presets";
        default: return "";
    }
}

// <shortname>.ini in the first videos folder that has one, else the first folder
std::filesystem::path SongIni(std::string_view shortname) {
    const std::vector<std::filesystem::path> folders = video::MusicVideoFolders();
    std::error_code ec;
    for (const auto& folder : folders) {
        const auto ini = folder / (std::string(shortname) + ".ini");
        if (std::filesystem::exists(ini, ec)) return ini;
    }
    return folders.empty() ? std::filesystem::path(std::string(shortname) + ".ini")
                           : folders.front() / (std::string(shortname) + ".ini");
}

std::optional<Style> IniStyle(std::string_view shortname) {
    const std::string text = video::ReadIni(SongIni(shortname));
    if (const auto value = video::FindIniValue(text, kIniKey)) return ParseStyle(*value);
    return std::nullopt;
}

std::optional<std::string> IniPreset(std::string_view shortname) {
    const std::string text = video::ReadIni(SongIni(shortname));
    if (auto value = video::FindIniValue(text, kPresetIniKey); value && !value->empty()) return value;
    return std::nullopt;
}

// visualizer_presets_folder, resolved as the videos folder is (empty: milkdrop)
std::filesystem::path PresetsFolder() {
    std::string folder = REXCVAR_GET(visualizer_presets_folder);
    if (folder.empty()) folder = "milkdrop";
    return paths::Resolve(folder, IniAnchor());
}

bool MilkdropUsable(const SongData& d) {
    return d.presets && !d.presets->empty() && !g_milkdrop_failed;
}

class Visualizer {
public:
    void SetSong(std::string_view shortname, int32_t id) {
        std::lock_guard lock(mutex_);
        if (shortname == song_ && id == id_) return;
        song_ = shortname;
        id_ = id;
        generation_++;
        data_.reset();
        planes_.reset();
        stepped_.reset();
        stepped_preset_.reset();
        shown_preset_.reset();
        loading_ = 0;
        if (song_.empty()) {
            std::lock_guard od(g_overdrive_mutex);
            g_overdrive.clear();
        }
        // read now if its venue is picked already, else when it first draws
        if (!song_.empty() && g_venue) LoadLocked();
    }

    bool Frame(double song_time, const video::PlaneSizes& sizes,
               std::shared_ptr<const video::PlaneSet>& out) {
        std::lock_guard lock(mutex_);
        if (song_.empty()) return false;
        if (!started_) {
            started_ = true;
            std::thread(&Visualizer::Run, this).detach();
        }
        LoadLocked();
        const int64_t now = Now();
        // the song's clock moving (not paused): the next frame is drawn for
        // as far on as the draws are apart
        if (request_.at) {
            request_.moving = song_time != request_.song_time;
            const double gap = std::chrono::duration<double>(Clock::duration(now - request_.at)).count();
            request_.frame_gap = std::clamp(gap, 0.0, 0.1);
        }
        request_.song_time = song_time;
        request_.at = now;
        request_.sizes = sizes;
        pending_ = true;
        wake_.notify_one();
        g_last_frame = now;
        if (planes_ && planes_->y.width == sizes.w && planes_->y.height == sizes.h &&
            planes_->cr.width == sizes.cw && planes_->cr.height == sizes.ch) {
            out = planes_;
        } else {
            out = Black(sizes);
        }
        return true;
    }

    void Step() {
        Style next;
        std::string song;
        {
            std::lock_guard lock(mutex_);
            if (song_.empty() || !shown_style_) return;
            next = visualizer::StepStyle(*shown_style_, 1);
            if (next == Style::kMilkdrop && !(data_ && MilkdropUsable(*data_)))
                next = visualizer::StepStyle(next, 1);
            stepped_ = next;
            song = song_;
        }
        const std::filesystem::path ini = SongIni(song);
        std::error_code ec;
        std::filesystem::create_directories(ini.parent_path(), ec);
        const bool saved = video::WriteIniValues(ini, {{kIniKey, std::string(StyleName(next))}});
        const std::string line = std::format("{}{}", Label(next), saved ? ", saved for this song" : "");
        REXLOG_INFO("Visualizer: {} for {}{}", StyleName(next), song,
                    saved ? "" : std::format(" (not saved: {} couldn't be written)", ini.string()));
        notices::Post({.key = "visualizer_style", .title = "Visualizer", .line = line});
    }

    void StepPreset() {
        std::string song, next;
        {
            std::lock_guard lock(mutex_);
            if (song_.empty() || shown_style_ != Style::kMilkdrop || !shown_preset_ || !data_ ||
                !data_->presets || data_->presets->empty())
                return;
            const std::vector<std::string>& list = *data_->presets;
            const auto at = std::lower_bound(list.begin(), list.end(), *shown_preset_);
            const size_t i = at == list.end() ? 0 : size_t(at - list.begin());
            next = list[(i + 1) % list.size()];
            stepped_preset_ = next;
            song = song_;
        }
        const std::filesystem::path ini = SongIni(song);
        std::error_code ec;
        std::filesystem::create_directories(ini.parent_path(), ec);
        const bool saved = video::WriteIniValues(ini, {{kPresetIniKey, next}});
        REXLOG_INFO("Visualizer: MilkDrop preset {} for {}{}", next, song, saved ? "" : " (not saved)");
        const std::string name = std::filesystem::path(next).stem().string();
        notices::Post({.key = "visualizer_preset",
                       .title = "MilkDrop",
                       .line = name + (saved ? ", saved for this song" : "")});
    }

private:
    struct Request {
        double song_time = 0;
        int64_t at = 0;
        bool moving = false;
        double frame_gap = 1.0 / 30;
        video::PlaneSizes sizes;
    };

    static std::shared_ptr<const video::PlaneSet> Black(const video::PlaneSizes& sizes) {
        auto black = std::make_shared<video::PlaneSet>();
        black->y.Resize(sizes.w, sizes.h, video::kBlackY);
        black->cr.Resize(sizes.cw, sizes.ch, video::kNeutralC);
        black->cb.Resize(sizes.cw, sizes.ch, video::kNeutralC);
        return black;
    }

    // starts reading the song, once for each song
    void LoadLocked() {
        if (song_.empty() || loading_ == generation_) return;
        loading_ = generation_;
        std::thread(&Visualizer::Load, this, generation_, song_, id_).detach();
    }

    // what's newer of the song, if it's still the song
    void Publish(uint64_t generation, const SongData& data) {
        std::lock_guard lock(mutex_);
        if (generation != generation_) return;
        data_ = std::make_shared<const SongData>(data);
        wake_.notify_one();
    }

    bool Current(uint64_t generation) {
        std::lock_guard lock(mutex_);
        return generation == generation_;
    }

    void Load(uint64_t generation, std::string song, int32_t id) {
        SongData data;
        data.shortname = song;
        data.palette = PaletteFor(song);
        data.own_style = IniStyle(song);
        data.own_preset = IniPreset(song);
        data.presets_folder = PresetsFolder();
        data.presets = std::make_shared<const std::vector<std::string>>(FindPresets(data.presets_folder));
        Publish(generation, data);

        // the game's files: the chart, the album art, the genre
        std::optional<std::string> midi, art;
        std::string genre;
        // a few times: the game's thread can be busy a while as a song loads
        bool asked = false;
        for (int attempt = 0; attempt < 6 && !asked && Current(generation); attempt++) {
            asked = http::RunOnGameThreadAndWait([&](PPCContext& ctx, uint8_t* base) {
                midi = http::game::MidiFile(ctx, base, song);
                art = http::game::AlbumArtFile(ctx, base, song);
                if (id > 0) {
                    const auto details = http::game::Details(ctx, base, {id});
                    if (!details.empty()) genre = details.front().genre;
                }
            });
        }
        if (!asked) REXLOG_WARN("Visualizer: the game didn't read {}'s files in time", song);
        if (!Current(generation)) return;
        if (midi) {
            if (const auto file = lyrics::ReadMidi(*midi)) {
                data.chart = ChartFromMidi(*file);
                data.chart_read = true;
                data.cuts = PresetCuts(data.chart);
            } else {
                REXLOG_WARN("Visualizer: {}'s MIDI file isn't one band3 can read", song);
            }
        }
        if (art) {
            if (const auto image = http::DecodeXboxBitmap(*art)) {
                data.palette = PaletteFromImage(image->rgba.data(), image->width, image->height, song);
                data.art = ShrinkPicture(image->rgba.data(), image->width, image->height, kArtSize);
                LevelPicture(data.art);
            }
        }
        data.genre = genre;
        Publish(generation, data);

        // its audio, each part's loudness through it
        const auto started = Clock::now();
        video::SongAudioFile audio;
        std::string error;
        const video::SongAudioResult result = video::PackageSongAudio(song, audio, error);
        if (!Current(generation)) return;
        if (result == video::SongAudioResult::kOk) {
            std::optional<FeatureBuilder> builder;
            const bool decoded = video::DecodeOggVorbis(
                std::span(audio.mogg).subspan(std::min<size_t>(audio.ogg_offset, audio.mogg.size())),
                video::kPackageSongSeconds,
                [&](const video::AudioBlock& block) {
                    if (!builder) builder.emplace(StemsFor(audio.tracks, block.channels));
                    builder->Add(block);
                },
                error);
            if (decoded && builder) data.audio = builder->Finish();
        }
        data.live = data.audio.empty();
        if (data.live) {
            REXLOG_INFO("Visualizer: {}'s audio can't be read ahead ({}), so it follows the mix as "
                        "it plays",
                        song,
                        result == video::SongAudioResult::kEncrypted ? "encrypted"
                        : result == video::SongAudioResult::kNotFound ? "not found"
                        : error.empty() ? "unreadable" : error);
        }
        std::string parts;
        for (int p = 0; p < kPartCount; p++) {
            static constexpr const char* kNames[] = {"guitar", "bass", "drums", "vocals", "keys", "backing"};
            if (data.audio.present[size_t(p)] || !data.chart.notes[size_t(p)].empty())
                parts += std::string(parts.empty() ? "" : ", ") + kNames[p];
        }
        REXLOG_INFO("Visualizer for {}: {} beats, {} sections, {} lyric lines; parts {}; audio {} "
                    "in {:.1f} s{}; genre {}; {} MilkDrop presets",
                    song, data.chart.beats.size(), data.chart.sections.size(),
                    data.chart.lines.size(), parts.empty() ? "unknown" : parts,
                    data.live ? "live" : audio.tracks ? "by part" : "as a whole",
                    std::chrono::duration<double>(Clock::now() - started).count(),
                    art ? "" : ", no album art", genre.empty() ? "unknown" : genre,
                    data.presets ? data.presets->size() : 0);
        Publish(generation, data);
    }

    void Run() {
        TextFont font;
        font.Load(std::span(kMontserratExtraBold, sizeof(kMontserratExtraBold)), kFontPixels);
        Renderer renderer;
        Milkdrop milkdrop;
        video::RgbFrame rgb;
        double drawn_time = -1e9;
        std::shared_ptr<const SongData> drawn_data;
        std::unique_lock lock(mutex_);
        for (;;) {
            wake_.wait(lock, [this] { return pending_; });
            pending_ = false;
            const Request r = request_;
            const uint64_t generation = generation_;
            std::shared_ptr<const SongData> data = data_;
            const std::optional<Style> stepped = stepped_;
            const std::optional<std::string> stepped_preset = stepped_preset_;
            lock.unlock();

            const double t = r.song_time + (r.moving ? r.frame_gap : 0.0);
            // paused, with nothing new: the frame showing stays
            const bool same = t == drawn_time && data == drawn_data && !r.moving;
            std::shared_ptr<video::PlaneSet> planes;
            Style style = Style::kAlbumArt;
            std::optional<std::string> preset;
            if (!same && r.sizes.w && r.sizes.h) {
                style = Draw(data, stepped, stepped_preset, t, font, renderer, milkdrop, r.sizes, rgb,
                             preset);
                planes = std::make_shared<video::PlaneSet>();
                video::ToPlanes(rgb, video::Fit::kStretch, kScreenAspect, r.sizes.w, r.sizes.h,
                                r.sizes.cw, r.sizes.ch, *planes);
                drawn_time = t;
                drawn_data = data;
            }

            lock.lock();
            if (planes && generation == generation_) {
                planes_ = std::move(planes);
                shown_style_ = style;
                shown_preset_ = preset;
            }
        }
    }

    // a frame of the song at t
    Style Draw(const std::shared_ptr<const SongData>& data, const std::optional<Style>& stepped,
               const std::optional<std::string>& stepped_preset, double t, const TextFont& font,
               Renderer& renderer, Milkdrop& milkdrop, const video::PlaneSizes& sizes,
               video::RgbFrame& rgb, std::optional<std::string>& preset_shown) {
        static const SongData kNothing = [] {
            SongData d;
            d.palette = PaletteFor("");
            return d;
        }();
        const SongData& d = data ? *data : kNothing;
        const SongChart& chart = d.chart;
        const bool band_shown = !REXCVAR_GET(visualizer_hide_band);

        Style style;
        if (stepped) {
            style = *stepped;
        } else if (d.own_style) {
            style = *d.own_style;
        } else if (const auto picked = ParseStyle(REXCVAR_GET(visualizer_style))) {
            style = *picked;
        } else {
            style = AutoStyle(d.shortname, d.genre, band_shown, !chart.lines.empty(),
                              MilkdropUsable(d));
        }
        const uint32_t w = std::clamp<uint32_t>(sizes.w, 160, kDrawWidth);
        const uint32_t h = std::max<uint32_t>(90, w * 9 / 16);

        FrameInputs in;
        in.t = t;
        in.beat = BeatAt(chart, t);
        in.section = SectionAt(chart, t);
        if (in.section >= 0) {
            const Section& s = chart.sections[size_t(in.section)];
            in.section_name = s.name;
            in.since_section = t - s.start;
        }
        g_want_mix = d.live || style == Style::kMilkdrop;
        if (!d.audio.empty()) {
            in.audio = d.audio.At(t);
        } else if (d.live) {
            std::lock_guard live(g_live_mutex);
            in.audio = g_live.Levels();
        }
        for (int p = 0; p < kPartCount; p++) {
            const auto& notes = chart.notes[size_t(p)];
            if (!notes.empty()) in.hit[size_t(p)] = float(std::exp(-SinceLast(notes, t) * kHitFall));
            in.present[size_t(p)] = !notes.empty() || d.audio.present[size_t(p)];
        }
        // before the chart's read, or a chart with no parts: the band's four
        if (!d.chart_read || std::none_of(in.present.begin(), in.present.end(), [](bool b) { return b; })) {
            for (int p : {kGuitar, kBass, kDrums, kVocals}) in.present[size_t(p)] = true;
        }
        in.kick = float(std::exp(-SinceLast(chart.kicks, t) * kDrumFall));
        in.snare = float(std::exp(-SinceLast(chart.snares, t) * kDrumFall));
        in.cymbal = float(std::exp(-SinceLast(chart.cymbals, t) * kDrumFall));
        // without drum notes, the mix's lows kick
        if (chart.kicks.empty()) in.kick = in.audio.band[kLow] * in.audio.band[kLow];

        const lights::StageKit kit = lights::UnpackStageKit(g_lights.load());
        in.lights.red = float(std::popcount(kit.red)) / 8;
        in.lights.yellow = float(std::popcount(kit.yellow)) / 8;
        in.lights.green = float(std::popcount(kit.green)) / 8;
        in.lights.blue = float(std::popcount(kit.blue)) / 8;
        in.lights.strobe = kit.strobe;
        in.lights.fog = kit.fog;
        {
            std::lock_guard od(g_overdrive_mutex);
            in.overdrive = !g_overdrive.empty();
        }
        if (const int64_t broken = g_streak_broken.load())
            in.streak_break = float(std::exp(-SecondsSince(broken) * 4.0));

        in.line = LineAt(chart, t);
        if (in.line) {
            const auto at = chart.lines.begin() + (in.line - chart.lines.data());
            if (at + 1 != chart.lines.end()) in.next_line = &*(at + 1);
        }
        in.palette = &d.palette;
        in.art = d.art.size > 0 ? &d.art : nullptr;
        in.font = &font;
        in.intensity = ParseIntensity(REXCVAR_GET(visualizer_intensity));
        in.no_flashing = REXCVAR_GET(visualizer_no_flashing);
        in.band_shown = band_shown;

        if (style == Style::kMilkdrop) {
            in.external = DrawMilkdrop(d, stepped_preset, t, milkdrop, int(w), int(h), preset_shown);
        }
        renderer.Render(style, in, int(w), int(h), rgb);
        return style;
    }

    // the milkdrop look's frame: the preset the key picked, else the song's
    // own, else the one for this stretch of the song; null (the warp stands
    // in) without projectM or presets
    const std::vector<Rgb>* DrawMilkdrop(const SongData& d, const std::optional<std::string>& stepped,
                                         double t, Milkdrop& milkdrop, int w, int h,
                                         std::optional<std::string>& shown) {
        g_pcm.Take(pcm_);
        if (!MilkdropUsable(d)) {
            if (!no_presets_logged_ && d.presets) {
                no_presets_logged_ = true;
                REXLOG_WARN("MilkDrop: no presets (.milk) in {}; the warp stands in",
                            d.presets_folder.string());
            }
            return nullptr;
        }
        std::string error;
        if (!milkdrop.Ready(error)) {
            if (!g_milkdrop_failed.exchange(true))
                REXLOG_WARN("MilkDrop: {}; the warp stands in", error);
            return nullptr;
        }
        if (!milkdrop_logged_) {
            milkdrop_logged_ = true;
            REXLOG_INFO("MilkDrop: {}", milkdrop.Describe());
        }
        const std::vector<std::string>& list = *d.presets;
        const auto listed = [&](const std::optional<std::string>& p) {
            return p && std::binary_search(list.begin(), list.end(), *p) &&
                   !milkdrop.Bad(d.presets_folder / *p);
        };
        std::string pick;
        if (listed(stepped)) {
            pick = *stepped;
        } else if (listed(d.own_preset)) {
            pick = *d.own_preset;
        } else {
            const size_t i = PresetFor(d.shortname, PresetSegment(d.cuts, t), list.size(),
                                       [&](size_t k) { return milkdrop.Bad(d.presets_folder / list[k]); });
            pick = list[i];
        }
        const std::vector<std::filesystem::path> textures = {d.presets_folder,
                                                             d.presets_folder / "textures"};
        if (!milkdrop.Render(d.presets_folder / pick, textures, t, pcm_, w, h, milkdrop_frame_))
            return nullptr;
        shown = pick;
        return &milkdrop_frame_;
    }

    // the render thread's
    std::vector<float> pcm_;
    std::vector<Rgb> milkdrop_frame_;
    bool no_presets_logged_ = false, milkdrop_logged_ = false;

    std::mutex mutex_;
    std::condition_variable wake_;
    bool started_ = false;
    std::string song_;
    int32_t id_ = 0;
    uint64_t generation_ = 0;
    uint64_t loading_ = 0;  // the generation being read
    std::shared_ptr<const SongData> data_;
    Request request_;
    bool pending_ = false;
    std::shared_ptr<const video::PlaneSet> planes_;
    std::optional<Style> shown_style_;
    std::optional<Style> stepped_;  // the key's pick this song
    std::optional<std::string> shown_preset_, stepped_preset_;
};

Visualizer& TheVisualizer() {
    static Visualizer* v = new Visualizer();  // its threads outlive statics at exit
    return *v;
}

}

bool Wanted() {
    if (REXCVAR_GET(visualizers)) return true;
    return settings::ForcedVenue().find("visualizer") != std::string::npos;
}

void SetVenue(bool on) {
    if (on != g_venue.exchange(on) && on) REXLOG_INFO("Visualizer venue");
}
bool Venue() { return g_venue; }

void SetSong(std::string_view shortname, int32_t song_id) {
    TheVisualizer().SetSong(shortname, song_id);
}

void NoteStageKit(uint8_t left, uint8_t right) {
    uint64_t was = g_lights.load();
    while (!g_lights.compare_exchange_weak(
        was, lights::PackStageKit(lights::ApplyStageKit(lights::UnpackStageKit(was), left, right)))) {
    }
}

void NoteOverdrive(uint32_t meter, bool on) {
    std::lock_guard lock(g_overdrive_mutex);
    if (on) {
        g_overdrive.insert(meter);
    } else {
        g_overdrive.erase(meter);
    }
}

void NoteStreakBroken() { g_streak_broken = Now(); }

bool WantsMix() { return g_want_mix.load(std::memory_order_relaxed) && Showing(); }

void NoteMix(const uint8_t* big_endian_planes) {
    float planes[6 * audio::kMixBlockFrames];
    for (size_t i = 0; i < 6 * audio::kMixBlockFrames; ++i) {
        const uint8_t* b = big_endian_planes + 4 * i;
        planes[i] = std::bit_cast<float>(uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 |
                                         uint32_t(b[2]) << 8 | b[3]);
    }
    // kept, so the audio thread doesn't allocate a block
    thread_local std::vector<float> stereo;
    stereo.clear();
    audio::DownmixBlock(planes, stereo);
    float mono[audio::kMixBlockFrames];
    for (size_t i = 0; i < audio::kMixBlockFrames; i++) mono[i] = 0.5f * (stereo[2 * i] + stereo[2 * i + 1]);
    g_pcm.Push(stereo.data(), audio::kMixBlockFrames);
    std::lock_guard lock(g_live_mutex);
    g_live.Add(mono, audio::kMixBlockFrames, audio::kMixRate);
}

bool Frame(double song_time, const video::PlaneSizes& sizes,
           std::shared_ptr<const video::PlaneSet>& out) {
    // turned off, it stops at once, as music videos do
    if (!g_venue || !Wanted()) return false;
    return TheVisualizer().Frame(song_time, sizes, out);
}

bool Showing() {
    const auto half_second =
        std::chrono::duration_cast<Clock::duration>(std::chrono::milliseconds(500)).count();
    return Now() - g_last_frame.load() < half_second;
}

double FrameRate() {
    return REXCVAR_GET(music_video_full_rate) && Showing() ? 60.0 : 0.0;
}

void StepStyle() {
    if (!Showing()) return;
    TheVisualizer().Step();
}

void StepPreset() {
    if (!Showing()) return;
    TheVisualizer().StepPreset();
}

}
