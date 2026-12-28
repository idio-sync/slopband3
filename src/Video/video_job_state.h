#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "src/Video/video_fetch.h"

// What finding each song's music video last came to (video_jobs.h), kept in
// the user data root as band3_music_videos.json so the Music Videos screen's review
// list outlasts a restart: {"version": 1, "songs": {"<shortname>": {"end":,
// "message":, "when": seconds since 1970, "lookup_failed":, "lookup": {"ran":,
// "error":, "when":, "videos": [{"id":, "title":, "artists": [], "type":}]} (absent
// before the first), "candidates":
// [{"id":, "url":, "title":, "channel":, "duration":, "views":, "height":,
// "verified":, "score":, "penalized":, "rejected":, "note":, "problem":,
// "official":, "not_official":, "match": {"offset":, "score":, "margin":,
// "confident":} or null}]}}}.
// A file from before "verified", "official", "not_official" and
// "lookup_failed" reads them as false and "", and one from before "lookup" as
// having none.

namespace band3::video {

struct SongVideoStatus {
    FetchEnd end = FetchEnd::kFailed;
    std::string message;
    int64_t when = 0;
    std::vector<TriedCandidate> candidates;
    bool lookup_failed = false;  // FetchResult's
    // YouTube Music's answer last asked for the song (ytmusic.h), and when;
    // reused by later searches while it ran (LookupToReuse)
    std::optional<YtMusicLookup> lookup;
    int64_t lookup_when = 0;
};

using SongVideoStatuses = std::map<std::string, SongVideoStatus, std::less<>>;

// whether a library run leaves the song out, as it does a song no search found
// a video for: it ended with no official video after a lookup that ran. One
// whose check couldn't run is tried again, as is one whose official video
// couldn't be downloaded (kept so by an older band3; now kFailed), and so is any other outcome but
// "no video" and "to review".
bool LibraryRunSkips(const SongVideoStatus& status);

// the answer a search may use in place of asking YouTube Music again: one that
// ran. A failed one is asked for again, whenever the song is searched.
std::optional<YtMusicLookup> LookupToReuse(const SongVideoStatus& status);

std::string FormatVideoStatuses(const SongVideoStatuses& statuses);
// what can't be read is left out; another version's file gives none
SongVideoStatuses ParseVideoStatuses(std::string_view json);

}
