#include "discord.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <thread>
#include <utility>
#include <vector>
#include <rex/logging/logger.h>
#include "src/Net/lan_play.h"
#include "src/Net/liveless_join.h"
#include "src/Net/local_address.h"
#include "src/Net/native_socket.h"
#include "src/Net/online_hooks.h"
#include "src/Render/native_view.h"
#include "src/settings.h"

namespace band3::discord {

namespace {

using Clock = std::chrono::steady_clock;
namespace dj = discord_join;

// band3's own Discord application, shown as "Rock Band 3". Its art assets are Rock Band 3 Deluxe's
// app's, under the same keys ("guitar" and the other instruments)
constexpr char kClientId[] = "1458963857585209450";
constexpr auto kRetryInterval = std::chrono::seconds(15);
constexpr auto kSendInterval = std::chrono::seconds(4);  // Discord allows ~5 updates / 20 s
constexpr int kHandshakeTimeoutMs = 3000;
constexpr int kFrameTimeoutMs = 1000;

// how often the worker looks at Discord's frames and the game: with joining on,
// often enough that a request or an accept doesn't wait on it
constexpr auto kPresencePoll = std::chrono::seconds(1);
constexpr auto kJoinPoll = std::chrono::milliseconds(250);
// an accepted request: how long the game has to go online, and a moment more
// once it has, for the overshell's register-online flow to finish, before the
// friend is invited (liveless_join.h waits as long for a join)
constexpr auto kAcceptOnlineTimeout = std::chrono::seconds(30);
constexpr auto kAcceptSettle = std::chrono::seconds(2);
// how long after a join from Discord its error (the game didn't go online) is
// still news
constexpr auto kJoinErrorWindow = std::chrono::seconds(45);

constexpr uint32_t kOpHandshake = 0;
constexpr uint32_t kOpFrame = 1;
constexpr uint32_t kOpClose = 2;
constexpr uint32_t kOpPing = 3;
constexpr uint32_t kOpPong = 4;

// the endpoint to use under the test harness: discord_test_ipc, or none
bool UnderHarness() { return REXCVAR_GET(test_port) != 0; }
const std::string& TestIpc() { return band3::settings::Startup().discord_test_ipc; }

// one connection to the Discord client's IPC endpoint
class Connection {
public:
    ~Connection() { Close(); }

#ifdef _WIN32
    bool Open() {
        if (UnderHarness()) {
            const std::string& name = TestIpc();
            if (name.empty()) return false;
            const int length = MultiByteToWideChar(CP_UTF8, 0, name.data(), static_cast<int>(name.size()),
                                                   nullptr, 0);
            std::wstring wide(static_cast<size_t>(length), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, name.data(), static_cast<int>(name.size()), wide.data(),
                                length);
            return OpenPipe(L"\\\\?\\pipe\\" + wide);
        }
        for (int i = 0; i < 10; i++) {
            if (OpenPipe(L"\\\\?\\pipe\\discord-ipc-" + std::to_wstring(i))) return true;
        }
        return false;
    }

    void Close() {
        if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
    }

    bool IsOpen() const { return pipe_ != INVALID_HANDLE_VALUE; }

    bool Write(const std::string& data) {
        size_t done = 0;
        while (done < data.size()) {
            DWORD written = 0;
            if (!WriteFile(pipe_, data.data() + done, static_cast<DWORD>(data.size() - done),
                           &written, nullptr)) {
                return false;
            }
            done += written;
        }
        return true;
    }

private:
    bool OpenPipe(const std::wstring& name) {
        HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                  OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) return false;
        pipe_ = pipe;
        return true;
    }

    // bytes waiting to be read, or -1 if the pipe is broken
    long Available() {
        DWORD avail = 0;
        if (!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &avail, nullptr)) return -1;
        return static_cast<long>(avail);
    }

    long ReadSome(char* buf, size_t len) {
        DWORD got = 0;
        if (!ReadFile(pipe_, buf, static_cast<DWORD>(len), &got, nullptr)) return -1;
        return static_cast<long>(got);
    }

