#pragma once
// The plain TCP sockets a Liveless Rooms connection runs over, for
// liveless_rooms_client.cpp and liveless_rooms_check.cpp alone: non-blocking,
// so every wait can be cut short. Winsock on Windows, BSD sockets elsewhere.

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include "liveless_rooms_protocol.h"

namespace band3::rooms::sockets {

#ifdef _WIN32
using socket_t = SOCKET;
inline constexpr socket_t kNoSocket = INVALID_SOCKET;
inline void CloseSocket(socket_t s) { closesocket(s); }
inline int LastError() { return WSAGetLastError(); }
inline bool InProgress(int error) { return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS; }
inline bool Refused(int error) { return error == WSAECONNREFUSED; }
inline bool SetNonBlocking(socket_t s) {
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
}
inline constexpr int kSendFlags = 0;
// Winsock counts startups, so this one is harmless beside the SDK's: false if
// it didn't start
inline bool StartWinsock() {
    static const bool started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return started;
}
#else
using socket_t = int;
inline constexpr socket_t kNoSocket = -1;
inline void CloseSocket(socket_t s) { close(s); }
inline int LastError() { return errno; }
inline bool InProgress(int error) { return error == EINPROGRESS || error == EWOULDBLOCK || error == EAGAIN; }
inline bool Refused(int error) { return error == ECONNREFUSED; }
inline bool SetNonBlocking(socket_t s) {
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
// a server that went away is an error to send to, not a SIGPIPE
#ifdef MSG_NOSIGNAL
inline constexpr int kSendFlags = MSG_NOSIGNAL;
#else
inline constexpr int kSendFlags = 0;
#endif
inline bool StartWinsock() { return true; }
#endif

// what select found on one socket within `wait`
enum class Ready { kNone, kYes, kError };
inline Ready Wait(socket_t s, bool write, std::chrono::milliseconds wait) {
    fd_set set, errors;
    FD_ZERO(&set);
    FD_ZERO(&errors);
    FD_SET(s, &set);
    FD_SET(s, &errors);
    // tv_usec is a long, but an int on macOS
    timeval timeout{static_cast<long>(wait.count() / 1000),
                    static_cast<decltype(timeval::tv_usec)>((wait.count() % 1000) * 1000)};
#ifdef _WIN32
    const int nfds = 0;  // ignored on Windows
#else
    const int nfds = s + 1;
#endif
    // Windows reports a failed connect in the error set, not as writable
    const int n = select(nfds, write ? nullptr : &set, write ? &set : nullptr, &errors, &timeout);
    if (n < 0) return Ready::kError;
    return n == 0 ? Ready::kNone : Ready::kYes;
}

// all of `bytes`, waiting a little for room if the socket has none; false if
// the connection is gone
inline bool SendAll(socket_t s, const Bytes& bytes) {
    using namespace std::chrono_literals;
    size_t sent = 0;
    while (sent < bytes.size()) {
        const int n = static_cast<int>(send(s, reinterpret_cast<const char*>(bytes.data() + sent),
                                            static_cast<int>(bytes.size() - sent), kSendFlags));
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else if (n < 0 && InProgress(LastError())) {
            if (Wait(s, true, 1000ms) != Ready::kYes) return false;
        } else {
            return false;
        }
    }
    return true;
}

// Connects to `ipv4` (network order) on `port` (host order), giving up after
// `timeout`, or as soon as `stopped` says so (asked every `wake`). The
// connected non-blocking socket, or kNoSocket with `failure` saying why, in
// words about `server` (empty when stopped).
inline socket_t Connect(uint32_t ipv4, uint16_t port, const std::string& server, std::chrono::milliseconds timeout,
                        std::chrono::milliseconds wake, const std::function<bool()>& stopped, std::string& failure) {
    failure.clear();
    const socket_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNoSocket || !SetNonBlocking(s)) {
        if (s != kNoSocket) CloseSocket(s);
        failure = "couldn't make a socket for " + server;
        return kNoSocket;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = ipv4;

    const int result = connect(s, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    const int error = result == 0 ? 0 : LastError();
    if (result == 0) return s;
    if (!InProgress(error)) {
        failure = Refused(error) ? server + " refused the connection" : "couldn't connect to " + server;
        CloseSocket(s);
        return kNoSocket;
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!stopped()) {
        const Ready ready = Wait(s, true, wake);
        if (ready == Ready::kError) {
            failure = "couldn't connect to " + server;
            break;
        }
        if (ready == Ready::kYes) {
            int outcome = 0;
#ifdef _WIN32
            int length = sizeof(outcome);
#else
            socklen_t length = sizeof(outcome);
#endif
            getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&outcome), &length);
            if (outcome == 0) return s;
            failure = Refused(outcome) ? server + " refused the connection" : "no answer from " + server;
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            failure = "no answer from " + server;
            break;
        }
    }
    CloseSocket(s);
    return kNoSocket;
}

}  // namespace band3::rooms::sockets
