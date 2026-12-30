// Converting the Clone Hero and YARG songs in the content folders
// (clonehero_songs.h) in the background while the game runs: after the
// content scan, the songs not converted yet go to Content Import's converter
// (`content_import clonehero`, below normal priority, logged to
// <user data>/logs/import_clonehero_<stamp>.log), and each package it makes is
// added to the game's content (live_content.h's AddLivePackages), which takes
// it in at the Music Library's next refresh. The converter's runtime is
// downloaded only once the player has said yes (Settings > Content Import's
// Clone Hero and YARG songs entry asks); Pause and Rebuild all are kept in
// clonehero_songs.h's Settings.

#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
#include "clonehero_songs.h"

namespace band3::content::clonehero {

// In the content scan, before it reads SongsFolder: a staged Rebuild all,
// the packages of songs gone from the content folders, and the old packages
// of changed songs that this run converts again (clonehero_songs.h's
// PlanStartup), and packages no manifest entry names, while the game has none
// of them open. content_folders as configured, ones that aren't there included
// (their songs' packages are kept). Skipped while another band3's converter
// holds the folder's ConvertLock.
void PrepareAtStartup(const std::filesystem::path& user_data,
                      const std::vector<std::filesystem::path>& content_folders);

// After the content scan: looks for the songs and converts those that need
// it, on a thread of its own; once per run.
void StartAfterScan(const std::filesystem::path& user_data, std::vector<std::filesystem::path> content_folders);

// Looks again for songs, `folder` (one of the content folders, which may not
// have been there at the first look) with the rest, and converts what's new,
// once a conversion running is done. Before the first look, that one does it.
// The caller tells the player when the songs wait for an answer (WhyWaiting).
void LookAgain(const std::filesystem::path& folder);

// band3 is closing: a conversion running is stopped (its song is left as a
// .part, which the next start deletes)
void Stop();

enum class Blocker {
    kNone,
    kPaused,
    kNeedsAnswer,  // the runtime isn't there and the player hasn't been asked
    kDeclined,     // the player said no to downloading it
    kUnsupported,  // no runtime for this platform, or band3's scripts are missing
    kProblem,      // the download or the converter failed (`problem` says how)
};

struct Status {
    // the game is running: songs are found and converted (in the launcher,
    // only what the manifest says)
    bool in_game = false;
    bool looking = false;
    bool found_known = false;
    size_t found = 0;
    size_t converted = 0;
    std::vector<LeftOutSong> left_out;
    // found songs that need converting and haven't been
    size_t waiting = 0;
    // changed songs whose old package goes at the next start
    size_t next_start = 0;
    Blocker blocker = Blocker::kNone;
    std::string problem;
    bool downloading = false;
    int64_t received = 0;
    int64_t download_total = 0;
    bool converting = false;
    int done = 0;
    int total = 0;
    std::string item;  // the song being converted
    Settings settings;
    bool runtime_ready = false;
    uint64_t runtime_bytes = 0;  // what the download would be
    std::string runtime_source;
    std::filesystem::path last_log;
};

// what songs found now would wait for: kPaused, kNeedsAnswer, kDeclined,
// kUnsupported, or kNone. Reads files.
Blocker WhyWaiting(const std::filesystem::path& user_data);

// In game, what the conversion is doing; in the launcher, from the files.
Status CurrentStatus(const std::filesystem::path& user_data);

// Pause (persisted): a conversion running stops; unpausing goes on with it.
std::string SetPaused(const std::filesystem::path& user_data, bool paused);
// The player's answer to downloading the runtime (persisted). Yes, in game,
// downloads it and converts.
std::string SetConsent(const std::filesystem::path& user_data, bool yes);
// Rebuild all: every package goes at the next start, before the game opens
// any, and every song is converted again (the game may have the packages
// open now, so they can't go before).
std::string RequestRebuildAll(const std::filesystem::path& user_data, bool rebuild);

}  // namespace band3::content::clonehero
