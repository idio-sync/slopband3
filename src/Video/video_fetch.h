#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Video/sync_align.h"
#include "src/Video/video_files.h"
#include "src/Video/video_search.h"
#include "src/Video/ytdlp.h"
#include "src/Video/ytmusic.h"

// Getting one song's music video into the videos folder, synced: found by a
// search (the song's official music video's sound fetched and matched
// against the song's, the first that's a sure match taken, its picture
// fetched and checked for a still one; any other result only offered), or from a link or a file the
// player chose, which is taken whatever it matches (pinned: never replaced
// by a search). It ends as <shortname>.<ext> with its .ini (video_start_time,
// video_source, video_pinned) and its sync caches (sync_cache.h), the same
// as a video put there by hand. Runs on the caller's thread, which may wait
// minutes; what it needs from band3 comes in FetchSetup, so tests stand in.

namespace band3::video {

enum class FetchStage { kSearching, kFetchingSound, kMatching, kFetchingVideo, kChecking, kSaving };

// a search result as far as it got
struct TriedCandidate {
    ScoredCandidate candidate;
    std::optional<SyncResult> match;  // its sound against the song's, if fetched
    std::string problem;              // why it wasn't taken; "" if not tried
    bool official = false;            // YouTube Music's official upload of the song (IsOfficialUpload)
    std::string not_official;         // why it isn't the song's official music video; "" when it is
};

enum class FetchEnd {
    kDone,        // saved and synced
    kGuessed,     // saved (the player's choice), its offset only a guess: worth a check
    kUnsynced,    // saved without the song's sound: it syncs as the song first plays
    kReview,      // taking without asking off: the candidates are for the player to choose from
    kNoVideo,     // nothing that looks like the song's video
    // `message` says why: among others, an official video that couldn't be
    // downloaded, with none other to take
    kFailed,
    kStopped,     // cancelled
    kNoOfficial,  // no official music video matched the song: the candidates are the player's to choose from
};

struct FetchResult {
    FetchEnd end = FetchEnd::kFailed;
    std::string message;
    std::vector<TriedCandidate> candidates;
    std::filesystem::path video;   // where it's saved
    std::optional<double> offset;  // video_start_time, seconds
    std::string source;            // the link it came from
    // YouTube Music couldn't be asked which are official (or wasn't set up
    // to be): nothing but a strong hit or the artist's own upload was taken,
    // and asking again may do better
    bool lookup_failed = false;
};

struct FetchSetup {
    const YtDlp* ytdlp = nullptr;
    std::filesystem::path folder;  // the videos folder it goes in
    VideoFormat format;
    bool auto_accept = true;  // false: a search only proposes (kReview)
    bool keep_audio = false;  // keep the sound fetched, in .sync, to align again
    // how much of the song must overlap the video's sound for a match
    // (AlignEnvelopes'); less only for tests' short clips
    double min_overlap = 15.0;
    // the song's rhythm envelope (song_audio.h, or one captured); false,
    // with why, without it
    std::function<bool(const SongInfo&, std::vector<float>&, std::string&)> song_envelope;
    // a link's offset, when it's known (a suggested video's, measured once):
    // its picture alone is fetched and synced at it, its sound not matched
    std::optional<double> known_offset;
    // each stage as it starts (0), and a download's share done (0..1)
    std::function<void(FetchStage, double)> progress;
    const std::atomic<bool>* cancel = nullptr;
    // a search for a sharper copy of the video the song has, this many lines
    // tall: only results with a taller picture (up to format's) whose sound
    // matches the song's are taken; 0 any
    int sharper_than = 0;
    // a search done before: its results ranked again, in place of searching
    std::vector<YtCandidate> results;
    // the video the song has stays unless one taken matches the song's
    // sound (so, as with sharper_than, not without it)
    bool replacing = false;
    // the page of the video the song has: not fetched again, kept among the
    // results; with none other to take, the song's video is kept (kNoVideo)
    std::string has_source;
    // YouTube Music's word on which of the song's videos are official
    // (ytmusic.h): asked once a search has its results. Empty, or an answer
    // that didn't run, takes nothing but strong hits and the artist's own uploads.
    std::function<YtMusicLookup(const SongInfo&)> official_lookup;
    // its answer had before (kept with the song's status): used in place of asking
    std::optional<YtMusicLookup> official_answer;
};

// A search's results as kept, those found wanting for a reason of their own
// left out (a still picture, an art track, its sound not the song's, the
// site refusing it): what searching again would try
std::vector<YtCandidate> ResultsWorthTrying(const std::vector<TriedCandidate>& tried);
// the first of those, ranked as now, that would be taken without asking, in
// HitOf's order (official uploads as marked when searched)
std::optional<YtCandidate> PickNow(const SongInfo& song, const std::vector<TriedCandidate>& tried);

// how many of a search's likely results have their sound fetched, at most
inline constexpr int kMaxTries = 3;

// A search for the song's video, taken when sure (FetchSetup's auto_accept):
// YouTube Music's official uploads of it (added to the results if the search
// hadn't them), strong hits and the artist's own uploads, in HitOf's order,
// and nothing else (the last only with the song's sound to match); else its
// candidates, each with why it isn't official, as kNoOfficial (or
// kReview, auto_accept off). The still check opens video on this
// thread: StartVideoThread (video_decoder.h) first.
FetchResult FindSongVideo(const SongInfo& song, const FetchSetup& setup);
// The video at `url` (a candidate chosen, or a link pasted), pinned.
FetchResult FetchSongVideo(const SongInfo& song, std::string_view url, const FetchSetup& setup);
// A file of the player's, copied in (not moved), pinned.
FetchResult UseVideoFile(const SongInfo& song, const std::filesystem::path& file,
                         const FetchSetup& setup);

// A video's sound fetched again from the page it came from, as its rhythm
// envelope, the sound itself not kept; empty, with why in `error`, without
// it. Of `setup`, its ytdlp, folder, cancel and progress are used.
std::vector<float> FetchSoundEnvelope(std::string_view shortname, std::string_view url,
                                      const FetchSetup& setup, std::string& error);

// fetches the sound of the page at `url` for `video`, as FetchSoundEnvelope does
using RefetchSound = std::function<std::vector<float>(const std::filesystem::path& video,
                                                      const std::string& url, std::string& error)>;

// The rhythm envelope of a video's soundtrack, kept beside it (sync_cache.h's
// VideoEnvelopePath) for the next time. Most downloaded videos are a picture
// alone, so theirs can't be read again from the file: without a kept one that
// fits, it's taken from the file's sound, else the sound kept
// (music_video_keep_audio), else, for a downloaded video, a kept one whose
// file's time has changed since (copied, say), else `again`, if given. Empty,
// with why in `error`, without any.
std::vector<float> VideoSoundtrack(const std::filesystem::path& video, const RefetchSound& again,
                                   std::string& error);

// a FetchEnd's words, for the log and the Music Videos screen
std::string_view FetchEndText(FetchEnd end);

// A video downloaded before only official music videos were taken, checked
// once for being the song's: YouTube Music's official upload of it, or a
// strong hit or the artist's own (HitOf). Never flagged on doubt: only when YouTube Music
// answered and the video's title and channel are known.
enum class OfficialCheck {
    kSkipped,      // chosen by hand (pinned), not from a page (no video_source), or checked before
    kOfficial,     // the song's official music video
    kNotOfficial,  // flagged
    kUnchecked,    // YouTube Music or yt-dlp couldn't be asked: tried again on a later pass
};
struct OfficialVerdict {
    OfficialCheck check = OfficialCheck::kSkipped;
    std::string why;  // kNotOfficial's reason (NotOfficialReason); kUnchecked's trouble
    std::string by;   // kNotOfficial's: its channel
};
// `saved` are the song's search's candidates as kept (video_job_state.h),
// read for the video's title, channel and length; `lookup` asks YouTube Music
// (or gives its answer kept); `info` asks yt-dlp of the video's page, for a
// video not among them, and to confirm a flag from one kept before "verified"
// was (it would read as not verified).
OfficialVerdict CheckDownloadedVideo(
    const SongInfo& song, const VideoFile& video, const std::vector<TriedCandidate>& saved,
    const std::function<YtMusicLookup(const SongInfo&)>& lookup,
    const std::function<std::optional<YtCandidate>(std::string_view url, std::string& error)>& info);
// the .ini values that record it (VideoFile's OfficialFlag); none for one
// skipped or unchecked
std::vector<IniValue> OfficialFlagValues(const OfficialVerdict& verdict);

}
