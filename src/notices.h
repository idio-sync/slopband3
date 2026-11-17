#pragma once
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
    // the title in RB3's yellow: something to celebrate (an achievement)
    bool highlight = false;
};

void Post(Notice notice);
// the notices posted since last asked, oldest first
std::vector<Notice> Take();

}  // namespace band3::notices
