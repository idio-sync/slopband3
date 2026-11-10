#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Video/ytdlp.h"
#include "src/Video/ytmusic.h"

// Matching a song to its music video among a search's results, by what
// yt-dlp says of each: its title has the song's title and artist, its
// channel is the artist's own (or VEVO), "official video" in its title (from
// the artist or a verified channel), its length not far off the song's, and
// how often it's watched against the others (Rank). Words that say it's another kind of upload (a
// lyric video, a live one, a cover...) count against it, unless the chart's
// own title has them; an auto-generated art track (a "- Topic" channel) is
// never taken without asking, as its sound matches the song perfectly over a
// still picture. The score only orders the results. Taken without asking is
// only the song's official music video: YouTube Music's official upload of it
// (ytmusic.h), or failing that a strong hit; its sound matching the song's
// (video_fetch.h) still decides.

namespace band3::video {

struct SongInfo {
    std::string shortname;
    std::string title;
    std::string artist;
    int length_ms = 0;  // 0 not known
};

// lower case, accents taken off Latin letters, & as "and", $ as s, apostrophes
// dropped, other punctuation as spaces, one space between words
std::string Normalized(std::string_view text);

// a chart's title without what charts add in brackets ("(2x Bass Pedal)",
// "[RB3 Version]", "(feat. ...)"), kept where the brackets are the song's
// own ("(Don't Fear) The Reaper") or say what kind of take it is ("(Live)")
std::string ChartTitle(std::string_view title);

// "<artist> <title> official music video", and without the last words
std::string SearchQuery(const SongInfo& song);
std::string PlainQuery(const SongInfo& song);

struct ScoredCandidate {
    YtCandidate video;
    double score = 0.0;      // about 0..1
    bool penalized = false;  // a word says it's another kind of upload
    bool rejected = false;   // an art track: never taken without asking
    std::string note;        // why, for the Music Videos screen; "" for neither
    bool own_channel = false;     // the artist's own channel, or their VEVO
    bool official_title = false;  // "official video" or "official music video" in its title
    bool other_song = false;      // its title hasn't the song's
};

// a result alone, but for how often it's watched
ScoredCandidate Score(const SongInfo& song, const YtCandidate& video);
// The most-watched of the results that could be the song's video gets
// kViewsWeight more, one watched 10^kViewsSpan times less none
inline constexpr double kViewsWeight = 0.15;
inline constexpr double kViewsSpan = 3.0;
// all of them scored, how often each's watched too, best first
std::vector<ScoredCandidate> Rank(const SongInfo& song, const std::vector<YtCandidate>& videos);

// Results scoring this near the likeliest one (IsLikely) are as
// likely: often the same video uploaded again, in HD. Their pictures' sizes
// (yt-dlp's description of each) put the sharpest first, up to the height
// downloaded. One watched under kMinViewsShare as often as the most-watched
// of them is left where it is: an upscale, or a fan's copy.
inline constexpr double kSameScore = 0.05;
inline constexpr double kMinViewsShare = 0.01;
inline constexpr size_t kMaxCompared = 4;
// those results' places in `ranked`, in order; none unless there are two
std::vector<size_t> NearTies(const std::vector<ScoredCandidate>& ranked);
// those places' results reordered, the tallest picture (counted up to
// `max_height`) first; an unknown size (0) last; else as they were
void PreferSharper(std::vector<ScoredCandidate>& ranked, const std::vector<size_t>& places, int max_height);

// worth fetching the sound of, to match against the song
inline constexpr double kPlausibleScore = 0.35;
// Likely the song's video, by its score: results as likely are compared for
// the sharpest (NearTies). Not taken without asking on that alone: only an
// official upload or a strong hit is.
inline constexpr double kLikelyScore = 0.6;
bool IsLikely(const ScoredCandidate& c);

// A strong hit: the song's video, though YouTube Music doesn't call it
// official (it often types the artists' own as user uploads). Scored without
// how often it's watched (Score, not Rank) at kStrongScore or more, not
// another kind of upload nor an art track, from the artist's own channel (or
// VEVO, or a verified channel, its score counted as the artist's own
// channel's would be), with "official video" or "official music video" in
// its title.
inline constexpr double kStrongScore = 0.82;
bool IsStrongHit(const SongInfo& song, const ScoredCandidate& c);

// YouTube Music's official upload of the song: typed its official music video
// (OMV), credited to the song's artist ("the", and "vevo" or "official" at
// the end, not counted), its title having the song's (ChartTitle), and no
// word saying it's another kind of upload (a lyric or live one...) but those
// the chart's title has. `ytdlp_title`, yt-dlp's title for the same video
// when known, is the one read for those words: YouTube Music's can be
// another take's ("Hysteria (Live from Wembley Stadium)" for the video).
bool IsOfficialUpload(const SongInfo& song, const YtMusicVideo& video, std::string_view ytdlp_title = {});

// Why a result isn't the song's official music video, in a few words for
// the Music Videos screen ("not an official upload", "live", "lyric video",
// "another song", "another artist's"...); none when it is one: YouTube
// Music's official upload of the song (by `lookup`, for the same video ID), or
// a strong hit. A lookup that didn't run knows nothing official but strong hits.
std::optional<std::string> NotOfficialReason(const SongInfo& song, const ScoredCandidate& c,
                                             const YtMusicLookup& lookup);

}
