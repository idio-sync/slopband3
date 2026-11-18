#include "src/Net/liveless_join.h"
#include <rex/logging/logger.h>
#include <rex/system/kernel_state.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "src/Net/liveless_rooms_client.h"
#include "src/Net/online_hooks.h"
#include "src/Net/port_mapping.h"

namespace band3::liveless_join {

namespace {

// 0 until the game first goes online
std::atomic<uint32_t> g_game_socket{0};

// A join made before the game went online: the host's address waits here
// until the game's online socket opens, then a moment more for the
// overshell's register-online flow to finish, since the game only takes an
// invite once it's online. A newer join takes the place of one waiting.
constexpr auto kOnlineTimeout = std::chrono::seconds(30);
constexpr auto kOnlineSettle = std::chrono::seconds(2);
constexpr auto kOnlinePoll = std::chrono::milliseconds(250);
std::mutex g_mutex;
std::condition_variable g_cv;
uint32_t g_address = 0;  // network order; 0 for none
uint16_t g_port = 0;
std::string g_who;
bool g_stop = false;
std::string g_error;
std::thread g_thread;

std::string Invite(uint32_t address, uint16_t port) {
    return online::FakeInvite(rooms::Ipv4Text(address), port, false);
}

void WaitThenJoin() {
    std::unique_lock lock(g_mutex);
    const auto deadline = std::chrono::steady_clock::now() + kOnlineTimeout;
    while (!g_stop && !GameSocket() && std::chrono::steady_clock::now() < deadline) {
        g_cv.wait_for(lock, kOnlinePoll);
    }
    if (!g_stop && GameSocket()) {
        g_cv.wait_for(lock, kOnlineSettle, [] { return g_stop; });
    }
    const uint32_t address = g_address;
    const uint16_t port = g_port;
    const std::string who = g_who;
    g_address = 0;
    if (g_stop) return;
    if (!GameSocket()) {
        g_error = "the game didn't go online: check player 1's overshell (with Rock Band 3 "
                  "Deluxe, the slots must be the standard four), then join again";
        REXLOG_WARN("{}: {}", who, g_error);
        return;
    }
    lock.unlock();
    REXLOG_INFO("{}: the game is online, joining {}:{}", who, rooms::Ipv4Text(address), port);
    if (std::string error = Invite(address, port); !error.empty()) {
        std::lock_guard relock(g_mutex);
        g_error = error;
    }
}

}  // namespace

void NoteGameSocket(uint32_t guest_handle) {
    g_game_socket = guest_handle;
    port_mapping::SetGameOnline(true);
}

void NoteSocketClosed(uint32_t guest_handle) {
    uint32_t open = guest_handle;
    // a handle the game closes is free for its next socket: forgotten, so a
    // socket that isn't the online one isn't taken for it
    if (guest_handle == 0 || !g_game_socket.compare_exchange_strong(open, 0)) return;
    port_mapping::SetGameOnline(false);
}

rex::system::object_ref<rex::system::XSocket> GameSocket() {
    const uint32_t handle = g_game_socket;
    rex::system::KernelState* kernel = REX_KERNEL_STATE();
    if (handle == 0 || !kernel) return {};
    return kernel->object_table()->LookupObject<rex::system::XSocket>(handle);
}

bool GameOnline() { return static_cast<bool>(GameSocket()); }

std::string Join(uint32_t address, uint16_t port, std::string_view who) {
    if (GameSocket()) return Invite(address, port);
    // a finished wait's thread, joined outside the lock its last error takes
    std::thread finished;
    {
        std::lock_guard lock(g_mutex);
        if (g_stop) return "band3 is closing";
        g_error.clear();
        const bool running = g_address != 0;
        g_address = address;
        g_port = port;
        g_who = who;
        if (!running) {
            finished = std::move(g_thread);
            g_thread = std::thread(WaitThenJoin);
        }
    }
    if (finished.joinable()) finished.join();
    REXLOG_INFO("{}: joining {}:{} once the game is online", who, rooms::Ipv4Text(address), port);
    return {};
}

Status GetStatus() {
    std::lock_guard lock(g_mutex);
    return {g_address != 0, g_error};
}

void ClearError() {
    std::lock_guard lock(g_mutex);
    g_error.clear();
}

void Stop() {
    {
        std::lock_guard lock(g_mutex);
        g_stop = true;
    }
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
}

}  // namespace band3::liveless_join
