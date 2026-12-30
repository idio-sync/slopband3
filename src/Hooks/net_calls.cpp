#include <rex/ppc/hook.h>
#include <rex/logging/logger.h>
#include "src/sdk_compat/kernel.h"
#include <rex/types.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <format>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "generated/band3_init.h"
#include "src/Net/game_socket_sends.h"
#include "src/Net/liveless_join.h"
#include "src/Net/liveless_rooms.h"
#include "src/Net/native_socket.h"
#include "src/Net/net_stats.h"
#include "src/Net/online.h"
#include "src/Net/online_hooks.h"
#include "src/sdk_export.h"
#include "src/settings.h"

// RB3's networking (Quazal, for Rock Central and online play) through the
// SDK's NetDll exports. rexglue v0.11 serves Quazal's overlapped UDP and
// getsockname itself (v0.10 didn't, and band3 did them on the host), so band3
// now works around the SDK's calls rather than in place of them:
//   - XNetDnsLookup, which still finds nothing in the SDK, is band3's;
//   - WSAWaitForMultipleEvents waits for any event where the game asks for any;
//   - getsockname tells Quazal the port it asked for, where Liveless moved it
//     (GuestPort);
//   - a received datagram that is a Liveless Rooms port check's
//     (liveless_rooms.h's TakeProbe) is taken out before the game or the counts
//     see it, and the receive goes on, or the game posts it again;
//   - datagrams band3 sends from the game's socket (the Rooms NAT punch,
//     game_socket_sends.h) go out through the SDK's sendto on a game thread,
//     Quazal's transport thread's, before its next wait (10 ms at most);
//   - with log_net_calls on, each call is logged; the datagrams sent and
//     received are counted too (net_stats.h).

