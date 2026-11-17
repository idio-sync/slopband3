#include "notices.h"
#include <mutex>
#include <utility>

namespace band3::notices {

namespace {
std::mutex g_mutex;
std::vector<Notice> g_waiting;
}  // namespace

void Post(Notice notice) {
    std::lock_guard lock(g_mutex);
    g_waiting.push_back(std::move(notice));
}

std::vector<Notice> Take() {
    std::lock_guard lock(g_mutex);
    return std::exchange(g_waiting, {});
}

}  // namespace band3::notices
