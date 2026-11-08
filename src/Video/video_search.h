#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "src/Video/ytdlp.h"

// Matching a song to its music video among a search's results, by what
// yt-dlp says of each: its title has the song's title and artist, its
// channel is the artist's own (or VEVO), "official video" in its title (from
// the artist or a verified channel), its length not far off the song's, and
// how often it's watched against the others (Rank). Words that say it's another kind of upload (a
// lyric video, a live one, a cover...) count against it, unless the chart's
// own title has them; an auto-generated art track (a "- Topic" channel) is
// never taken without asking, as its sound matches the song perfectly over a
// still picture. The score only orders which results' sound is fetched to
// match against the song (video_fetch.h): the match decides.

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
};

// a result alone, but for how often it's watched
ScoredCandidate Score(const SongInfo& song, const YtCandidate& video);
// The most-watched of the results that could be the song's video gets
// kViewsWeight more, one watched 10^kViewsSpan times less none
inline constexpr double kViewsWeight = 0.15;
inline constexpr double kViewsSpan = 3.0;
// all of them scored, how often each's watched too, best first
std::vector<ScoredCandidate> Rank(const SongInfo& song, const std::vector<YtCandidate>& videos);

// Results scoring this near the likeliest one taken without asking are as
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
// taken without asking, once its sound matches too
inline constexpr double kAutoAcceptScore = 0.6;
bool CanAutoAccept(const ScoredCandidate& c);

}