    HANDLE pipe_ = INVALID_HANDLE_VALUE;
#else
    bool Open() {
        if (UnderHarness()) return !TestIpc().empty() && OpenSocket(TestIpc());
        const char* dirs[] = {std::getenv("XDG_RUNTIME_DIR"), std::getenv("TMPDIR"),
                              std::getenv("TMP"), std::getenv("TEMP"), "/tmp"};
        const char* subdirs[] = {"", "app/com.discordapp.Discord/", "snap.discord/"};
        for (const char* dir : dirs) {
            if (!dir || !*dir) continue;
            for (const char* sub : subdirs) {
                for (int i = 0; i < 10; i++) {
                    if (OpenSocket(std::string(dir) + "/" + sub + "discord-ipc-" + std::to_string(i))) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    void Close() {
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
    }

    bool IsOpen() const { return fd_ >= 0; }

    bool Write(const std::string& data) {
        size_t done = 0;
        while (done < data.size()) {
#ifdef MSG_NOSIGNAL
            constexpr int kFlags = MSG_NOSIGNAL;
#else
            constexpr int kFlags = 0;  // macOS ignores SIGPIPE (crash_trace_posix.cpp)
#endif
            ssize_t n = send(fd_, data.data() + done, data.size() - done, kFlags);
            if (n < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK) return false;
                pollfd p{fd_, POLLOUT, 0};
                if (poll(&p, 1, 1000) <= 0) return false;
                continue;
            }
            done += static_cast<size_t>(n);
        }
        return true;
    }

private:
    bool OpenSocket(const std::string& path) {
        sockaddr_un addr{};
        if (path.size() >= sizeof(addr.sun_path)) return false;
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return false;
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
        if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            close(fd);
            return false;
        }
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
        fd_ = fd;
        return true;
    }

    long Available() {
        pollfd p{fd_, POLLIN, 0};
        int r = poll(&p, 1, 0);
        if (r < 0 || (p.revents & (POLLERR | POLLNVAL))) return -1;
        // a hang-up with data still to read reads it first; recv then says closed
        if (p.revents & POLLIN) return 1;
        return (p.revents & POLLHUP) ? -1 : 0;
    }

    long ReadSome(char* buf, size_t len) {
        ssize_t n = recv(fd_, buf, len, 0);
        if (n == 0) return -1;  // closed
        if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
        return static_cast<long>(n);
    }

    int fd_ = -1;
#endif

public:
    // reads one frame, waiting up to timeout_ms for it to arrive
    bool ReadFrame(uint32_t& opcode, std::string& payload, int timeout_ms) {
        auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
        char header[8];
        if (!ReadExact(header, sizeof(header), deadline)) return false;
        uint32_t length = 0;
        opcode = 0;
        for (int i = 0; i < 4; i++) {
            opcode |= static_cast<uint32_t>(static_cast<unsigned char>(header[i])) << (8 * i);
            length |= static_cast<uint32_t>(static_cast<unsigned char>(header[4 + i])) << (8 * i);
        }
        if (length > 64 * 1024) return false;
        payload.assign(length, '\0');
        return ReadExact(payload.data(), length, deadline);
    }

    // the frames Discord has sent since the last call, without waiting for
    // more; false if the connection is gone
    bool ReadFrames(std::vector<std::pair<uint32_t, std::string>>& frames) {
        for (;;) {
            const long avail = Available();
            if (avail < 0) return false;
            if (avail == 0) return true;
            uint32_t opcode = 0;
            std::string payload;
            if (!ReadFrame(opcode, payload, kFrameTimeoutMs)) return false;
            frames.emplace_back(opcode, std::move(payload));
        }
    }

private:
    bool ReadExact(char* buf, size_t len, Clock::time_point deadline) {
        size_t got = 0;
        while (got < len) {
            long avail = Available();
            if (avail < 0) return false;
            if (avail == 0) {
                if (Clock::now() >= deadline) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            long n = ReadSome(buf + got, std::min(len - got, static_cast<size_t>(avail)));
            if (n < 0) return false;
            got += static_cast<size_t>(n);
        }
        return true;
    }
};

uint32_t ProcessId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<uint32_t>(getpid());
#endif
}

// Shared with the worker, under g_mutex: the presence wanted, the answers to
// requests the overlay and harness gave, and the status the worker last
// published for them.
std::atomic<bool> g_started{false};
std::thread g_thread;
std::mutex g_mutex;
std::condition_variable g_cv;
bool g_stop = false;
detail::Presence g_desired;
uint64_t g_version = 0;  // bumped on every state change
struct AnswerItem {
    std::string user_id;
    bool accept = false;
};
std::vector<AnswerItem> g_answers;
dj::Status g_status;

// discord_join and liveless on at startup: the game thread's frame hook
// reports the band's size
std::atomic<bool> g_join_active{false};
std::atomic<int> g_band_size{0};

void Post(detail::Presence presence) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_desired = std::move(presence);
        g_version++;
    }
    g_cv.notify_one();
}

