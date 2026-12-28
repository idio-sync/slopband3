#pragma once

#include <string>
#include <string_view>
#include <vector>

// YouTube Music's own word on a video: its search, filtered to videos, says of
// each result what kind of upload it is (musicVideoType). That is the label's
// metadata, so a fan's re-upload titled "Official Video" can't fake it:
// MUSIC_VIDEO_TYPE_OMV is the rights holder's music video, _UGC a user's
// upload, _ATV an art track. Asked the way ytmusicapi (MIT) does, against the
// web API YouTube Music's own page uses, with no sign-in and no key. That API
// is undocumented: the request and the reply's paths are kept in
// ytmusic.cpp alone, with a test over a saved reply (tests/data).

namespace band3::video {

struct YtMusicVideo {
    std::string id;                    // YouTube's video ID
    std::string title;                 // as YouTube Music shows it, which may differ from YouTube's
    std::vector<std::string> artists;  // the credited artists
    std::string type;                  // "MUSIC_VIDEO_TYPE_OMV", ...; "" when the result has none
    // the user's channel it's credited to, when it's no artist's page. Kept out
    // of `artists`, as it's not the artist's word; it says only that the reply
    // was read (YtMusicVideosUsable), and isn't kept with a song's status.
    std::string uploader;
};

inline constexpr std::string_view kYtMusicOfficial = "MUSIC_VIDEO_TYPE_OMV";

// how many videos a song's lookup reads: all that one reply has. The official
// one can be near its end (Imagine's is 19th).
inline constexpr int kYtMusicResults = 20;

// the JSON body of a videos-filtered search for query
std::string YtMusicSearchBody(std::string_view query);

// the first `max` videos of a search's reply; none for a reply that is empty,
// not JSON or not the shape it was
std::vector<YtMusicVideo> ParseYtMusicSearch(std::string_view reply, int max);

// whether parsed results look like a real answer: some result has a type and
// some is credited, to an artist or a user's channel (for many a song they're
// all users' uploads: none official, which is an answer). Results that lost
// either mean the reply's shape changed. An empty list is YouTube Music having
// nothing, an answer too.
bool YtMusicVideosUsable(const std::vector<YtMusicVideo>& videos);

struct YtMusicLookup {
    bool ran = false;  // false when it couldn't be asked or the reply made no sense; see error
    std::string error;
    std::vector<YtMusicVideo> videos;  // ran with none: YouTube Music has no videos for the query
};

// one search over the network, at most `max` videos
YtMusicLookup SearchYtMusic(std::string_view query, int max);

}
