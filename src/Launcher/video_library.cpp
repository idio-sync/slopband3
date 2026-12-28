#include "video_library.h"
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include "src/sdk_compat/filesystem.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include "src/Content/game_song_list.h"
#include "src/Content/package_songs.h"
#include "src/Video/auto_sync.h"
#include "src/Video/music_video.h"
#include "src/Video/song_audio.h"
#include "src/Video/sync_cache.h"
#include "src/Video/video_files.h"

namespace band3::launcher {

namespace fs = std::filesystem;
using video::FetchEnd;

struct VideoLibrary::SyncJob {
    std::mutex mutex;
    fs::path video;
    bool done = false;
    std::optional<video::SyncResult> result;
    std::string error;
};

struct VideoLibrary::SyncAllJob {
    mutable std::mutex mutex;
    std::vector<fs::path> videos;
    SyncAllProgress progress;
    bool stop = false;
};

struct VideoLibrary::FilePick {
    std::mutex mutex;
    bool done = false;
    Song song;
    std::optional<std::string> file;
    std::string error;
};

namespace {

// how often the folder is looked at again while the screen shows, and the songs
constexpr auto kVideosEvery = std::chrono::seconds(2);
constexpr auto kSongsEvery = std::chrono::seconds(10);

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool IsVideo(const fs::path& p) {
    const std::string ext = Lower(rex::string::PathToUTF8(p.extension()));
    return std::any_of(std::begin(video::kVideoExtensions), std::end(video::kVideoExtensions),
                       [&](std::string_view v) { return v == ext; });
}

std::string ReadText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// `video`'s offsets as just saved: the playing video moves too, if it's this
// one (in game, behind the screen)
void ApplyIfPlaying(const fs::path& video) {
    uint64_t song = 0;
    const std::optional<video::VideoFile> playing = video::CurrentMusicVideo(song);
    std::error_code ec;
    if (!playing || !fs::equivalent(playing->path, video, ec)) return;
    const std::string ini = video::ReadIni(video);
    video::SetMusicVideoSegments(song, video::FindStartTime(ini).value_or(0.0),
                                 video::ParseSegments(video::FindIniValue(ini, "video_segments").value_or("")),
                                 video::ParseRate(ini));
}

void SDLCALL OnFilePicked(void* userdata, const char* const* files, int) {
    auto* holder = static_cast<std::shared_ptr<VideoLibrary::FilePick>*>(userdata);
    {
        VideoLibrary::FilePick& pick = **holder;
        std::lock_guard lock(pick.mutex);
        pick.done = true;
        if (!files) pick.error = SDL_GetError();
        else if (files[0]) pick.file = files[0];
    }
    delete holder;
}

video::SongInfo InfoOf(const VideoLibrary::Song& s) { return {s.shortname, s.title, s.artist, s.length_ms}; }

}

VideoLibrary::VideoLibrary() = default;
VideoLibrary::~VideoLibrary() { StopSyncAll(); }

void VideoLibrary::Refresh(const std::vector<fs::path>& folders) {
    TakeFilePick();
    const auto now = std::chrono::steady_clock::now();
    if (now - songs_read_ > kSongsEvery) ReadSongs();
    // a job just ended: its song's video is looked for now
    const video::VideoJobsProgress p = video::VideoJobsNow();
    if (p.done != jobs_done_) {
        jobs_done_ = p.done;
        videos_read_ = {};
    }
    // a check's flag shows now
    if (p.checks_done != checks_done_) {
        checks_done_ = p.checks_done;
        videos_read_ = {};
    }
    // a batch sync's video done: its state shows now
    if (sync_all_) {
        const size_t done = SyncAllNow().done;
        if (done != sync_all_seen_) {
            sync_all_seen_ = done;
            videos_read_ = {};
        }
    }
    if (folders != folders_ || now - videos_read_ > kVideosEvery) {
        folders_ = folders;
        ReadVideos();
    }
}

void VideoLibrary::ReadSongs() {
    songs_read_ = std::chrono::steady_clock::now();
    // the packages' songs as last read: those of the last run before the game boots
    std::vector<Song> songs;
    std::set<std::string> seen;
    for (const content::PackageSongs& package : content::PackageSongsNow(std::chrono::milliseconds(0))) {
        for (const content::DtaSong& s : package.songs) {
            // the first of a shortname is the one a video's named for
            if (s.shortname.empty() || !seen.insert(Lower(s.shortname)).second) continue;
            songs.push_back({.shortname = s.shortname,
                             .title = s.title.empty() ? s.shortname : s.title,
                             .artist = s.artist,
                             .length_ms = s.song_length});
        }
    }
    // the game's own songs in none of the packages (the disc's, exports), as
    // it last listed them
    for (const content::ListedSong& s : content::LastGameSongs()) {
        if (!seen.insert(Lower(s.shortname)).second) continue;
        songs.push_back({.shortname = s.shortname,
                         .title = s.title.empty() ? s.shortname : s.title,
                         .artist = s.artist,
                         .length_ms = s.length_ms,
                         .origin = std::string(content::OriginName(s.origin)),
                         .in_package = false});
    }
    std::sort(songs.begin(), songs.end(), [](const Song& a, const Song& b) { return Lower(a.title) < Lower(b.title); });
    for (Song& s : songs) s.suggested = video::SuggestedVideoFor(s.shortname, s.artist);
    songs_ = std::move(songs);
    videos_read_ = {};  // matched to the videos again
}

void VideoLibrary::ReadVideos() {
    videos_read_ = std::chrono::steady_clock::now();
    videos_.clear();
    std::set<std::string> stems;
    for (const fs::path& folder : folders_) {
        std::error_code ec;
        for (const auto& item : fs::directory_iterator(folder, ec)) {
            if (!item.is_regular_file(ec) || !IsVideo(item.path())) continue;
            Video v;
            v.path = item.path();
            v.stem = rex::string::PathToUTF8(item.path().stem());
            // as FindVideo looks: the first folder's first
            if (!stems.insert(Lower(v.stem)).second) continue;
            const std::string ini = ReadText(video::IniFor(v.path));
            v.offset = video::FindStartTime(ini);
            // the file clock's time as the system's, through both clocks' now
            const auto written = fs::last_write_time(v.path, ec);
            v.written = std::chrono::duration_cast<std::chrono::seconds>(
                            (std::chrono::system_clock::now() +
                             std::chrono::duration_cast<std::chrono::system_clock::duration>(
                                 written - fs::file_time_type::clock::now()))
                                .time_since_epoch())
                            .count();
            v.segments = video::ParseSegments(video::FindIniValue(ini, "video_segments").value_or(""));
            v.pinned = video::FindIniValue(ini, "video_pinned").value_or("") == "1";
            v.source = video::FindIniValue(ini, "video_source").value_or("");
            v.official = video::ParseOfficialFlag(ini);
            v.result = video::LoadResult(video::ResultPath(v.path));
            v.wrong_sound = video::SoundFlagged(v.result, ini);
            videos_.push_back(std::move(v));
        }
    }
    std::map<std::string, int> by_stem;
    for (size_t i = 0; i < videos_.size(); i++) by_stem[Lower(videos_[i].stem)] = int(i);
    std::set<int> matched;
    for (Song& s : songs_) {
        const auto it = by_stem.find(Lower(s.shortname));
        s.video = it == by_stem.end() ? -1 : it->second;
        if (s.video >= 0) matched.insert(s.video);
    }
    unmatched_.clear();
    for (int i = 0; i < int(videos_.size()); i++) {
        if (!matched.count(i)) unmatched_.push_back(i);
    }
}

int VideoLibrary::WithVideos() const {
    return int(std::count_if(songs_.begin(), songs_.end(), [](const Song& s) { return s.video >= 0; }));
}

VideoLibrary::State VideoLibrary::StateOf(const Song& s) const {
    const video::VideoJobsProgress p = video::VideoJobsNow();
    if (p.running && p.song == s.shortname) return State::kFinding;
    if (video::SongVideoQueued(s.shortname)) return State::kWaiting;
    if (s.video >= 0) {
        const Video& v = videos_[size_t(s.video)];
        if (v.result && v.result->confident && v.offset && std::abs(*v.offset - v.result->offset) < 0.0015) {
            return State::kSynced;
        }
        if (v.result && !v.result->confident && !v.offset) return State::kNotSure;
        if (v.offset) return State::kSetByHand;
        return State::kNotSynced;
    }
    if (const auto end = video::SongVideoEndOf(s.shortname)) {
        if (*end == FetchEnd::kReview) return State::kToReview;
        if (*end == FetchEnd::kFailed) return State::kFailed;
        if (*end == FetchEnd::kNoOfficial) return State::kNoOfficial;
        if (*end == FetchEnd::kNoVideo) return State::kNoneFound;
    }
    return State::kNoVideo;
}

std::optional<float> VideoLibrary::FindingShare(const Song& s) const {
    const video::VideoJobsProgress p = video::VideoJobsNow();
    if (!p.running || p.song != s.shortname) return std::nullopt;
    return float(p.share);
}

void VideoLibrary::SetOffset(Video& v, int ms) {
    video::WriteStartTime(v.path, ms / 1000.0);
    ApplyIfPlaying(v.path);
    v.offset = ms / 1000.0;
    v.wrong_sound = false;
}

void VideoLibrary::UseGuess(Video& v) {
    if (!v.result) return;
    // one offset throughout
    video::WriteIniValues(v.path, {{"video_start_time", std::to_string(std::lround(v.result->offset * 1000.0))},
                                   {"video_segments", std::nullopt},
                                   {"video_rate", video::FormatRate(v.result->rate)}});
    v.segments.clear();
    ApplyIfPlaying(v.path);
    v.offset = v.result->offset;
    v.wrong_sound = false;
}

void VideoLibrary::MergeParts(Video& v) {
    v.segments.clear();
    video::WriteIniValues(v.path, {{"video_segments", std::nullopt}});
    ApplyIfPlaying(v.path);
}

void VideoLibrary::Sync(const Video& v) {
    if (Syncing() || SyncAllNow().running) return;
    sync_ = std::make_shared<SyncJob>();
    sync_->video = v.path;
    sync_taken_ = false;
    std::thread([job = sync_] {
        std::string error;
        const std::optional<video::Match> m = video::AlignVideo(job->video, {}, true, error, video::FetchSoundAgain);
        std::lock_guard lock(job->mutex);
        if (m) job->result = m->result;
        job->error = error;
        job->done = true;
    }).detach();
}

bool VideoLibrary::Syncing() const {
    if (!sync_) return false;
    std::lock_guard lock(sync_->mutex);
    return !sync_->done;
}

bool VideoLibrary::SyncingThis(const Video& v) const {
    if (Syncing() && sync_->video == v.path) return true;
    const SyncAllProgress p = SyncAllNow();
    return p.running && p.current == v.path;
}

std::vector<const VideoLibrary::Video*> VideoLibrary::UnsyncedVideos() const {
    std::vector<const Video*> out;
    for (const Song& s : songs_) {
        if (s.video >= 0 && StateOf(s) == State::kNotSynced) out.push_back(&videos_[size_t(s.video)]);
    }
    return out;
}

void VideoLibrary::SyncAll() {
    if (Syncing() || SyncAllNow().running) return;
    auto job = std::make_shared<SyncAllJob>();
    for (const Video* v : UnsyncedVideos()) job->videos.push_back(v->path);
    if (job->videos.empty()) return;
    job->progress.running = true;
    job->progress.total = job->videos.size();
    sync_all_ = job;
    sync_all_taken_ = false;
    sync_all_seen_ = 0;
    std::thread([job] {
        for (const fs::path& video : job->videos) {
            {
                std::lock_guard lock(job->mutex);
                if (job->stop) break;
                job->progress.current = video;
            }
            // its song's drive gone: none after it on that drive could be synced either
            if (const auto missing = video::MissingSongDrive(rex::string::PathToUTF8(video.stem()))) {
                std::lock_guard lock(job->mutex);
                job->progress.stopped_why = "the songs' drive isn't there (" + *missing + "): is the SD card in?";
                break;
            }
            std::string error;
            // its song's sound from its package, its offset saved when it's sure
            const std::optional<video::Match> m = video::AlignVideo(video, {}, true, error, video::FetchSoundAgain);
            std::lock_guard lock(job->mutex);
            job->progress.done++;
            if (!m) {
                job->progress.failed++;
                job->progress.last_error = rex::string::PathToUTF8(video.stem()) + ": " + error;
            } else if (m->result.confident) {
                job->progress.synced++;
            } else {
                job->progress.not_sure++;
            }
        }
        std::lock_guard lock(job->mutex);
        job->progress.running = false;
        job->progress.current.clear();
    }).detach();
}

void VideoLibrary::StopSyncAll() {
    if (!sync_all_) return;
    std::lock_guard lock(sync_all_->mutex);
    sync_all_->stop = true;
}

VideoLibrary::SyncAllProgress VideoLibrary::SyncAllNow() const {
    if (!sync_all_) return {};
    std::lock_guard lock(sync_all_->mutex);
    return sync_all_->progress;
}

std::optional<std::string> VideoLibrary::TakeSyncAllMessage() {
    if (!sync_all_ || sync_all_taken_) return std::nullopt;
    const SyncAllProgress p = SyncAllNow();
    if (p.running) return std::nullopt;
    sync_all_taken_ = true;
    videos_read_ = {};
    if (!p.stopped_why.empty()) return std::format("Stopped after {} of {}: {}", p.done, p.total, p.stopped_why);
    std::string out = std::format("Synced {} of {}", p.synced, p.total);
    if (p.not_sure) out += std::format(", {} not sure", p.not_sure);
    if (p.failed) out += std::format(", {} failed", p.failed);
    if (p.done < p.total) out += " (stopped)";
    return out;
}

std::optional<std::string> VideoLibrary::TakeSyncMessage() {
    if (!sync_ || sync_taken_) return std::nullopt;
    std::lock_guard lock(sync_->mutex);
    if (!sync_->done) return std::nullopt;
    sync_taken_ = true;
    videos_read_ = {};
    if (!sync_->result) return sync_->error.empty() ? std::string("Couldn't sync it") : sync_->error;
    if (sync_->result->confident) {
        ApplyIfPlaying(sync_->video);
        return sync_->result->parts > 1
                   ? std::format("Synced: {} parts, the first at {:+.0f} ms", sync_->result->parts,
                                 sync_->result->offset * 1000)
                   : std::format("Synced at {:+.0f} ms", sync_->result->offset * 1000);
    }
    return std::format("Not sure: the best guess was {:+.0f} ms, not saved", sync_->result->offset * 1000);
}

void VideoLibrary::Delete(const Video& v, const std::string& song, bool no_video) {
    std::error_code ec;
    for (const fs::path& p : {v.path, video::IniFor(v.path), video::SongEnvelopePath(v.path),
                              video::VideoEnvelopePath(v.path), video::ResultPath(v.path),
                              video::ThumbnailPath(v.path), video::SizePath(v.path)}) {
        fs::remove(p, ec);
    }
    video::RemoveKeptSound(v.path);
    if (!song.empty()) {
        if (no_video) {
            video::MarkSongNoVideo(song, "Deleted by hand: no video for this song");
        } else {
            video::ForgetSongVideoStatus(song);
        }
    }
    videos_read_ = {};
}

void VideoLibrary::Find(const Song& song, video::VideoJob job) {
    if (folders_.empty()) return;
    job.song = InfoOf(song);
    job.folder = folders_.front();
    // another than the one it has, not that one again
    if (job.kind == video::VideoJob::Kind::kFind && song.video >= 0)
        job.has_source = videos_[size_t(song.video)].source;
    video::QueueVideoJobs({std::move(job)});
}

std::vector<const VideoLibrary::Song*> VideoLibrary::BatchSongs() const {
    std::vector<const Song*> out;
    for (const Song& s : songs_) {
        if (s.video >= 0 || video::SongVideoQueued(s.shortname)) continue;
        const auto status = video::SongVideoStatusOf(s.shortname);
        if (status && video::LibraryRunSkips(*status)) continue;
        out.push_back(&s);
    }
    return out;
}

void VideoLibrary::FindBatch() {
    if (folders_.empty()) return;
    std::vector<video::VideoJob> jobs;
    for (const Song* s : BatchSongs()) {
        video::VideoJob job;
        job.song = InfoOf(*s);
        job.folder = folders_.front();
        jobs.push_back(std::move(job));
    }
    video::QueueVideoJobs(std::move(jobs));
}

void VideoLibrary::FindSharper(const std::vector<std::pair<const Song*, int>>& songs) {
    if (folders_.empty()) return;
    std::vector<video::VideoJob> jobs;
    for (const auto& [s, lines] : songs) {
        video::VideoJob job;
        job.song = InfoOf(*s);
        job.folder = folders_.front();
        job.sharper_than = lines;
        jobs.push_back(std::move(job));
    }
    video::QueueVideoJobs(std::move(jobs));
}

std::vector<VideoLibrary::Repick> VideoLibrary::PicksToChange() const {
    std::vector<Repick> out;
    for (const Song& s : songs_) {
        if (s.video < 0) continue;
        const Video& v = videos_[size_t(s.video)];
        if (v.pinned || v.source.empty()) continue;
        const auto status = video::SongVideoStatusOf(s.shortname);
        if (!status || status->candidates.empty()) continue;
        const auto now = video::PickNow(InfoOf(s), status->candidates);
        if (now && now->url != v.source) out.push_back({&s, *now});
    }
    return out;
}

void VideoLibrary::ChangePicks(const std::vector<Repick>& picks) {
    if (folders_.empty()) return;
    std::vector<video::VideoJob> jobs;
    for (const Repick& p : picks) {
        const auto status = video::SongVideoStatusOf(p.song->shortname);
        if (!status || p.song->video < 0) continue;
        const std::string source = videos_[size_t(p.song->video)].source;
        video::VideoJob job;
        job.song = InfoOf(*p.song);
        job.folder = folders_.front();
        job.replacing = true;
        // the video it has stays among them, not fetched again: should the
        // others fail, it's the pick, and isn't offered to change again
        job.has_source = source;
        job.results = video::ResultsWorthTrying(status->candidates);
        jobs.push_back(std::move(job));
    }
    video::QueueVideoJobs(std::move(jobs));
}

size_t VideoLibrary::CheckOfficial() {
    if (checks_queued_ || songs_.empty() || folders_.empty()) return 0;
    checks_queued_ = true;
    std::vector<video::VideoJob> jobs;
    for (const Song& s : songs_) {
        if (s.video < 0) continue;
        const Video& v = videos_[size_t(s.video)];
        if (v.pinned || v.source.empty() || v.official.checked) continue;
        video::VideoJob job;
        job.kind = video::VideoJob::Kind::kCheck;
        job.song = InfoOf(s);
        job.folder = v.path.parent_path();
        jobs.push_back(std::move(job));
    }
    return video::QueueVideoJobs(std::move(jobs));
}

void VideoLibrary::FindOfficial(const Song& song) {
    if (folders_.empty() || song.video < 0) return;
    video::VideoJob job;
    job.song = InfoOf(song);
    job.folder = folders_.front();
    job.replacing = true;
    job.fresh_lookup = true;
    // the video it has isn't fetched again, nor taken
    job.has_source = videos_[size_t(song.video)].source;
    video::QueueVideoJobs({std::move(job)});
}

void VideoLibrary::KeepVideo(const Video& v) {
    video::WriteIniValues(v.path, {{"video_pinned", "1"},
                                   {std::string(video::kNotOfficialKey), std::nullopt},
                                   {std::string(video::kNotOfficialWhyKey), std::nullopt},
                                   {std::string(video::kNotOfficialByKey), std::nullopt}});
    videos_read_ = {};
}

std::vector<std::string_view> VideoLibrary::SuggestedCollections() const {
    std::vector<std::string_view> out;
    for (const Song& s : songs_) {
        if (s.suggested && std::find(out.begin(), out.end(), s.suggested->collection) == out.end()) {
            out.push_back(s.suggested->collection);
        }
    }
    return out;
}

std::vector<const VideoLibrary::Song*> VideoLibrary::SuggestedSongs(std::string_view collection) const {
    std::vector<const Song*> out;
    for (const Song& s : songs_) {
        if (!s.suggested || s.suggested->collection != collection) continue;
        if (s.video >= 0 || video::SongVideoQueued(s.shortname)) continue;
        out.push_back(&s);
    }
    return out;
}

void VideoLibrary::FetchSuggested(std::string_view collection) {
    if (folders_.empty()) return;
    std::vector<video::VideoJob> jobs;
    for (const Song* s : SuggestedSongs(collection)) {
        video::VideoJob job;
        job.kind = video::VideoJob::Kind::kLink;
        job.link = s->suggested->url;
        job.offset = s->suggested->offset;
        job.song = InfoOf(*s);
        job.folder = folders_.front();
        jobs.push_back(std::move(job));
    }
    video::QueueVideoJobs(std::move(jobs));
}

void VideoLibrary::PickFile(const Song& song) {
    if (pick_) return;
    pick_ = std::make_shared<FilePick>();
    pick_->song = song;
    static constexpr SDL_DialogFileFilter kVideoFiles[] = {{"Videos", "mp4;m4v;mov;mkv;webm;avi;wmv"}};
    auto* holder = new std::shared_ptr<FilePick>(pick_);
    SDL_ShowOpenFileDialog(OnFilePicked, holder, nullptr, kVideoFiles, 1, nullptr, false);
}

void VideoLibrary::TakeFilePick() {
    if (!pick_) return;
    std::optional<std::string> file;
    Song song;
    {
        std::lock_guard lock(pick_->mutex);
        if (!pick_->done) return;
        file = pick_->file;
        song = pick_->song;
    }
    pick_.reset();
    if (!file) return;
    video::VideoJob job;
    job.kind = video::VideoJob::Kind::kFile;
    job.file = rex::string::to_path(*file);
    Find(song, std::move(job));
}

}