// The worker's own state, which only its thread touches: the connection and
// Ask to Join's requests, accepts and replies to wait for.
class Worker {
public:
    Worker() {
        const auto& startup = band3::settings::Startup();
        status_.running = true;
        status_.join_setting = startup.discord_join;
        std::random_device random;
        party_id_ = dj::PartyId((static_cast<uint64_t>(random()) << 32) | random());
        const auto local = net::ResolveIPv4(net::LocalAddress());
        local_ipv4_ = local.empty() ? 0 : local.front();
    }

    void Run();

private:
    // what a command was sent for, to know what an ERROR reply answers
    struct Pending {
        enum class What { kSubscribe, kInvite, kClose } what;
        std::string user_id;
        std::string name;
    };
    struct Accepting {
        dj::Request request;
        Clock::time_point deadline;
        std::optional<Clock::time_point> online_at;
    };

    bool Connect();
    void Disconnect(const char* why);
    bool Send(const std::string& json);
    bool SendCommand(const std::string& json, uint64_t nonce, Pending pending);
    void HandleFrame(uint32_t opcode, const std::string& payload);
    void HandleEvent(const dj::Event& event);
    void HandleJoinRequest(const dj::Event& event);
    void HandleJoin(const dj::Event& event);
    void UpdateJoinable();
    void Accept(const std::string& user_id);
    void Decline(const dj::Request& request, const std::string& why);
    void Invite(const dj::Request& request);
    void PollAccepting();
    void PollRequests();
    void SendPresence(const detail::Presence& presence, uint64_t version);
    void Notice(std::string text, bool error);

    const uint32_t pid_ = ProcessId();
    Connection conn_;
    uint64_t nonce_ = 0;
    bool reported_missing_ = false;
    Clock::time_point next_connect_ = Clock::now();
    Clock::time_point next_send_ = Clock::now();
    uint64_t sent_version_ = 0;
    std::string sent_join_;  // the joinable part of the activity last sent
    bool resend_ = true;

    std::string party_id_;
    uint32_t local_ipv4_ = 0;
    dj::Requests requests_;
    std::map<std::string, Pending> pending_;  // by nonce
    std::optional<Accepting> accepting_;
    std::optional<dj::Party> party_;  // while joinable
    std::string logged_reason_ = "-";
    Clock::time_point joined_at_{};
    std::string join_error_shown_;
    dj::Status status_;
};

void Worker::Notice(std::string text, bool error) {
    REXLOG_INFO("Discord: {}", text);
    status_.notice = std::move(text);
    status_.notice_error = error;
    status_.notice_id++;
    status_.notice_at = Clock::now();
}

bool Worker::Send(const std::string& json) {
    if (!conn_.IsOpen()) return false;
    if (conn_.Write(detail::Frame(kOpFrame, json))) return true;
    Disconnect("connection lost");
    return false;
}

bool Worker::SendCommand(const std::string& json, uint64_t nonce, Pending pending) {
    if (!Send(json)) return false;
    pending_[std::to_string(nonce)] = std::move(pending);
    return true;
}

