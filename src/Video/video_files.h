#pragma once

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "src/Video/sync_align.h"

// Where a song's music video is: <shortname>.<ext> in one of the
// music_videos_folder setting's folders, and beside it, optionally,
// <shortname>.ini with Clone Hero's song.ini key video_start_time, the
// video's time in milliseconds at the song's start (negative: the video
// starts that much into the song). band3 also keeps there video_source, the
// link a video was downloaded from, and video_pinned = 1 for one chosen by
// hand, which finding videos for many songs at once never replaces.

namespace band3::video {

// What band3 found when it checked a video downloaded before it took only
// official music videos (video_fetch.h's CheckDownloadedVideo), kept in the
// .ini beside it: video_official_checked = 1 once it's been looked at, and
// for one that isn't the song's official music video, video_not_official = 1
// with why (video_not_official_why) and whose upload it is
// (video_not_official_by). A video downloaded or chosen again takes them out.
inline constexpr std::string_view kOfficialCheckedKey = "video_official_checked";
inline constexpr std::string_view kNotOfficialKey = "video_not_official";
inline constexpr std::string_view kNotOfficialWhyKey = "video_not_official_why";
inline constexpr std::string_view kNotOfficialByKey = "video_not_official_by";

struct OfficialFlag {
    bool checked = false;
    bool not_official = false;  // flagged
    std::string why;            // flagged: why, in a few words ("live", "not an official upload"...)
    std::string by;             // flagged: its channel; "" not known
};
// as an .ini's text has it
OfficialFlag ParseOfficialFlag(std::string_view ini);

// Whether a video is flagged for its sound: its last match with its song's
// (sync_cache.h's LoadResult) says it isn't the song's, and the player hasn't
// settled it. Only for one downloaded (video_source in its .ini) and not
// chosen by hand (video_pinned), with no offset set (video_start_time, by a
// sure match or by hand). So nothing of its own is kept: syncing it surely,
// moving it, keeping it or finding another each take the flag off.
bool SoundFlagged(const std::optional<SyncResult>& result, std::string_view ini);

struct VideoFile {
    std::filesystem::path path;
    // seconds into the video at the song's start
    double start_time = 0.0;
    // whether the .ini sets it (auto-sync leaves a set one alone)
    bool start_time_set = false;
    std::string source;  // video_source; "" for none
    bool pinned = false;  // video_pinned = 1
    OfficialFlag official;
    // video_segments: for a video cut otherwise than its song (sync_align.h's
    // AlignSegments), the parts after the first, whose offset is start_time;
    // none for one offset throughout
    std::vector<VideoSegment> segments;
    // video_rate: the video's seconds a second of the song, for a soundtrack
    // at another speed (SegmentMap::rate); 1 without it
    double rate = 1.0;
    // the song's length in seconds, from the game (SetMusicVideoSong), not the
    // .ini; 0 not known
    double song_seconds = 0.0;
};

// "61500:4100, 143000:gap": each part's start in the song and its offset (or
// a gap), in milliseconds; sorted, what isn't one left out
std::vector<VideoSegment> ParseSegments(std::string_view value);
std::string FormatSegments(const std::vector<VideoSegment>& later);

// which part the song's time is in: 0 the first (start_time's), k the
// segments' k-1th
size_t SegmentAt(const VideoFile& file, double song_time);
// the video's time at the song's (song time * rate + its part's offset), or
// none in a gap
std::optional<double> VideoTimeAt(const VideoFile& file, double song_time);

// a key and its value for an .ini; no value takes the key out
using IniValue = std::pair<std::string, std::optional<std::string>>;

// the .ini beside a video: <shortname>.ini
inline std::filesystem::path IniFor(const std::filesystem::path& video) {
    std::filesystem::path ini = video;
    ini.replace_extension(".ini");
    return ini;
}

// the extensions looked for, in order
inline constexpr std::string_view kVideoExtensions[] = {".mp4", ".m4v", ".mov", ".mkv",
                                                         ".webm", ".avi", ".wmv"};

// the first folder's video for the song, or none (no shortname, no file);
// its start time from the .ini beside it, 0 without one
std::optional<VideoFile> FindVideo(const std::vector<std::filesystem::path>& folders,
                                   std::string_view shortname);

// The shortnames FindVideo finds a video for in the folders, read in one look
// through each, as VideoNameKey gives them: for marking many songs at once
std::set<std::string> VideoNames(const std::vector<std::filesystem::path>& folders);
// a shortname as VideoNames keeps it: as it is, or in lower case on Windows,
// whose folders don't tell case apart
std::string VideoNameKey(std::string_view shortname);

// video_start_time in an .ini's text, in seconds; 0 without it. A
// `[section]` line and `;` or `#` comments are skipped, as are other keys.
double ParseStartTime(std::string_view ini);
std::optional<double> FindStartTime(std::string_view ini);
// a key's value in an .ini's text, trimmed; none without it
std::optional<std::string> FindIniValue(std::string_view ini, std::string_view key);
// video_rate in an .ini's text; 1 without it, or for one that isn't a speed
// a map takes (sync_align.h's kMaxDrift, with room for one set by hand)
double ParseRate(std::string_view ini);
// a rate as video_rate's value, or none (taking it out) for 1
std::optional<std::string> FormatRate(double rate);

// The .ini's text with each key set to its value: its line replaced where
// there is one, else added under [song] (made if missing); a key with no
// value taken out. The rest kept as it was, line endings too.
std::string WithIniValues(std::string_view ini, const std::vector<IniValue>& values);
// video_start_time set to `seconds` (whole milliseconds)
std::string WithStartTime(std::string_view ini, double seconds);

// written over the video's .ini; false if it can't be
bool WriteIniValues(const std::filesystem::path& video, const std::vector<IniValue>& values);
bool WriteStartTime(const std::filesystem::path& video, double seconds);
// A map as video_start_time (its first matched part's offset, which also
// covers a gap before it: the video hasn't begun there), video_segments
// (the rest; taken out for a map of one part) and video_rate (taken out at 1)
bool WriteSegmentMap(const std::filesystem::path& video, const SegmentMap& map);
// the map as those two: its first matched part's offset and the parts after;
// false with none matched
bool SplitMap(const SegmentMap& map, double& start, std::vector<VideoSegment>& later);
// a match (sync_align.h's MatchSong) as the .ini's: a sure map's parts, else
// its first offset alone, which takes any video_segments and video_rate out
bool WriteMatch(const std::filesystem::path& video, const Match& match);
// the match's result saved (sync_cache.h's ResultPath), with the parts
// WriteMatch would write
bool SaveMatchResult(const std::filesystem::path& video, const Match& match);
// Whether an .ini's offset was set, or its parts changed, by hand: it has one,
// and not what the last result (sync_cache.h's) had written there
bool SyncSetByHand(std::string_view ini, const std::optional<SyncResult>& last);
// the video's .ini's text; "" without one
std::string ReadIni(const std::filesystem::path& video);

}
