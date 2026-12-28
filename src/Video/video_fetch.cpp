#include "src/Video/video_fetch.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <format>
#include <set>
#include <system_error>
#include <thread>

#include "src/Video/still_check.h"
#include "src/Video/sync_cache.h"
#include "src/Video/video_decoder.h"
#include "src/Video/video_files.h"

namespace band3::video {

namespace {

namespace fs = std::filesystem;

bool Stopped(const FetchSetup& s) { return s.cancel && s.cancel->load(); }

void Stage(const FetchSetup& s, FetchStage stage, double share = 0.0) {
    if (s.progress) s.progress(stage, share);
}

// where downloads are made before they're the song's
fs::path WorkFolder(const FetchSetup& s) { return s.folder / ".downloads"; }

void Remove(const fs::path& p) {
    std::error_code ec;
    if (!p.empty()) fs::remove(p, ec);
}

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// What a download that failed or was stopped left at its stem
// (<stem>.mp4.part, .ytdl, fragments): the next starts afresh
// (--force-overwrites), so they'd only fill the disk
void RemoveLeftovers(const fs::path& stem) {
    fs::path::string_type start = stem.filename().native();
    start += fs::path::value_type('.');
    std::error_code ec;
    std::vector<fs::path> left;
    fs::directory_iterator it(stem.parent_path(), ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec))
        if (it->path().filename().native().starts_with(start)) left.push_back(it->path());
    for (const fs::path& p : left) {
        // Windows can keep a file a moment past the end of the program that had it
        for (int tries = 0; tries < 10; tries++) {
            fs::remove(p, ec);
            if (!ec) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

// What was left by a band3 that ended while fetching, old enough (a day) that
// no other thread or band3 can be at it still
void RemoveOldLeftovers(const FetchSetup& s) {
    std::error_code ec;
    std::vector<fs::path> old;
    const auto before = fs::file_time_type::clock::now() - std::chrono::hours(24);
    fs::directory_iterator it(WorkFolder(s), ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code read;
        if (it->is_regular_file(read) && it->last_write_time(read) < before && !read) old.push_back(it->path());
    }
    for (const fs::path& p : old) Remove(p);
}

std::optional<fs::path> Download(const FetchSetup& s, FetchStage stage, const fs::path& stem,
                                 const std::vector<std::string>& args, std::string& error) {
    Stage(s, stage);
    std::optional<fs::path> file = s.ytdlp->Download(
        args,
        [&](const Progress& p) {
            if (p.total > 0) Stage(s, stage, std::clamp(double(p.done) / double(p.total), 0.0, 1.0));
        },
        error, s.cancel);
    if (!file) RemoveLeftovers(stem);
    return file;
}

// a video's sound, fetched, and its rhythm envelope
struct Sound {
    fs::path file;
    std::vector<float> envelope;
};

std::optional<Sound> FetchSound(const FetchSetup& s, const SongInfo& song, std::string_view url,
                                std::string_view tag, std::string& error) {
    std::error_code ec;
    fs::create_directories(WorkFolder(s), ec);
    const fs::path stem = WorkFolder(s) / (song.shortname + "." + std::string(tag) + ".sound");
    std::optional<fs::path> file = Download(s, FetchStage::kFetchingSound, stem, AudioArgs(url, stem), error);
    if (!file) return std::nullopt;
    Sound sound{*file, SoundtrackEnvelope(*file, kVideoSoundtrackSeconds, error)};
    if (sound.envelope.empty()) {
        Remove(sound.file);
        if (error.empty()) error = "its sound couldn't be read";
        return std::nullopt;
    }
    return sound;
}

std::optional<fs::path> FetchPicture(const FetchSetup& s, const SongInfo& song,
                                     std::string_view url, std::string& error) {
    const fs::path stem = WorkFolder(s) / (song.shortname + ".picture");
    std::optional<fs::path> picture =
        Download(s, FetchStage::kFetchingVideo, stem, VideoArgs(url, stem, s.format), error);
    // the picture alone refused (YouTube's 403, now and then): the whole
    // file, picture and sound, is often there
    if (!picture && !Stopped(s)) {
        std::string again;
        picture = Download(s, FetchStage::kFetchingVideo, stem, VideoArgs(url, stem, s.format, true), again);
        if (!picture) error += "; as one file: " + again;
    }
    return picture;
}


// The fetched picture as the song's video, in the videos folder with its
// .ini and sync caches; any other video of the song (another extension)
// goes, so it's this one that's found.
bool Install(const FetchSetup& s, const SongInfo& song, const fs::path& picture, Sound& sound,
             const std::vector<float>* song_env, const std::optional<Match>& match,
             const std::string& source, bool pinned, fs::path& out, std::string& error) {
    Stage(s, FetchStage::kSaving);
    const std::string ext = Lower(picture.extension().string());
    if (std::none_of(std::begin(kVideoExtensions), std::end(kVideoExtensions),
                     [&](std::string_view v) { return v == ext; })) {
        error = "it came as a " + ext + " file, which band3 doesn't play";
        return false;
    }
    std::error_code ec;
    fs::create_directories(s.folder, ec);
    const fs::path video = s.folder / (song.shortname + ext);
    fs::rename(picture, video, ec);
    if (ec) {
        error = "it couldn't be put in the videos folder (" + ec.message() +
                "): is the song's video playing?";
        return false;
    }
    for (std::string_view other : kVideoExtensions) {
        const fs::path p = s.folder / (song.shortname + std::string(other));
        if (p != video) Remove(p);
    }
    if (!sound.envelope.empty()) SaveEnvelope(VideoEnvelopePath(video), sound.envelope, FileStamp(video));
    else Remove(VideoEnvelopePath(video));
    if (song_env) SaveEnvelope(SongEnvelopePath(video), *song_env, 0);
    if (match) SaveMatchResult(video, *match);
    else Remove(ResultPath(video));
    // the last video's, if it was kept
    RemoveKeptSound(video);
    if (!sound.file.empty()) {
        if (s.keep_audio) {
            fs::create_directories(SyncFolder(video), ec);
            fs::rename(sound.file, SyncFolder(video) / (song.shortname + ".sound" + sound.file.extension().string()),
                       ec);
        }
        Remove(sound.file);
    }
    const auto value = [](bool set, std::string v) {
        return set ? std::optional<std::string>(std::move(v)) : std::nullopt;
    };
    // its offset (a sure map's parts; else one offset), or none to sync as
    // the song first plays
    const bool offset = match && match->result.found;
    // an old video's flag goes with it (CheckDownloadedVideo); one a search
    // takes now is the song's official music video, so needn't be checked
    if (!WriteIniValues(video, {{"video_source", value(!source.empty(), source)},
                                {"video_pinned", value(pinned, "1")},
                                {std::string(kOfficialCheckedKey), value(!pinned && !source.empty(), "1")},
                                {std::string(kNotOfficialKey), std::nullopt},
                                {std::string(kNotOfficialWhyKey), std::nullopt},
                                {std::string(kNotOfficialByKey), std::nullopt}}) ||
        (offset ? !WriteMatch(video, *match)
                : !WriteIniValues(video, {{"video_start_time", std::nullopt},
                                          {"video_segments", std::nullopt},
                                          {"video_rate", std::nullopt}}))) {
        error = "its .ini couldn't be written";
        return false;
    }
    out = video;
    return true;
}

void Tidy(const FetchSetup& s) {
    std::error_code ec;
    fs::remove(WorkFolder(s), ec);  // only if it's empty
}

std::string Guess(const SyncResult& r) { return std::format("best guess {:+.3f} s", r.offset); }

// "at +1.234 s", or "in 3 parts, the first at +1.234 s"
std::string SyncedAt(const SyncResult& r) {
    return r.parts > 1 ? std::format("in {} parts, the first at {:+.3f} s", r.parts, r.offset)
                       : std::format("at {:+.3f} s", r.offset);
}

// a link or a file of the player's: taken whatever its sound says
FetchResult TakeChosen(const SongInfo& song, const FetchSetup& s, const fs::path& picture,
                       Sound sound, const std::string& source) {
    FetchResult r;
    r.source = source;
    // muted for most of it: no sound to sync by, rather than a guess from what's left
    const bool muted = !sound.envelope.empty() && MostlySilent(sound.envelope);
    if (muted) sound.envelope.clear();
    std::vector<float> song_env;
    std::string why;
    const bool have_song = s.song_envelope && s.song_envelope(song, song_env, why);
    std::optional<Match> match;
    if (have_song && !sound.envelope.empty()) {
        Stage(s, FetchStage::kMatching);
        match = MatchSong(song_env, sound.envelope, s.min_overlap);
    }
    const std::optional<double> offset =
        match && match->result.found ? std::optional<double>(match->result.offset) : std::nullopt;
    std::string error;
    if (!Install(s, song, picture, sound, have_song ? &song_env : nullptr, match, source, true, r.video,
                 error)) {
        Remove(picture);
        Remove(sound.file);
        r.end = FetchEnd::kFailed;
        r.message = error;
        return r;
    }
    r.offset = offset;
    if (sound.envelope.empty()) {
        r.end = FetchEnd::kGuessed;
        r.message = muted ? "saved; its sound is silent for most of it (muted?), so set its offset by hand"
                          : "saved; it has no sound to sync by, so set its offset by hand";
    } else if (!have_song) {
        r.end = FetchEnd::kUnsynced;
        r.message = "saved; it syncs the first time its song plays (" + why + ")";
    } else if (match->result.confident) {
        r.end = FetchEnd::kDone;
        r.message = "saved, synced " + SyncedAt(match->result);
    } else {
        r.end = FetchEnd::kGuessed;
        r.message = match->result.found ? "saved, synced by guess (" + Guess(match->result) + "): check it"
                                        : "saved; its sound doesn't match the song's, so set its offset by hand";
    }
    return r;
}

}

std::string_view FetchEndText(FetchEnd end) {
    switch (end) {
        case FetchEnd::kDone: return "Synced";
        case FetchEnd::kGuessed: return "Synced by guess";
        case FetchEnd::kUnsynced: return "Syncs when played";
        case FetchEnd::kReview: return "To review";
        case FetchEnd::kNoVideo: return "No music video found";
        case FetchEnd::kFailed: return "Failed";
        case FetchEnd::kStopped: return "Stopped";
        case FetchEnd::kNoOfficial: return "No official video";
    }
    return "";
}

std::vector<YtCandidate> ResultsWorthTrying(const std::vector<TriedCandidate>& tried) {
    std::vector<YtCandidate> out;
    for (const TriedCandidate& t : tried) {
        // an art track's told by its description, which isn't kept
        if (t.candidate.rejected) continue;
        const std::string& p = t.problem;
        if (p.find("still") != std::string::npos || p.find("art track") != std::string::npos ||
            p.find("match") != std::string::npos || p.find("403") != std::string::npos ||
            p.find("sign in") != std::string::npos || p.find("unavailable") != std::string::npos)
            continue;
        out.push_back(t.candidate.video);
    }
    return out;
}

std::optional<YtCandidate> PickNow(const SongInfo& song, const std::vector<TriedCandidate>& tried) {
    std::set<std::string> official;
    for (const TriedCandidate& t : tried)
        if (t.official) official.insert(t.candidate.video.url);
    // the first as ranked of the best kind there is
    std::optional<YtCandidate> best;
    Hit best_hit = Hit::kNone;
    for (const ScoredCandidate& c : Rank(song, ResultsWorthTrying(tried))) {
        const Hit hit = HitOf(song, c, official.count(c.video.url) > 0);
        if (hit >= best_hit) continue;
        best_hit = hit;
        best = c.video;
    }
    return best;
}

namespace {

// a YouTube page's video ID: watch?v=<id> or youtu.be/<id>; "" for another's
std::string YouTubeId(std::string_view url) {
    std::string_view rest;
    if (const size_t v = url.find("v="); v != std::string_view::npos &&
                                          (v > 0 && (url[v - 1] == '?' || url[v - 1] == '&'))) {
        rest = url.substr(v + 2);
    } else if (const size_t b = url.find("youtu.be/"); b != std::string_view::npos) {
        rest = url.substr(b + 9);
    }
    return std::string(rest.substr(0, rest.find_first_of("&?#/")));
}

}

OfficialVerdict CheckDownloadedVideo(
    const SongInfo& song, const VideoFile& video, const std::vector<TriedCandidate>& saved,
    const std::function<YtMusicLookup(const SongInfo&)>& lookup,
    const std::function<std::optional<YtCandidate>(std::string_view url, std::string& error)>& info) {
    OfficialVerdict v;
    if (video.pinned || video.source.empty() || video.official.checked) return v;
    const YtMusicLookup answer = lookup ? lookup(song) : YtMusicLookup{false, "not set up to be asked", {}};
    if (!answer.ran) {
        v.check = OfficialCheck::kUnchecked;
        v.why = "YouTube Music couldn't be asked: " + answer.error;
        return v;
    }
    // the video as its search described it, if it's among the song's
    // candidates; else as yt-dlp does
    const std::string id = YouTubeId(video.source);
    std::optional<YtCandidate> described;
    bool from_page = false;
    for (const TriedCandidate& t : saved) {
        const YtCandidate& c = t.candidate.video;
        if (c.url == video.source || (!id.empty() && c.id == id)) {
            described = c;
            break;
        }
    }
    std::string error;
    const auto ask_page = [&] {
        from_page = true;
        std::optional<YtCandidate> page = info ? info(video.source, error) : std::nullopt;
        if (page && page->id.empty()) page->id = id;
        return page;
    };
    if (!described) described = ask_page();
    const YtMusicVideo* typed = nullptr;
    for (const YtMusicVideo& m : answer.videos)
        if (!m.id.empty() && m.id == (described && !described->id.empty() ? described->id : id)) typed = &m;
    const auto official = [&](const YtCandidate& c) {
        return HitOf(song, Score(song, c), typed && IsOfficialUpload(song, *typed, c.title)) != Hit::kNone;
    };
    if (!described) {
        // YouTube Music's word alone can clear it, never flag it
        if (typed && IsOfficialUpload(song, *typed)) {
            v.check = OfficialCheck::kOfficial;
            return v;
        }
        v.check = OfficialCheck::kUnchecked;
        v.why = "its page couldn't be read: " + error;
        return v;
    }
    if (official(*described)) {
        v.check = OfficialCheck::kOfficial;
        return v;
    }
    // kept from a search before "verified" was, it reads as not verified: a
    // flag is confirmed by its page first
    if (!from_page && !described->verified) {
        const std::optional<YtCandidate> page = ask_page();
        if (!page) {
            v.check = OfficialCheck::kUnchecked;
            v.why = "its page couldn't be read: " + error;
            return v;
        }
        described = page;
        if (official(*described)) {
            v.check = OfficialCheck::kOfficial;
            return v;
        }
    }
    v.check = OfficialCheck::kNotOfficial;
    v.why = NotOfficialReason(song, Score(song, *described), answer).value_or("not an official upload");
    v.by = described->channel;
    return v;
}

std::vector<IniValue> OfficialFlagValues(const OfficialVerdict& verdict) {
    const bool flagged = verdict.check == OfficialCheck::kNotOfficial;
    if (!flagged && verdict.check != OfficialCheck::kOfficial) return {};
    const auto value = [flagged](std::string v) {
        return flagged && !v.empty() ? std::optional<std::string>(std::move(v)) : std::nullopt;
    };
    return {{std::string(kOfficialCheckedKey), "1"},
            {std::string(kNotOfficialKey), value("1")},
            {std::string(kNotOfficialWhyKey), value(verdict.why)},
            {std::string(kNotOfficialByKey), value(verdict.by)}};
}

FetchResult FindSongVideo(const SongInfo& song, const FetchSetup& s) {
    RemoveOldLeftovers(s);
    FetchResult r;
    std::vector<float> song_env;
    std::string why;
    const bool have_song = s.song_envelope && s.song_envelope(song, song_env, why);
    // another video takes the place of the song's only once it's synced too
    const bool replacing = s.replacing || s.sharper_than > 0;
    if (replacing && !have_song) {
        r.end = FetchEnd::kFailed;
        r.message = "another video can't be checked against the song: " + why;
        return r;
    }

    Stage(s, FetchStage::kSearching);
    std::string error;
    std::vector<YtCandidate> found =
        s.results.empty() ? s.ytdlp->Search(SearchQuery(song), 8, error, s.cancel) : s.results;
    std::vector<ScoredCandidate> ranked = Rank(song, found);
    if (s.results.empty() && !Stopped(s) && (ranked.empty() || ranked[0].score < kPlausibleScore)) {
        // the official video may not say so
        std::string more_error;
        std::set<std::string> ids;
        for (const YtCandidate& c : found) ids.insert(c.id);
        for (YtCandidate& c : s.ytdlp->Search(PlainQuery(song), 8, more_error, s.cancel))
            if (ids.insert(c.id).second) found.push_back(std::move(c));
        ranked = Rank(song, found);
        if (error.empty()) error = more_error;
    }
    if (Stopped(s)) {
        r.end = FetchEnd::kStopped;
        return r;
    }
    if (found.empty() && !error.empty()) {
        r.end = FetchEnd::kFailed;
        r.message = "the search failed: " + error;
        return r;
    }
    // YouTube Music's word on which are official; its official uploads the
    // search didn't find are tried too
    YtMusicLookup lookup;
    if (s.official_answer) lookup = *s.official_answer;
    else if (s.official_lookup) lookup = s.official_lookup(song);
    else lookup.error = "not set up to be asked";
    if (Stopped(s)) {
        r.end = FetchEnd::kStopped;
        return r;
    }
    r.lookup_failed = !lookup.ran;
    if (lookup.ran) {
        std::set<std::string> ids;
        for (const YtCandidate& c : found) ids.insert(c.id);
        bool added = false;
        for (const YtMusicVideo& v : lookup.videos) {
            if (v.id.empty() || ids.count(v.id) || !IsOfficialUpload(song, v)) continue;
            YtCandidate c;
            c.id = v.id;
            c.url = "https://www.youtube.com/watch?v=" + v.id;
            c.title = v.title;
            c.channel = v.artists.empty() ? std::string() : v.artists.front();
            ids.insert(v.id);
            found.push_back(std::move(c));
            added = true;
        }
        if (added) ranked = Rank(song, found);
    }
    // as likely as each other: the sharpest picture first
    if (const std::vector<size_t> ties = NearTies(ranked); !ties.empty() && !Stopped(s)) {
        for (const size_t i : ties) {
            std::string info_error;
            if (const auto info = s.ytdlp->Info(ranked[i].video.url, info_error, s.cancel))
                ranked[i].video.max_height = info->max_height;
            if (Stopped(s)) break;
        }
        PreferSharper(ranked, ties, s.format.max_height);
    }
    // each said official or not, and why; in HitOf's order, each kind as ranked
    std::vector<std::pair<Hit, TriedCandidate>> kinds;
    for (ScoredCandidate& c : ranked) {
        TriedCandidate t;
        t.candidate = std::move(c);
        if (lookup.ran) {
            for (const YtMusicVideo& v : lookup.videos)
                if (v.id == t.candidate.video.id && IsOfficialUpload(song, v, t.candidate.video.title))
                    t.official = true;
        }
        const std::optional<std::string> why = NotOfficialReason(song, t.candidate, lookup);
        if (why) t.not_official = *why;
        const Hit hit = HitOf(song, t.candidate, t.official);
        kinds.emplace_back(hit, std::move(t));
    }
    std::stable_sort(kinds.begin(), kinds.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [hit, t] : kinds) r.candidates.push_back(std::move(t));
    if (std::none_of(r.candidates.begin(), r.candidates.end(), [](const TriedCandidate& t) {
            return t.official || t.candidate.score >= kPlausibleScore;
        })) {
        r.end = FetchEnd::kNoVideo;
        r.message = "no result looks like its music video";
        return r;
    }

    // the video it has, however its link was written (a pasted youtu.be one)
    const std::string has_id = YouTubeId(s.has_source);
    int tries = 0;
    // why one that would be taken couldn't be had, and whether that's the
    // machine's trouble (ytdlp.h's TroubleOf), which every other would meet too
    std::string broke;
    bool trouble = false;
    const auto failed = [&](TriedCandidate& t, const std::string& why_not) {
        t.problem = why_not;
        trouble = TroubleOf(why_not) != Trouble::kNone;
        if (trouble || broke.empty()) broke = why_not;
    };
    for (TriedCandidate& t : r.candidates) {
        const ScoredCandidate& c = t.candidate;
        if (!s.has_source.empty() &&
            (c.video.url == s.has_source || (!has_id.empty() && c.video.id == has_id))) {
            t.problem = "the video it has";
            continue;
        }
        // only the song's official music video is taken without asking
        if (!t.not_official.empty()) {
            t.problem = t.not_official;
            continue;
        }
        if (trouble) break;
        // the artist's own upload with no word of its being official: its sound has to say so
        if (!have_song && s.auto_accept && HitOf(song, c, t.official) == Hit::kOwnUpload) {
            t.problem = "its sound can't be checked against the song's";
            continue;
        }
        if (tries >= kMaxTries) continue;
        if (s.sharper_than > 0) {
            YtCandidate& v = t.candidate.video;
            if (v.max_height <= 0) {
                std::string info_error;
                if (const auto info = s.ytdlp->Info(v.url, info_error, s.cancel)) v.max_height = info->max_height;
                if (Stopped(s)) break;
                if (TroubleOf(info_error) != Trouble::kNone) {
                    failed(t, info_error);
                    break;
                }
            }
            if (std::min(v.max_height, s.format.max_height) <= s.sharper_than) {
                t.problem = v.max_height > 0 ? std::format("no sharper than the video it has ({}p)", v.max_height)
                                             : "how sharp it is couldn't be read";
                continue;
            }
        }
        tries++;
        error.clear();
        std::optional<Match> matched;
        std::optional<Sound> sound = FetchSound(s, song, c.video.url, c.video.id, error);
        if (Stopped(s)) {
            if (sound) Remove(sound->file);
            break;
        }
        if (!sound) {
            failed(t, error);
            continue;
        }
        if (have_song) {
            Stage(s, FetchStage::kMatching);
            matched = MatchSong(song_env, sound->envelope, s.min_overlap);
            t.match = matched->result;
            if (!t.match->found || !t.match->confident) {
                t.problem = t.match->found ? "its sound doesn't surely match the song's (" + Guess(*t.match) + ")"
                                           : "its sound doesn't match the song's";
                Remove(sound->file);
                continue;
            }
        }
        if (!s.auto_accept) {
            t.problem = "for you to choose";
            Remove(sound->file);
            continue;
        }
        std::optional<fs::path> picture = FetchPicture(s, song, c.video.url, error);
        if (Stopped(s)) {
            if (picture) Remove(*picture);
            Remove(sound->file);
            break;
        }
        if (!picture) {
            failed(t, error);
            Remove(sound->file);
            continue;
        }
        Stage(s, FetchStage::kChecking);
        const std::optional<bool> still = IsStillVideo(*picture, c.video.duration, error);
        if (!still || *still) {
            t.problem = still ? "its picture doesn't move (a still picture)"
                              : "its picture couldn't be read: " + error;
            Remove(*picture);
            Remove(sound->file);
            continue;
        }
        const std::optional<double> offset =
            have_song ? std::optional<double>(t.match->offset) : std::nullopt;
        if (!Install(s, song, *picture, *sound, have_song ? &song_env : nullptr, matched, c.video.url,
                     false, r.video, error)) {
            failed(t, error);
            Remove(*picture);
            Remove(sound->file);
            continue;
        }
        r.offset = offset;
        r.source = c.video.url;
        r.end = have_song ? FetchEnd::kDone : FetchEnd::kUnsynced;
        r.message = have_song ? "\"" + c.video.title + "\", synced " + SyncedAt(*t.match)
                              : "\"" + c.video.title + "\"; it syncs the first time its song plays (" +
                                    why + ")";
        Tidy(s);
        return r;
    }
    Tidy(s);
    if (Stopped(s)) {
        r.end = FetchEnd::kStopped;
        return r;
    }
    // the queue pauses on these, and tries the song again (video_jobs.cpp)
    if (trouble) {
        r.end = FetchEnd::kFailed;
        r.message = broke;
        return r;
    }
    if (s.sharper_than > 0) {
        r.end = FetchEnd::kNoVideo;
        r.message = std::format("no sharper copy than its {}p one matches the song", s.sharper_than);
        return r;
    }
    if (replacing) {
        r.end = FetchEnd::kNoVideo;
        r.message = "its video kept: no other result surely matches the song";
        return r;
    }
    if (!s.auto_accept) {
        r.end = FetchEnd::kReview;
        r.message = "choose one, or paste a link";
        return r;
    }
    // it has an official video, which another time may be had: not one to
    // leave out of the next library run
    if (!broke.empty()) {
        r.end = FetchEnd::kFailed;
        r.message = "its video couldn't be fetched: " + broke;
        return r;
    }
    // a search for another than the one it has
    if (!s.has_source.empty()) {
        r.end = FetchEnd::kNoVideo;
        r.message = lookup.ran ? "its video kept: no other official music video matches the song"
                               : "its video kept: whether any other is official couldn't be checked "
                                 "(YouTube Music: " + lookup.error + ")";
        return r;
    }
    r.end = FetchEnd::kNoOfficial;
    r.message = lookup.ran ? "no official music video matches the song: choose one, or paste a link"
                           : "whether any is the official music video couldn't be checked (YouTube Music: " +
                                 lookup.error + "): choose one, or search again";
    return r;
}

FetchResult FetchSongVideo(const SongInfo& song, std::string_view url, const FetchSetup& s) {
    RemoveOldLeftovers(s);
    FetchResult r;
    std::string error;
    if (s.known_offset) {
        // its offset measured already: the picture alone, synced as it says
        std::error_code ec;
        fs::create_directories(WorkFolder(s), ec);
        std::optional<fs::path> picture = FetchPicture(s, song, url, error);
        if (Stopped(s) || !picture) {
            if (picture) Remove(*picture);
            Tidy(s);
            r.end = Stopped(s) ? FetchEnd::kStopped : FetchEnd::kFailed;
            r.message = error;
            return r;
        }
        Match match;
        match.result.found = true;
        match.result.confident = true;
        match.result.offset = *s.known_offset;
        match.result.score = match.result.margin = match.result.onset_score = match.result.coverage = 1.0;
        Sound none;
        r.source = std::string(url);
        if (!Install(s, song, *picture, none, nullptr, match, r.source, true, r.video, error)) {
            Remove(*picture);
            Tidy(s);
            r.end = FetchEnd::kFailed;
            r.message = error;
            return r;
        }
        Tidy(s);
        r.end = FetchEnd::kDone;
        r.offset = *s.known_offset;
        r.message = std::format("saved, synced at its measured offset, {:+.3f} s", *s.known_offset);
        return r;
    }
    std::optional<Sound> sound = FetchSound(s, song, url, "chosen", error);
    std::optional<fs::path> picture;
    if (sound && !Stopped(s)) picture = FetchPicture(s, song, url, error);
    if (Stopped(s) || !sound || !picture) {
        if (sound) Remove(sound->file);
        if (picture) Remove(*picture);
        Tidy(s);
        r.end = Stopped(s) ? FetchEnd::kStopped : FetchEnd::kFailed;
        r.message = error;
        return r;
    }
    r = TakeChosen(song, s, *picture, std::move(*sound), std::string(url));
    Tidy(s);
    return r;
}

FetchResult UseVideoFile(const SongInfo& song, const fs::path& file, const FetchSetup& s) {
    FetchResult r;
    std::error_code ec;
    fs::create_directories(WorkFolder(s), ec);
    const fs::path copy = WorkFolder(s) / (song.shortname + ".file" + file.extension().string());
    fs::copy_file(file, copy, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        r.end = FetchEnd::kFailed;
        r.message = "it couldn't be copied: " + ec.message();
        // as much of it as was
        Remove(copy);
        Tidy(s);
        return r;
    }
    std::string error;
    // its own sound, if it has some
    Sound sound{{}, SoundtrackEnvelope(copy, kVideoSoundtrackSeconds, error)};
    r = TakeChosen(song, s, copy, std::move(sound), {});
    Tidy(s);
    return r;
}

std::vector<float> FetchSoundEnvelope(std::string_view shortname, std::string_view url,
                                      const FetchSetup& setup, std::string& error) {
    SongInfo song;
    song.shortname = shortname;
    std::optional<Sound> sound = FetchSound(setup, song, url, "again", error);
    if (sound) Remove(sound->file);
    Tidy(setup);
    return sound ? std::move(sound->envelope) : std::vector<float>();
}

std::vector<float> VideoSoundtrack(const fs::path& video, const RefetchSound& again,
                                   std::string& error) {
    const fs::path kept = VideoEnvelopePath(video);
    const uint64_t stamp = FileStamp(video);
    if (auto cached = LoadEnvelope(kept, stamp)) return std::move(*cached);
    std::vector<float> envelope = SoundtrackEnvelope(video, kVideoSoundtrackSeconds, error);
    const bool own = !envelope.empty();
    if (!own) {
        if (const auto sound = KeptSound(video)) {
            std::string why;
            envelope = SoundtrackEnvelope(*sound, kVideoSoundtrackSeconds, why);
        }
    }
    const std::string source = FindIniValue(ReadIni(video), "video_source").value_or("");
    if (envelope.empty() && !source.empty()) {
        if (auto old = LoadEnvelope(kept, 0)) envelope = std::move(*old);
        if (envelope.empty() && again) {
            std::string why;
            envelope = again(video, source, why);
            if (envelope.empty()) error = "its sound couldn't be fetched again: " + why;
        } else if (envelope.empty()) {
            error = "it was downloaded without its sound, and what was kept of that is gone: sync it "
                    "from the Music Videos screen, which fetches it again";
        }
    }
    if (envelope.empty()) return {};
    // as when it was first fetched: a guess from what's left isn't a match
    if (!own && MostlySilent(envelope)) {
        error = "its sound is silent for most of it (muted?)";
        return {};
    }
    SaveEnvelope(kept, envelope, stamp);
    return envelope;
}

}