namespace {

using Export = band3::SdkFunction;
using band3::SdkExport;

// Quazal polls some of these in a loop: each one's first 200 calls are
// logged, then every 10000th
bool ShouldLog(std::atomic<uint64_t>& calls) {
    if (!REXCVAR_GET(log_net_calls)) return false;
    const uint64_t n = calls.fetch_add(1);
    return n < 200 || n % 10000 == 0;
}

void Forward(Export* sdk, const char* name, std::atomic<uint64_t>& calls, PPCContext& ctx,
             uint8_t* base) {
    const uint32_t r3 = ctx.r3.u32, r4 = ctx.r4.u32, r5 = ctx.r5.u32, r6 = ctx.r6.u32,
                   r7 = ctx.r7.u32;
    if (sdk) {
        sdk(ctx, base);
    } else {
        ctx.r3.u64 = static_cast<uint64_t>(-1);
    }
    if (ShouldLog(calls)) {
        REXLOG_INFO("net: {}({:#x}, {:#x}, {:#x}, {:#x}, {:#x}) -> {:#x}", name, r3, r4, r5, r6, r7,
                    ctx.r3.u32);
    }
}

std::string Endpoint(uint32_t address, uint16_t port) {
    // both in network order
    return std::format("{}.{}.{}.{}:{}", address & 0xFF, (address >> 8) & 0xFF,
                       (address >> 16) & 0xFF, address >> 24,
                       static_cast<uint16_t>((port >> 8) | (port << 8)));
}

// Winsock errors
constexpr uint32_t kInvalidHandle = 6;    // WSA_INVALID_HANDLE
constexpr uint32_t kInvalid = 10022;      // WSAEINVAL
constexpr uint32_t kIoIncomplete = 996;   // WSA_IO_INCOMPLETE
constexpr uint32_t kIoPending = 997;      // WSA_IO_PENDING
constexpr uint32_t kNoBuffers = 10055;    // WSAENOBUFS
constexpr uint32_t kHostNotFound = 11001; // WSAHOST_NOT_FOUND
// a NetDll call's 9th and 10th arguments (lpOverlapped and the completion
// routine for WSASendTo and WSARecvFrom), on the caller's stack
constexpr uint32_t kNinthArgument = 0x54;
constexpr uint32_t kTenthArgument = 0x5C;
// the caller the game's own wrappers pass (XNCALLER_TITLE)
constexpr uint32_t kTitleCaller = 1;
// the guest's sockaddr_in: family (big-endian), port and address (network
// order), padding
constexpr uint32_t kSockaddrSize = 16;

uint16_t HostOrder(uint16_t port) { return static_cast<uint16_t>((port >> 8) | (port << 8)); }

// The port the guest asked bind for, for a socket bound on `port` (host
// order): Liveless' bind hook (liveless.cpp) moves the game's ports 9100-9103
// by liveless_port's distance from 9103, and the game, told the port it bound,
// must hear its own. Told 9203 for its 9103 socket, Quazal never closed its
// sockets when joining a game, so the join went out on a port of its own, and
// a join that failed left the game with no session (its own game couldn't
// bind its ports again).
uint16_t GuestPort(uint16_t port) {
    if (!band3::online::Liveless()) return port;
    const int shift = band3::online::LivelessPort() - band3::online::kGamePort;
    constexpr int kFirstGamePort = 9100;
    if (shift == 0 || port < kFirstGamePort + shift || port > band3::online::kGamePort + shift) {
        return port;
    }
    return static_cast<uint16_t>(port - shift);
}

void SetLastError(PPCContext& ctx, uint8_t* base, uint32_t error) {
    static Export* const sdk = SdkExport("__imp__NetDll_WSASetLastError");
    if (!sdk) return;
    PPCContext call = ctx;
    call.r3.u64 = error;
    sdk(call, base);
}

uint32_t GetLastError(PPCContext& ctx, uint8_t* base) {
    static Export* const sdk = SdkExport("__imp__NetDll_WSAGetLastError");
    if (!sdk) return 0;
    PPCContext call = ctx;
    sdk(call, base);
    return call.r3.u32;
}

void SetEvent(uint32_t event) {
    if (!event) return;
    band3::sdk::SetGuestEvent(event);
}

// --- what band3 knows of the game's sockets ------------------------------------

std::mutex g_mutex;
// each socket's bound port (host order), from bind; 0 for an ephemeral one
std::unordered_map<uint32_t, uint16_t> g_ports;

// a receive posted with an overlapped: what to look at once it completes, and
// to post it again with
struct Receive {
    uint32_t caller, socket, buffers, buffer_count, bytes, flags, from, from_length;
};
// by WSAOVERLAPPED
std::unordered_map<uint32_t, Receive> g_receives;

// datagrams band3 sends from the game's socket (game_socket_sends.h)
struct QueuedSend {
    std::vector<uint8_t> datagram;
    uint32_t address;  // network order
    uint16_t port;     // network order
};
std::deque<QueuedSend> g_sends;

uint16_t PortOf(uint32_t socket) {
    std::lock_guard lock(g_mutex);
    const auto it = g_ports.find(socket);
    return it == g_ports.end() ? 0 : it->second;
}

// the first `length` bytes a receive put in its guest buffers
std::vector<uint8_t> Received(uint8_t* base, const Receive& receive, uint32_t length) {
    std::vector<uint8_t> datagram;
    // WSABUF: length, then the buffer
    for (uint32_t i = 0; i < receive.buffer_count && datagram.size() < length; i++) {
        const uint32_t size = REX_LOAD_U32(receive.buffers + 8 * i);
        const uint32_t buffer = REX_LOAD_U32(receive.buffers + 8 * i + 4);
        const uint32_t take = std::min<uint32_t>(size, length - uint32_t(datagram.size()));
        datagram.insert(datagram.end(), base + buffer, base + buffer + take);
    }
    return datagram;
}

// the sender a receive wrote, both in network order
void SenderOf(uint8_t* base, const Receive& receive, uint32_t& address, uint16_t& port) {
    address = 0;
    port = 0;
    if (!receive.from) return;
    std::memcpy(&port, base + receive.from + 2, 2);
    std::memcpy(&address, base + receive.from + 4, 4);
}

// Whether a datagram a receive took is the game's: a Rooms port check's isn't,
// and is counted for neither
bool GamesDatagram(uint8_t* base, const Receive& receive, uint32_t length) {
    const std::vector<uint8_t> datagram = Received(base, receive, length);
    if (band3::rooms::TakeProbe(datagram.data(), datagram.size())) return false;
    uint32_t address = 0;
    uint16_t port = 0;
    SenderOf(base, receive, address, port);
    band3::net_stats::NoteReceived(PortOf(receive.socket), address, HostOrder(port), length);
    static std::atomic<uint64_t> calls{0};
    if (ShouldLog(calls)) REXLOG_INFO("net: received {} bytes from {}", length, Endpoint(address, port));
    return true;
}

// Posts `receive` again, from the game's own WSARecvFrom, through the SDK's,
// from below the caller's frame (its 9th and 10th arguments go on a stack of
// their own, not on the caller's locals). Returns the SDK's result: 0 when a
// datagram came at once, with its length in `length`.
uint32_t PostAgain(PPCContext& ctx, uint8_t* base, const Receive& receive, uint32_t overlapped,
                   uint32_t& length) {
    static Export* const sdk = SdkExport("__imp__NetDll_WSARecvFrom");
    if (!sdk) return ~0u;
    PPCContext call = ctx;
    call.r1.u64 = ctx.r1.u32 - 0x100;
    if (receive.bytes) REX_STORE_U32(receive.bytes, 0);
    call.r3.u64 = receive.caller;
    call.r4.u64 = receive.socket;
    call.r5.u64 = receive.buffers;
    call.r6.u64 = receive.buffer_count;
    call.r7.u64 = receive.bytes;
    call.r8.u64 = receive.flags;
    call.r9.u64 = receive.from;
    call.r10.u64 = receive.from_length;
    REX_STORE_U32(call.r1.u32 + kNinthArgument, overlapped);
    REX_STORE_U32(call.r1.u32 + kTenthArgument, 0);
    sdk(call, base);
    if (call.r3.u32 == 0 && receive.bytes) length = REX_LOAD_U32(receive.bytes);
    return call.r3.u32;
}

// Sends what band3 queued from the game's socket, through the SDK's sendto,
// on this (game) thread
void SendQueued(PPCContext& ctx, uint8_t* base) {
    std::deque<QueuedSend> sends;
    {
        std::lock_guard lock(g_mutex);
        if (g_sends.empty()) return;
        sends.swap(g_sends);
    }
    static Export* const sdk = SdkExport("__imp__NetDll_sendto");
    const auto socket = band3::liveless_join::GameSocket();
    rex::kernel::ISystemHeap* heap = band3::sdk::SystemHeap();
    for (const QueuedSend& send : sends) {
        if (!sdk || !socket || !heap) {
            REXLOG_INFO("net: a datagram for {} wasn't sent: the game isn't online", Endpoint(send.address, send.port));
            continue;
        }
        const uint32_t size = uint32_t(send.datagram.size());
        const uint32_t block = heap->SystemHeapAlloc(((size + 3) & ~3u) + kSockaddrSize);
        if (!block) continue;
        std::memcpy(base + block, send.datagram.data(), size);
        const uint32_t to = block + ((size + 3) & ~3u);
        uint8_t* sockaddr = base + to;
        sockaddr[0] = 0;
        sockaddr[1] = 2;  // AF_INET
        std::memcpy(sockaddr + 2, &send.port, 2);
        std::memcpy(sockaddr + 4, &send.address, 4);
        std::memset(sockaddr + 8, 0, 8);
        // NetDll_sendto(caller, socket, buffer, length, flags, to, to_length)
        PPCContext call = ctx;
        call.r3.u64 = kTitleCaller;
        call.r4.u64 = *socket;
        call.r5.u64 = block;
        call.r6.u64 = size;
        call.r7.u64 = 0;
        call.r8.u64 = to;
        call.r9.u64 = kSockaddrSize;
        sdk(call, base);
        const bool sent = call.r3.u32 == size;
        if (sent) band3::net_stats::NoteSent(PortOf(*socket), send.address, HostOrder(send.port), size);
        REXLOG_INFO("net: band3 sent {} bytes to {} from the game's socket{}", size,
                    Endpoint(send.address, send.port), sent ? "" : ", which failed");
        heap->SystemHeapFree(block);
    }
}

}  // namespace