bool Worker::Connect() {
    if (UnderHarness() && TestIpc().empty()) {
        if (!reported_missing_) {
            REXLOG_INFO("Discord: not connecting under the test harness: discord_test_ipc names no "
                        "stand-in");
            reported_missing_ = true;
        }
        return false;
    }
    if (!conn_.Open()) {
        if (!reported_missing_) {
            REXLOG_INFO("Discord: not running; retrying every {} s", kRetryInterval.count());
            reported_missing_ = true;
        }
        return false;
    }

    std::string handshake = std::string("{\"v\":1,\"client_id\":\"") + kClientId + "\"}";
    uint32_t opcode = 0;
    std::string reply;
    std::optional<dj::Event> ready;
    if (conn_.Write(detail::Frame(kOpHandshake, handshake)) &&
        conn_.ReadFrame(opcode, reply, kHandshakeTimeoutMs) && opcode == kOpFrame) {
        ready = dj::ParseEvent(reply);
    }
    if (!ready || ready->kind != dj::Event::Kind::kReady) {
        REXLOG_WARN("Discord: handshake failed: {}", reply.empty() ? "no reply" : reply);
        conn_.Close();
        return false;
    }

    REXLOG_INFO("Discord: connected{}", UnderHarness() ? " to the harness's stand-in" : "");
    reported_missing_ = false;
    status_.connected = true;
    status_.user = ready->user_name;
    // presence goes on as before when Discord refuses these (a refused
    // subscription is an ERROR reply, HandleEvent)
    if (status_.join_setting && !status_.refused) {
        for (const char* event : {"ACTIVITY_JOIN", "ACTIVITY_JOIN_REQUEST"}) {
            const uint64_t nonce = ++nonce_;
            if (!SendCommand(detail::SubscribeJson(event, nonce), nonce, {Pending::What::kSubscribe, {}, {}})) {
                return false;
            }
        }
    }
    resend_ = true;
    return true;
}

// Discord closed or restarted: what was waiting on it goes, and connecting
// again subscribes and sends the activity again.
void Worker::Disconnect(const char* why) {
    if (!conn_.IsOpen()) return;
    REXLOG_INFO("Discord: {}; retrying every {} s", why, kRetryInterval.count());
    conn_.Close();
    next_connect_ = Clock::now() + kRetryInterval;
    status_.connected = false;
    status_.subscribed = false;
    pending_.clear();
    if (!requests_.Empty() || accepting_) {
        REXLOG_INFO("Discord: the join requests waiting went with the connection");
    }
    requests_.TakeAll();
    accepting_.reset();
}

void Worker::HandleFrame(uint32_t opcode, const std::string& payload) {
    switch (opcode) {
        case kOpPing:
            if (!conn_.Write(detail::Frame(kOpPong, payload))) Disconnect("connection lost");
            return;
        case kOpClose:
            REXLOG_INFO("Discord: closed the connection: {}", payload);
            Disconnect("closed");
            return;
        case kOpFrame:
            if (const auto event = dj::ParseEvent(payload)) HandleEvent(*event);
            return;
        default:
            return;
    }
}

void Worker::HandleEvent(const dj::Event& event) {
    std::optional<Pending> pending;
    if (const auto it = pending_.find(event.nonce); it != pending_.end()) {
        pending = std::move(it->second);
        pending_.erase(it);
    }
    switch (event.kind) {
        case dj::Event::Kind::kError: {
            const std::string message =
                event.error_message.empty() ? "error " + std::to_string(event.error_code) : event.error_message;
            if (event.cmd == "SUBSCRIBE" || (pending && pending->what == Pending::What::kSubscribe)) {
                if (!status_.refused) {
                    REXLOG_WARN("Discord: refused the join events ({}: {}); joining is off until band3 "
                                "restarts, presence carries on",
                                event.error_code, message);
                }
                status_.refused = true;
                status_.subscribed = false;
                status_.error = message;
                // the activity loses its party
                UpdateJoinable();
                return;
            }
            status_.error = message;
            if (pending && pending->what == Pending::What::kInvite) {
                Notice("Discord couldn't invite " + pending->name + ": " + message, true);
            } else if (pending && pending->what == Pending::What::kClose) {
                Notice("Discord couldn't turn down " + pending->name + "'s request: " + message, true);
            } else {
                REXLOG_WARN("Discord: {} failed ({}: {})", event.cmd, event.error_code, message);
            }
            return;
        }
        case dj::Event::Kind::kJoinRequest: HandleJoinRequest(event); return;
        case dj::Event::Kind::kJoin: HandleJoin(event); return;
        case dj::Event::Kind::kReady:
        case dj::Event::Kind::kOther:
            if (pending && pending->what == Pending::What::kSubscribe && !status_.refused) {
                status_.subscribed = true;
            }
            return;
    }
}

