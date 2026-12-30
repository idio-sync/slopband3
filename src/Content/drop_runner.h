// Runs the drops on band3's window (drop_songs.h) on a thread of its own, one
// after another, in the launcher and in the game: gathers what the library
// has, copies the songs, hands them to the running game (live_content.h's
// AddLivePackages, clonehero_import.h's LookAgain) and tells the player, once
// a song being played is over. src/drop_events.h brings it the drops.
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
#include "drop_songs.h"

namespace band3::content::drop {

// Starts the thread, which first deletes what a run cut off left half copied.
// config: band3.toml, for a folder used where it is
void Start(std::filesystem::path config);
// Stops a copy where it is, waiting a moment for it to clean up. UI thread
void Stop();

// A drop, for the content_folders there are now. UI thread; returns at once.
void Drop(std::vector<std::filesystem::path> paths);

// A big folder the player is asked about before anything of its drop is copied
struct Question {
    uint64_t id = 0;
    std::vector<std::filesystem::path> folders;
    Message text;
};
enum class Reply { kUse, kCopy, kCancel };
inline constexpr const char* kReplies[] = {"Use this folder where it is", "Copy the songs", "Cancel"};
// the first question waiting; none during a song. It stays until it's answered
std::optional<Question> Pending();
// `used`, with kUse: what came of adding the folders to the settings, "" or why
// not, by the launcher, whose settings they're in. Without it they're added to
// band3.toml here.
void Answer(uint64_t id, Reply reply, std::optional<std::string> used = std::nullopt);

// for the test harness
struct Status {
    size_t waiting = 0;  // drops not started
    bool busy = false;
    bool asking = false;
    size_t done = 0;
    size_t added = 0, converting = 0, already = 0, versions = 0, failed = 0;  // the last one's
    std::string line;  // what the player was (or will be) told of it
};
Status CurrentStatus();

}