namespace band3::net_calls {

void SendFromGameSocket(std::vector<uint8_t> datagram, uint32_t address, uint16_t port) {
    std::lock_guard lock(g_mutex);
    g_sends.push_back(QueuedSend{std::move(datagram), address, port});
}

}  // namespace band3::net_calls

#define BAND3_NET_CALL(name)                                   \
    extern "C" REX_FUNC(__imp__##name) {                       \
        static Export* const sdk = SdkExport("__imp__" #name); \
        static std::atomic<uint64_t> calls{0};                 \
        Forward(sdk, #name, calls, ctx, base);                 \
    }

BAND3_NET_CALL(NetDll_WSAStartup)
BAND3_NET_CALL(NetDll_WSACreateEvent)
BAND3_NET_CALL(NetDll_XNetStartup)
BAND3_NET_CALL(NetDll_XNetGetTitleXnAddr)
BAND3_NET_CALL(NetDll_XNetGetConnectStatus)
BAND3_NET_CALL(NetDll_XNetConnect)
BAND3_NET_CALL(NetDll_XNetServerToInAddr)
BAND3_NET_CALL(NetDll_XNetXnAddrToInAddr)
BAND3_NET_CALL(NetDll_XNetRegisterKey)
BAND3_NET_CALL(NetDll_XNetQosLookup)
BAND3_NET_CALL(NetDll_socket)
BAND3_NET_CALL(NetDll_connect)
BAND3_NET_CALL(NetDll_setsockopt)
BAND3_NET_CALL(NetDll_ioctlsocket)
BAND3_NET_CALL(NetDll_select)
BAND3_NET_CALL(NetDll_recvfrom)
BAND3_NET_CALL(NetDll_sendto)

// Under the test harness (test_port) the game looks up no names, so a test
// never sends a DNS query off the PC: only addresses ("127.0.0.1") and
// localhost resolve, and anything else, a Rock Central server's name say, is
// not found. The harness's online tests use addresses throughout.
bool HarnessAllowsLookup(const std::string& host) {
    if (REXCVAR_GET(test_port) == 0 || host == "localhost") return true;
    int parts = 1;
    for (char c : host) {
        if (c == '.') {
            parts++;
        } else if (c < '0' || c > '9') {
            return false;
        }
    }
    return parts == 4;
}

// NetDll_XNetDnsLookup(caller, const char* host, event, XNDNS** result),
// looked up on the host before it returns, which Quazal, polling the result,
// takes as a lookup that finished at once
extern "C" REX_FUNC(__imp__NetDll_XNetDnsLookup) {
    // XNDNS: status, address count, then up to 8 IPv4 addresses
    constexpr uint32_t kMaxAddresses = 8;
    constexpr uint32_t kSize = 8 + 4 * kMaxAddresses;
    const uint32_t host_ptr = ctx.r4.u32, event = ctx.r5.u32, result = ctx.r6.u32;
    if (!host_ptr || !result) {
        ctx.r3.u64 = kInvalid;
        return;
    }
    const std::string host(reinterpret_cast<const char*>(base + host_ptr),
                           strnlen(reinterpret_cast<const char*>(base + host_ptr), 256));
    const bool allowed = HarnessAllowsLookup(host);
    if (!allowed) REXLOG_INFO("net: DNS {} not looked up under the test harness", host);
    const auto addresses = allowed ? band3::net::ResolveIPv4(host) : std::vector<uint32_t>{};
    const uint32_t dns = band3::sdk::SystemHeap()->SystemHeapAlloc(kSize, 4);
    if (!dns) {
        ctx.r3.u64 = kNoBuffers;
        return;
    }
    std::memset(base + dns, 0, kSize);
    const auto count = static_cast<uint32_t>(std::min<size_t>(addresses.size(), kMaxAddresses));
    REX_STORE_U32(dns, count ? 0 : kHostNotFound);
    REX_STORE_U32(dns + 4, count);
    // network order, as the guest keeps an IN_ADDR
    for (uint32_t i = 0; i < count; i++) std::memcpy(base + dns + 8 + 4 * i, &addresses[i], 4);
    REX_STORE_U32(result, dns);
    SetEvent(event);
    ctx.r3.u64 = 0;
    static std::atomic<uint64_t> calls{0};
    if (ShouldLog(calls)) {
        REXLOG_INFO("net: DNS {} -> {}", host,
                    count ? Endpoint(addresses[0], 0) + std::format(" ({} found)", count)
                          : std::string("not found"));
    }
}

// NetDll_XNetDnsRelease(caller, XNDNS*): frees what band3's lookup gave
extern "C" REX_FUNC(__imp__NetDll_XNetDnsRelease) {
    if (ctx.r4.u32) band3::sdk::SystemHeap()->SystemHeapFree(ctx.r4.u32);
    ctx.r3.u64 = 0;
}

// NetDll_bind(caller, socket, const sockaddr* name, name_length): the port, for the counts
extern "C" REX_FUNC(__imp__NetDll_bind) {
    static Export* const sdk = SdkExport("__imp__NetDll_bind");
    static std::atomic<uint64_t> calls{0};
    const uint32_t socket = ctx.r4.u32, name = ctx.r5.u32, name_length = ctx.r6.u32;
    uint16_t port = 0;
    if (name && name_length >= 4) std::memcpy(&port, base + name + 2, 2);
    Forward(sdk, "NetDll_bind", calls, ctx, base);
    if (ctx.r3.u32 == 0) {
        std::lock_guard lock(g_mutex);
        g_ports[socket] = HostOrder(port);
    }
}

// NetDll_getsockname(caller, socket, sockaddr* name, int* name_length): the
// SDK's answer, with the port the game asked for
extern "C" REX_FUNC(__imp__NetDll_getsockname) {
    static Export* const sdk = SdkExport("__imp__NetDll_getsockname");
    static std::atomic<uint64_t> calls{0};
    const uint32_t name = ctx.r5.u32, name_length = ctx.r6.u32;
    Forward(sdk, "NetDll_getsockname", calls, ctx, base);
    if (ctx.r3.u32 != 0 || !name || !name_length || REX_LOAD_U32(name_length) < 4) return;
    uint16_t port = 0;
    std::memcpy(&port, base + name + 2, 2);
    const uint16_t told = HostOrder(GuestPort(HostOrder(port)));
    std::memcpy(base + name + 2, &told, 2);
    if (told != port && ShouldLog(calls)) {
        REXLOG_INFO("net: getsockname: the socket on port {} is the game's {}", HostOrder(port), HostOrder(told));
    }
}

// NetDll_WSAWaitForMultipleEvents(count, events, wait_all, timeout, alertable):
// Quazal's transport thread waits here for any of its 8 events (its receive's,
// its send's), 10 ms at a time. rexglue v0.16.1's passes wait_all on as the
// kernel's wait type, where 0 is all of them and 1 any: the thread slept
// through every datagram. band3 waits through the kernel's own call.
extern "C" REX_FUNC(__imp__NetDll_WSAWaitForMultipleEvents) {
    static Export* const sdk = SdkExport("__imp__NtWaitForMultipleObjectsEx");
    static std::atomic<uint64_t> calls{0};
    constexpr uint32_t kMaxEvents = 64;
    constexpr uint32_t kWaitAll = 0, kWaitAny = 1;
    constexpr uint32_t kUserMode = 1;
    constexpr uint32_t kForever = 0xFFFFFFFF, kFailed = 0xFFFFFFFF;
    constexpr uint32_t kStatusAlerted = 0x101;
    SendQueued(ctx, base);
    const uint32_t count = ctx.r3.u32, events = ctx.r4.u32, wait_all = ctx.r5.u32,
                   timeout = ctx.r6.u32, alertable = ctx.r7.u32;
    if (!sdk || !count || count > kMaxEvents) {
        SetLastError(ctx, base, kInvalid);
        ctx.r3.u64 = kFailed;
        return;
    }
    PPCContext call = ctx;
    do {
        call = ctx;
        // the timeout, relative and in 100 ns, on a stack below the caller's
        call.r1.u64 = ctx.r1.u32 - 0x100;
        const uint32_t ticks = call.r1.u32 + 0x80;
        REX_STORE_U64(ticks, static_cast<uint64_t>(-static_cast<int64_t>(timeout) * 10000));
        call.r3.u64 = count;
        call.r4.u64 = events;
        call.r5.u64 = wait_all ? kWaitAll : kWaitAny;
        call.r6.u64 = kUserMode;
        call.r7.u64 = alertable;
        call.r8.u64 = timeout == kForever ? 0 : ticks;
        sdk(call, base);
    } while (call.r3.u32 == kStatusAlerted);
    // an event's index, a timeout or an APC, as Winsock says them; else an
    // NTSTATUS error: a handle that isn't an event's
    const bool failed = static_cast<int32_t>(call.r3.u32) < 0;
    if (failed) SetLastError(ctx, base, kInvalidHandle);
    ctx.r3.u64 = failed ? kFailed : call.r3.u32;
    if (ShouldLog(calls)) {
        REXLOG_INFO("net: NetDll_WSAWaitForMultipleEvents({}, {:#x}, {}, {} ms) -> {:#x}", count, events,
                    wait_all, timeout, ctx.r3.u32);
    }
}

// NetDll_WSARecvFrom(caller, socket, WSABUF* buffers, count, DWORD* bytes,
// DWORD* flags, sockaddr* from, int* from_length, WSAOVERLAPPED*, routine)
extern "C" REX_FUNC(__imp__NetDll_WSARecvFrom) {
    static Export* const sdk = SdkExport("__imp__NetDll_WSARecvFrom");
    static std::atomic<uint64_t> calls{0};
    const Receive receive{ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                          ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
    const uint32_t overlapped = REX_LOAD_U32(ctx.r1.u32 + kNinthArgument);
    if (overlapped) {
        std::lock_guard lock(g_mutex);
        g_receives[overlapped] = receive;
    }
    Forward(sdk, "NetDll_WSARecvFrom", calls, ctx, base);
    uint32_t result = ctx.r3.u32;
    uint32_t length = result == 0 && receive.bytes ? REX_LOAD_U32(receive.bytes) : 0;
    // a datagram at once: the game's, or a port check's, which goes, the
    // receive posted again until a datagram of the game's comes or none waits
    while (result == 0 && !GamesDatagram(base, receive, length)) {
        if (!overlapped) {
            Forward(sdk, "NetDll_WSARecvFrom", calls, ctx, base);
            result = ctx.r3.u32;
            length = result == 0 && receive.bytes ? REX_LOAD_U32(receive.bytes) : 0;
            continue;
        }
        result = PostAgain(ctx, base, receive, overlapped, length);
        if (result != 0) {
            // pending again, as the game's call now is
            ctx.r3.u64 = result;
            SetLastError(ctx, base, kIoPending);
            return;
        }
    }
    if (result == 0 && overlapped) {
        std::lock_guard lock(g_mutex);
        g_receives.erase(overlapped);
    }
}

// NetDll_WSAGetOverlappedResult(caller, socket, WSAOVERLAPPED*, DWORD* bytes,
// BOOL wait, DWORD* flags)
extern "C" REX_FUNC(__imp__NetDll_WSAGetOverlappedResult) {
    static Export* const sdk = SdkExport("__imp__NetDll_WSAGetOverlappedResult");
    static std::atomic<uint64_t> calls{0};
    const uint32_t overlapped = ctx.r5.u32, bytes = ctx.r6.u32;
    Forward(sdk, "NetDll_WSAGetOverlappedResult", calls, ctx, base);
    Receive receive{};
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_receives.find(overlapped);
        if (it == g_receives.end()) return;
        receive = it->second;
        // done, or failed: either way no longer the SDK's pending receive
        if (ctx.r3.u32 != 0 || GetLastError(ctx, base) != kIoIncomplete) g_receives.erase(it);
    }
    if (ctx.r3.u32 == 0) return;
    if (GamesDatagram(base, receive, bytes ? REX_LOAD_U32(bytes) : 0)) return;
    // a port check's: nothing for the game, which posts its receive again
    ctx.r3.u64 = 0;
    SetLastError(ctx, base, kIoIncomplete);
}

// NetDll_WSASendTo(caller, socket, WSABUF* buffers, count, DWORD* bytes, flags,
// const sockaddr* to, to_length, WSAOVERLAPPED*, routine)
extern "C" REX_FUNC(__imp__NetDll_WSASendTo) {
    static Export* const sdk = SdkExport("__imp__NetDll_WSASendTo");
    static std::atomic<uint64_t> calls{0};
    const uint32_t socket = ctx.r4.u32, buffers = ctx.r5.u32, count = ctx.r6.u32, to = ctx.r9.u32,
                   to_length = ctx.r10.u32;
    uint32_t size = 0;
    for (uint32_t i = 0; i < count; i++) size += REX_LOAD_U32(buffers + 8 * i);
    Forward(sdk, "NetDll_WSASendTo", calls, ctx, base);
    if (ctx.r3.u32 != 0 || !to || to_length < 8) return;
    uint16_t port = 0;
    uint32_t address = 0;
    std::memcpy(&port, base + to + 2, 2);
    std::memcpy(&address, base + to + 4, 4);
    band3::net_stats::NoteSent(PortOf(socket), address, HostOrder(port), size);
}

// the game's online socket closing is the game leaving online (liveless_join.h)
extern "C" REX_FUNC(__imp__NetDll_closesocket) {
    static Export* const sdk = SdkExport("__imp__NetDll_closesocket");
    static std::atomic<uint64_t> calls{0};
    const uint32_t socket = ctx.r4.u32;
    {
        std::lock_guard lock(g_mutex);
        std::erase_if(g_receives, [socket](const auto& r) { return r.second.socket == socket; });
        g_ports.erase(socket);
    }
    Forward(sdk, "NetDll_closesocket", calls, ctx, base);
    band3::liveless_join::NoteSocketClosed(socket);
}