void Worker::HandleJoinRequest(const dj::Event& event) {
    if (!status_.join_setting || status_.refused) return;
    const dj::Request request{event.user_id, event.user_name.empty() ? "A friend" : event.user_name,
                              Clock::now()};
    REXLOG_INFO("Discord: {} ({}) asks to join", request.name, request.user_id);
    if (band3::render::InSong()) {
        Decline(request, "a song is playing");
        return;
    }
    requests_.Add(request);
}

void Worker::HandleJoin(const dj::Event& event) {
    if (!status_.join_setting) return;
    const auto secret = dj::DecodeSecret(event.secret);
    if (!secret) {
        REXLOG_WARN("Discord: a join whose secret band3 can't read ({}), dropped", event.secret);
        return;
    }
    if (!online::Liveless()) {
        Notice("Turn on Play online (Settings > Online)", true);
        return;
    }
    if (band3::render::InSong()) {
        Notice("Finish the song first", true);
        return;
    }
    const uint32_t address = dj::JoinAddress(*secret, online::KnownPublicAddress());
    const std::string where = dj::Ipv4Text(address) + ":" + std::to_string(secret->port);
    REXLOG_INFO("Discord: a friend let this game in; joining {}", where);
    if (!liveless_join::GameOnline()) {
        if (std::string error = online::GoOnline(); !error.empty()) {
            Notice("Couldn't join: " + error, true);
            return;
        }
    }
    if (std::string error = liveless_join::Join(address, secret->port, "discord"); !error.empty()) {
        Notice("Couldn't join: " + error, true);
        return;
    }
    // in another's band, this game isn't announced on the LAN
    lan::NoteJoinedOther(address);
    status_.last_join = where;
    joined_at_ = Clock::now();
    join_error_shown_.clear();
    // the join event doesn't name the host
    Notice("Joining a Discord friend's game...", false);
}

void Worker::UpdateJoinable() {
    dj::HostState host;
    host.join_setting = status_.join_setting;
    host.liveless = online::Liveless();
    host.refused = status_.refused;
    host.in_song = band3::render::InSong();
    host.players = g_band_size;
    host.public_ipv4 = online::KnownPublicAddress();
    const std::string reason = dj::WhyNotJoinable(host);
    status_.players = host.players;
    status_.public_ipv4 = host.public_ipv4;
    status_.joinable = reason.empty();
    status_.not_joinable = reason;
    if (reason.empty()) {
        dj::Secret secret{host.public_ipv4, online::LivelessPort(),
                          local_ipv4_ ? local_ipv4_ : host.public_ipv4};
        party_ = dj::Party{party_id_, std::max(host.players, 1), dj::EncodeSecret(secret)};
        status_.secret = party_->secret;
        status_.party = party_id_;
    } else {
        party_.reset();
        status_.secret.clear();
        status_.party.clear();
    }
    // a change of reason is logged once; the band's size changing isn't one
    if (status_.join_setting && reason != logged_reason_) {
        if (reason.empty()) {
            REXLOG_INFO("Discord: friends can ask to join (secret {})", status_.secret);
        } else {
            REXLOG_INFO("Discord: friends can't ask to join: {}", reason);
        }
        logged_reason_ = reason;
    }
}

void Worker::Decline(const dj::Request& request, const std::string& why) {
    REXLOG_INFO("Discord: turning down {}'s request: {}", request.name, why);
    status_.last_declined = request.user_id;
    const uint64_t nonce = ++nonce_;
    SendCommand(detail::CloseRequestJson(request.user_id, nonce), nonce,
                {Pending::What::kClose, request.user_id, request.name});
}

