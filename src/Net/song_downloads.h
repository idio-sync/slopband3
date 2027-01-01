#pragma once
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include "rhythmverse.h"

// Songs downloaded from RhythmVerse (rhythmverse.h) into the songs folder,
// one at a time on a thread of their own, for the web page's RhythmVerse tab.
// They go into a "rhythmverse" folder in the first of content_folders, and the
// game takes each in once it's in the main hub or the Music Library
// (src/Content/live_content.h). Only songs a search has found can be
// downloaded, or one a song request names (song_requests.h), which band3 looks
// up on RhythmVerse itself; and only what RhythmVerse hosts itself or what's on
// a site file_hosts.h can download from. A file that isn't an RB3 package is
// thrown away.

namespace band3::rhythmverse {

// where downloads go; empty when content_folders names no folder
std::filesystem::path DownloadFolder();

// songs a search found, so they can be downloaded
void Remember(const std::vector<Song>& songs);

enum class QueueResult {
    kQueued,     // or already queued, or downloading
    kHave,       // already in the content folders (IsDownloaded)
    kUnknown,    // no search has found it (nor, with a hint, RhythmVerse's searches)
    kUnreachable,  // no search has found it, and RhythmVerse didn't answer: worth asking again
    kNotHosted,  // nowhere band3 downloads from (mega.nz, a .rar, the official DLC...)
    kNoFolder,   // content_folders names no folder
    kNoUpdate,   // asked to update one RhythmVerse has nothing newer of (UpdateOf)
};

// What a song request says a file ID is, to look it up on RhythmVerse by
// (LookupSearches) when no search this session has found it. Only searched
// for: the song band3 downloads is RhythmVerse's, not this.
struct SongHint {
    std::string_view title;
    std::string_view artist;
};

// a song, or with update a newer version of one band3 downloaded: it goes
// beside the old one as .pending and takes its place at the next launch. One
// no search has found is looked up on RhythmVerse with the hint, if there is
// one (a few requests, 2 s apart, so not from the game thread); without one
// it's kUnknown, as for the web page, whose songs come from its searches. With
// one, kUnknown is RhythmVerse saying it doesn't have it, and kUnreachable
// that it didn't answer.
QueueResult QueueDownload(std::string_view file_id, bool update = false,
                          const SongHint* hint = nullptr);

// what band3 has downloaded, from the download folder's rhythmverse.json
DownloadRecords Records();

// songs a search found: the records of those band3 downloaded take them as
// their latest version (NoteLatest), so an update shows without searching again
void NoteSeen(const std::vector<Song>& songs);

// Checks RhythmVerse for newer versions of what band3 downloaded, on a thread
// of its own, unless a check is running already: a few requests to its
// recently updated uploads (UpdateFeed), noting what it finds in the records.
// At launch it waits a while first, and asks nothing when the last check was
// recent; asked for on the page, it goes now. Without downloads it asks nothing.
void CheckForUpdates(bool at_launch);
UpdateCheckStatus CheckStatus();

// this session's downloads, in the order they were asked for
std::vector<Download> Downloads();

// the files in every content folder and their subfolders, as LocalSongs keeps
// them, however they got there; listed again when a minute old, or after a
// download. A listing with files the last didn't have has the content folders
// scanned again for packages, so the game takes in songs copied in by hand.
std::set<std::pair<std::string, int64_t>> LocalFiles();

// a download in progress stops (and its file goes) when band3 closes
void StopDownloads();

}
