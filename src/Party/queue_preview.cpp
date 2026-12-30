#include "queue_preview.h"

#include <atomic>
#include <mutex>

namespace band3::party_queue {

namespace {

std::mutex g_mutex;
std::string g_song;
// apart from g_song, for the audio thread and each frame's check
std::atomic<bool> g_previewing{false}, g_list_open{false};

}  // namespace

void SetPreviewSong(const std::string& shortname) {
    std::lock_guard lock(g_mutex);
    g_song = shortname;
    g_previewing.store(!shortname.empty(), std::memory_order_relaxed);
}

std::string PreviewSong() {
    std::lock_guard lock(g_mutex);
    return g_song;
}

void SetSongListOpen(bool open) { g_list_open.store(open, std::memory_order_relaxed); }

bool Previewing() {
    return g_previewing.load(std::memory_order_relaxed) && g_list_open.load(std::memory_order_relaxed);
}

}  // namespace band3::party_queue