void Worker::Invite(const dj::Request& request) {
    REXLOG_INFO("Discord: inviting {} ({})", request.name, request.user_id);
    status_.last_invited = request.user_id;
    const uint64_t nonce = ++nonce_;
    if (SendCommand(detail::InviteJson(request.user_id, nonce), nonce,
                    {Pending::What::kInvite, request.user_id, request.name})) {
        Notice(request.name + " is joining", false);
    }
}

void Worker::Accept(const std::string& user_id) {
    std::optional<dj::Request> request = requests_.Take(user_id);
    if (!request) {
        Notice("That request ran out", true);
        return;
    }
    if (accepting_) {
        Decline(*request, "already going online for another");
        Notice("Still going online for " + accepting_->request.name, true);
        return;
    }
    UpdateJoinable();
    if (status_.players >= dj::kMaxPlayers) {
        Decline(*request, "the band is full");
        Notice("Your band is full: " + request->name + " was turned down", true);
        return;
    }
    if (!status_.joinable) {
        Decline(*request, status_.not_joinable);
        Notice("Can't take " + request->name + " now: " + status_.not_joinable, true);
        return;
    }
    if (liveless_join::GameOnline()) {
        Invite(*request);
        return;
    }
    // Accepting takes the game online by itself; the invite goes once it is
    if (std::string error = online::GoOnline(); !error.empty()) {
        Decline(*request, error);
        Notice("Couldn't go online: " + error, true);
        return;
    }
    accepting_ = Accepting{*request, Clock::now() + kAcceptOnlineTimeout, std::nullopt};
    Notice("Going online...", false);
}

void Worker::PollAccepting() {
    if (!accepting_) return;
    const auto now = Clock::now();
    if (band3::render::InSong()) {
        const dj::Request request = accepting_->request;
        accepting_.reset();
        Decline(request, "a song started");
        Notice("A song started, so " + request.name + " was turned down", true);
        return;
    }
    if (liveless_join::GameOnline()) {
        if (!accepting_->online_at) accepting_->online_at = now;
        if (now - *accepting_->online_at >= kAcceptSettle) {
            const dj::Request request = accepting_->request;
            accepting_.reset();
            Invite(request);
        }
        return;
    }
    if (now >= accepting_->deadline) {
        const dj::Request request = accepting_->request;
        accepting_.reset();
        Decline(request, "the game didn't go online");
        Notice("The game didn't go online: check player 1's overshell (with Rock Band 3 Deluxe, the "
               "slots must be the standard four). " + request.name + " was turned down",
               true);
    }
}

void Worker::PollRequests() {
    for (const dj::Request& request : requests_.Expire(Clock::now())) {
        REXLOG_INFO("Discord: {}'s request ran out", request.name);
    }
    // a song starting turns down the requests waiting
    if (!requests_.Empty() && band3::render::InSong()) {
        for (const dj::Request& request : requests_.TakeAll()) Decline(request, "a song started");
    }
    // a join from Discord that waited for the game to go online, and didn't
    if (!status_.last_join.empty() && Clock::now() - joined_at_ < kJoinErrorWindow) {
        const std::string error = liveless_join::GetStatus().error;
        if (!error.empty() && error != join_error_shown_) {
            join_error_shown_ = error;
            Notice("Couldn't join: " + error, true);
        }
    }
}

void Worker::SendPresence(const detail::Presence& presence, uint64_t version) {
    const std::string join_key = party_ ? party_->secret + "/" + std::to_string(party_->players) : "";
    const auto now = Clock::now();
    if (!resend_ && sent_version_ == version && sent_join_ == join_key) return;
    if (now < next_send_) return;
    const uint64_t nonce = ++nonce_;
    if (!Send(detail::ActivityJson(presence, pid_, nonce, false, party_ ? &*party_ : nullptr))) return;
    sent_version_ = version;
    sent_join_ = join_key;
    resend_ = false;
    next_send_ = now + kSendInterval;
}

