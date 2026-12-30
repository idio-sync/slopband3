#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Short notes for the player that need no answer, from any thread: a music
// video's offset moved with [ and ], an achievement unlocked, the test
// harness's `banner`. The in-game dialog takes them once a frame and shows
// them as banners at the top of the screen (InGameHost::notices).

namespace band3::notices {

struct Notice {
    // a notice with the key of one still showing takes its place (the next
    // press of the same key); empty for one of its own
    std::string key;
    std::string title;
    std::string line;
    // a smaller line under it (what an achievement was for)
    std::string detail;
    // the title in RB3's yellow: something to celebrate (an achievement)
    bool highlight = false;
    // an achievement of the game's, by its ID: the banner shows its picture,
    // and its name and description where `line` is empty (band3_app.h's
    // TakeNotices looks them up: the harness's `banner achievement <id>`)
    std::optional<uint32_t> achievement;
    // something went wrong: in the warning colour, and up for longer
    bool error = false;
    // no banner: the one with `key` goes now
    bool end = false;
};

void Post(Notice notice);
// the notices posted since last asked, oldest first
std::vector<Notice> Take();

}  // namespace band3::notices