void Worker::Run() {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_status = status_;
    while (!g_stop) {
        const detail::Presence presence = g_desired;
        const uint64_t version = g_version;
        std::vector<AnswerItem> answers;
        answers.swap(g_answers);
        lock.unlock();

        if (!conn_.IsOpen() && Clock::now() >= next_connect_) {
            if (!Connect()) {
                conn_.Close();
                next_connect_ = Clock::now() + kRetryInterval;
            }
        }
        if (conn_.IsOpen()) {
            std::vector<std::pair<uint32_t, std::string>> frames;
            const bool ok = conn_.ReadFrames(frames);
            for (const auto& [opcode, payload] : frames) HandleFrame(opcode, payload);
            if (!ok) Disconnect("connection lost");
        }
        if (status_.join_setting) {
            UpdateJoinable();
            for (const AnswerItem& answer : answers) {
                if (answer.accept) {
                    Accept(answer.user_id);
                } else if (auto request = requests_.Take(answer.user_id)) {
                    Decline(*request, "the host said no");
                }
            }
            PollAccepting();
            PollRequests();
        }
        if (conn_.IsOpen()) SendPresence(presence, version);

        status_.requests.assign(requests_.All().begin(), requests_.All().end());
        status_.accepting_user = accepting_ ? accepting_->request.user_id : "";
        status_.accepting_name = accepting_ ? accepting_->request.name : "";

        lock.lock();
        g_status = status_;
        // wake for new state or an answer, the next allowed send, a reconnect,
        // or to read what Discord sent
        auto wake = Clock::now() + (status_.join_setting ? kJoinPoll : kPresencePoll);
        if (!conn_.IsOpen()) {
            wake = std::max(wake, next_connect_);
        } else if (sent_version_ != g_version) {
            wake = std::min(wake, next_send_);
        }
        if (!g_stop && g_answers.empty()) g_cv.wait_until(lock, wake);
    }
    lock.unlock();

    if (conn_.IsOpen()) {
        conn_.Write(detail::Frame(kOpFrame, detail::ActivityJson({}, pid_, ++nonce_, true)));
        conn_.Close();
    }
}

}

bool Enabled() {
    return g_started.load();
}

void Start() {
    const auto& startup = band3::settings::Startup();
    if (g_started || !startup.discord_enabled) return;
    g_stop = false;
    g_started = true;
    g_join_active = startup.discord_join && startup.liveless;
    if (startup.discord_join && !startup.liveless) {
        REXLOG_INFO("Discord: discord_join needs liveless to host; joining friends says so");
    }
    SetMenus();
    g_thread = std::thread([] {
        Worker worker;
        worker.Run();
    });
}

void Stop() {
    if (!g_started) return;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_stop = true;
    }
    g_cv.notify_one();
    if (g_thread.joinable()) g_thread.join();
    g_started = false;
    g_join_active = false;
}

void SetMenus() {
    if (!Enabled()) return;
    Post(detail::Presence{});
}

void SetPlaying(std::string title, std::string artist, const events::BandInfo& band) {
    if (!Enabled()) return;
    detail::Presence presence;
    presence.playing = true;
    presence.title = detail::ToUtf8(title);
    presence.artist = detail::ToUtf8(artist);
    presence.band = detail::BandText(band);
    presence.start = static_cast<int64_t>(std::time(nullptr));
    Post(std::move(presence));
}

bool JoinActive() { return g_join_active.load(std::memory_order_relaxed); }

void NoteBandSize(int players) { g_band_size = players; }

discord_join::Status JoinStatus() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_status;
}

std::string Answer(const std::string& user_id, bool accept) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_started) return "Discord isn't running (discord_enabled)";
        if (!g_status.join_setting) return "discord_join is off";
        const bool waiting = std::any_of(g_status.requests.begin(), g_status.requests.end(),
                                         [&](const dj::Request& r) { return r.user_id == user_id; });
        if (!waiting) return "no request from " + user_id + " is waiting";
        g_answers.push_back({user_id, accept});
    }
    g_cv.notify_one();
    return {};
}

}
