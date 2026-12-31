#include "port_mapping.h"
#include <rex/logging/logger.h>
#include <array>
#include <chrono>
#include <cstring>
#include <functional>
#include <iterator>
#include <memory>
#include <random>
#include "gateway_address.h"
#include "native_socket.h"
#include "online.h"
#include "port_mapping_lifecycle.h"
#include "port_mapping_protocol.h"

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
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <miniupnpc.h>
#include <upnpcommands.h>
#include <upnperrors.h>

namespace band3::port_mapping {

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// what band3 asks for, as RB3Enhanced: an hour, renewed at half of what the
// router grants
constexpr uint32_t kLifetime = 3600;
// a PCP or NAT-PMP request goes again this long after the first while
// nothing answers (RFC 6886's doubling from 250 ms, cut short), and a router
// silent for kGiveUp doesn't speak it
constexpr std::chrono::milliseconds kResends[] = {250ms, 500ms, 1000ms, 2000ms};
constexpr auto kGiveUp = 3500ms;
// deleting the mapping
constexpr auto kDeleteBudget = 1000ms;
// how often a wait on the router's answer looks at Stop
constexpr auto kSlice = 50ms;
// how long SSDP discovery waits for routers to answer
constexpr int kDiscoverMs = 2000;
// UPnP's OnlyPermanentLeasesSupported and ConflictInMappingEntry
constexpr int kUpnpPermanentOnly = 725;
constexpr int kUpnpConflict = 718;
// what band3 calls its UPnP mappings, to know one again
constexpr char kUpnpDescription[] = "band3";

#ifdef _WIN32
using socket_t = SOCKET;
constexpr socket_t kNoSocket = INVALID_SOCKET;
void CloseSocket(socket_t s) { closesocket(s); }
#else
using socket_t = int;
constexpr socket_t kNoSocket = -1;
void CloseSocket(socket_t s) { close(s); }
#endif

std::string Ipv4Text(uint32_t address) {
    uint8_t b[4];
    std::memcpy(b, &address, 4);
    return std::to_string(b[0]) + "." + std::to_string(b[1]) + "." + std::to_string(b[2]) + "." +
           std::to_string(b[3]);
}

// The router itself, by PCP, NAT-PMP and UPnP, on the Mapper's thread.
class RealRouter final : public Router {
public:
    explicit RealRouter(Config config) : config_(std::move(config)) {
#ifdef _WIN32
        // miniupnpc leaves Winsock to its caller; the count keeps the SDK's
        WSADATA wsa;
        started_ = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#endif
        // PCP knows the mapping by this, to renew and delete it
        std::random_device random;
        for (uint8_t& b : nonce_) b = static_cast<uint8_t>(random());
    }

    ~RealRouter() override {
        Reset();
#ifdef _WIN32
        if (started_) WSACleanup();
#endif
    }

    // NAT-PMP's external address request, then UPnP's GetExternalIPAddress:
    // both only ask, mapping nothing. PCP has no such question (its ANNOUNCE
    // answer carries no address; only a MAP's does), so a router speaking
    // PCP alone tells the address when the game goes online and it's mapped.
    uint32_t LearnAddress(const Context& context, Method& method, std::string& error) override {
        context_ = &context;
        Reset();
        std::string errors;
        auto add = [&](const std::string& e) { errors += (errors.empty() ? "" : "; ") + e; };
        uint32_t address = 0;
        if (GatewayAllowed()) {
            method = Method::kNatPmp;
            context.trying(method);
            std::string e;
            address = AskNatPmpAddress(e);
            if (!address) add(e);
        }
        if (!address && UpnpAllowed() && !context.stopping()) {
            method = Method::kUpnp;
            context.trying(method);
            std::string e;
            if (OpenUpnp(e)) {
                address = UpnpExternalAddress();
                if (!address) e = "the UPnP router didn't say its public address";
            }
            if (!address) add(e);
        }
        Reset();
        error = errors;
        return address;
    }

    // Each way the harness guard allows, until one maps the port.
    bool Map(const Context& context, Mapping& mapping, std::string& error) override {
        context_ = &context;
        Reset();
        if (GatewayAllowed() && MapWithGateway(mapping, error)) return true;
        if (context.stopping()) return false;
        if (UpnpAllowed()) {
            std::string upnp_error;
            if (MapWithUpnp(mapping, upnp_error)) return true;
            if (context.stopping()) return false;
            error += (error.empty() ? "" : "; ") + upnp_error;
        }
        Reset();
        return false;
    }

    bool Renew(const Context& context, Mapping& mapping, std::string& error) override {
        context_ = &context;
        Reply reply;
        Answer answer = Answer::kSilent;
        switch (mapping.method) {
            case Method::kUpnp: {
                uint32_t lease = 0;
                if (!AddUpnp(lease, error)) return false;
                mapping.lease_s = lease;
                return true;
            }
            case Method::kPcp: answer = AskPcp(kLifetime, reply, kGiveUp); break;
            case Method::kNatPmp: answer = AskNatPmpMap(kLifetime, reply, kGiveUp); break;
            case Method::kNone: return false;
        }
        if (answer == Answer::kStopped) {
            error = "stopping";
            return false;
        }
        const bool pcp = mapping.method == Method::kPcp;
        if (answer == Answer::kSilent || reply.kind != (pcp ? Reply::Kind::kPcpMap : Reply::Kind::kNatPmpMap)) {
            error = "no answer from the router at " + where_;
            return false;
        }
        if (reply.result != 0) {
            error = pcp ? PcpResultText(reply.result) : NatPmpResultText(reply.result);
            return false;
        }
        if (reply.external_port != config_.port) {
            error = "the router moved it to port " + std::to_string(reply.external_port);
            return false;
        }
        mapping.lease_s = reply.lifetime_s;
        if (pcp && reply.external_ipv4) mapping.external_ipv4 = reply.external_ipv4;
        return true;
    }

    // the router lets go of the mapping now, not when it lapses
    bool Delete(const Context& context, const Mapping& mapping) override {
        context_ = &context;
        bool deleted = false;
        Reply reply;
        switch (mapping.method) {
            case Method::kPcp:
                deleted = AskPcp(0, reply, kDeleteBudget, false) == Answer::kReply &&
                          reply.kind == Reply::Kind::kPcpMap && reply.result == 0;
                break;
            case Method::kNatPmp:
                deleted = AskNatPmpMap(0, reply, kDeleteBudget, false) == Answer::kReply &&
                          reply.kind == Reply::Kind::kNatPmpMap && reply.result == 0;
                break;
            case Method::kUpnp: {
                const std::string port = std::to_string(config_.port);
                deleted = UPNP_DeletePortMapping(urls_.controlURL, data_.first.servicetype, port.c_str(), "UDP",
                                                 nullptr) == UPNPCOMMAND_SUCCESS;
                break;
            }
            case Method::kNone: break;
        }
        Reset();
        return deleted;
    }

private:
    enum class Answer { kReply, kSilent, kStopped };

    void Log(const std::string& line) { context_->log(line); }
    bool Stopping() { return context_->stopping(); }

    // under the test harness, each way only with its override
    bool GatewayAllowed() const { return !config_.harness || !config_.gateway.empty(); }
    bool UpnpAllowed() const { return !config_.harness || !config_.upnp_url.empty(); }

    std::string Port() const { return "UDP " + std::to_string(config_.port); }

    void Reset() {
        if (socket_ != kNoSocket) CloseSocket(socket_);
        socket_ = kNoSocket;
        if (have_igd_) FreeUPNPUrls(&urls_);
        have_igd_ = false;
    }

    // PCP and NAT-PMP: a UDP socket connected to the router, so only it
    // answers, and its own address as the router sees it, which PCP sends
    bool OpenGatewaySocket(std::string& error) {
        if (socket_ != kNoSocket) return true;
        uint16_t port = kGatewayPort;
        if (!config_.gateway.empty()) {
            const auto endpoint = online::ParseEndpoint(config_.gateway, kGatewayPort);
            if (!endpoint) {
                error = "liveless_gateway '" + config_.gateway + "' isn't an address (host or host:port)";
                return false;
            }
            const auto found = net::ResolveIPv4(endpoint->host);
            if (found.empty()) {
                error = "no IPv4 address for liveless_gateway " + endpoint->host;
                return false;
            }
            gateway_ = found.front();
            port = endpoint->port;
        } else {
            gateway_ = net::DefaultGateway();
            if (!gateway_) {
                error = "no router found (this PC has no default gateway)";
                return false;
            }
        }
        where_ = Ipv4Text(gateway_) + ":" + std::to_string(port);
        socket_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(port);
        to.sin_addr.s_addr = gateway_;
        sockaddr_in local{};
        socklen_t length = sizeof(local);
        if (socket_ == kNoSocket || connect(socket_, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != 0 ||
            getsockname(socket_, reinterpret_cast<sockaddr*>(&local), &length) != 0) {
            error = "can't reach the router at " + where_ + " (error " + std::to_string(net::LastSocketError()) +
                    ")";
            Reset();
            return false;
        }
        client_ipv4_ = local.sin_addr.s_addr;
        return true;
    }

    void Send(const uint8_t* data, size_t size) {
        send(socket_, reinterpret_cast<const char*>(data), static_cast<int>(size), 0);
    }

    // A datagram from the router within `wait`: its size, 0 for none, -1
    // when nothing listens there (an ICMP port unreachable from an earlier
    // send) or the socket failed.
    int Receive(uint8_t* buffer, size_t size, std::chrono::milliseconds wait) {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(socket_, &readable);
        // tv_usec is a long, but an int on macOS
        timeval timeout{0, static_cast<decltype(timeval::tv_usec)>(wait.count() * 1000)};
#ifdef _WIN32
        const int ready = select(0, &readable, nullptr, nullptr, &timeout);
#else
        const int ready = select(socket_ + 1, &readable, nullptr, nullptr, &timeout);
#endif
        if (ready <= 0) return 0;
        const int received =
            static_cast<int>(recv(socket_, reinterpret_cast<char*>(buffer), static_cast<int>(size), 0));
        if (received >= 0) return received;
#ifdef _WIN32
        // longer than any reply band3 reads: cut short, and read as one
        if (WSAGetLastError() == WSAEMSGSIZE) return static_cast<int>(size);
#endif
        return -1;
    }

    // Sends `request` until a reply `wanted` takes comes, resending on
    // kResends' schedule. kStopped only when `stoppable`: the delete runs
    // after Stop.
    Answer Ask(const uint8_t* request, size_t size, const std::function<bool(const Reply&)>& wanted, Reply& reply,
               Clock::duration give_up, bool stoppable = true) {
        const auto start = Clock::now();
        size_t resent = 0;
        Send(request, size);
        for (;;) {
            if (stoppable && Stopping()) return Answer::kStopped;
            const auto elapsed = Clock::now() - start;
            if (elapsed >= give_up) return Answer::kSilent;
            if (resent < std::size(kResends) && elapsed >= kResends[resent]) {
                Send(request, size);
                resent++;
            }
            uint8_t buffer[128];
            const int received = Receive(buffer, sizeof(buffer), kSlice);
            if (received < 0) return Answer::kSilent;
            if (received == 0) continue;
            reply = ParseReply(buffer, static_cast<size_t>(received));
            if (wanted(reply)) return Answer::kReply;
        }
    }

    Answer AskPcp(uint32_t lifetime, Reply& reply, Clock::duration give_up, bool stoppable = true) {
        const auto request = EncodePcpMap(nonce_, client_ipv4_, config_.port, lifetime);
        return Ask(request.data(), request.size(), [&](const Reply& r) {
            // a failure may not carry the nonce back
            return r.kind == Reply::Kind::kUnsupportedVersion ||
                   (r.kind == Reply::Kind::kPcpMap && (r.result != 0 || r.nonce == nonce_));
        }, reply, give_up, stoppable);
    }

    Answer AskNatPmpMap(uint32_t lifetime, Reply& reply, Clock::duration give_up, bool stoppable = true) {
        // RFC 6886: a delete asks for external port 0
        const auto request = EncodeNatPmpMap(config_.port, lifetime ? config_.port : 0, lifetime);
        return Ask(request.data(), request.size(), [](const Reply& r) {
            return r.kind == Reply::Kind::kUnsupportedVersion || r.kind == Reply::Kind::kNatPmpMap;
        }, reply, give_up, stoppable);
    }

    // NAT-PMP's external address (opcode 0): the router's public address,
    // nothing mapped. The socket stays open for a mapping to follow.
    Answer AskNatPmpExternal(Reply& reply) {
        const auto request = EncodeNatPmpExternalAddress();
        return Ask(request.data(), request.size(), [](const Reply& r) {
            return r.kind == Reply::Kind::kUnsupportedVersion || r.kind == Reply::Kind::kNatPmpExternalAddress;
        }, reply, kGiveUp);
    }

    // At start: the router's address by NAT-PMP, or 0 and why not.
    uint32_t AskNatPmpAddress(std::string& error) {
        if (!OpenGatewaySocket(error)) return 0;
        Log("port mapping: asking the router at " + where_ + " its public address by NAT-PMP (nothing mapped)");
        Reply reply;
        const Answer answer = AskNatPmpExternal(reply);
        if (answer == Answer::kStopped) return 0;
        if (answer == Answer::kSilent) {
            error = "no answer to NAT-PMP from the router at " + where_;
            return 0;
        }
        if (reply.kind == Reply::Kind::kUnsupportedVersion) {
            error = "the router at " + where_ +
                    " doesn't speak NAT-PMP, and PCP can't say the address without opening the port";
            return 0;
        }
        if (reply.result != 0) {
            error = "the router at " + where_ + " said " + NatPmpResultText(reply.result);
            return 0;
        }
        return reply.external_ipv4;
    }

    // PCP, then NAT-PMP if the router says it doesn't speak PCP
    bool MapWithGateway(Mapping& mapping, std::string& error) {
        if (!OpenGatewaySocket(error)) return false;
        context_->trying(Method::kPcp);
        mapping.method = Method::kPcp;
        Log("port mapping: asking the router at " + where_ + " for " + Port() + " by PCP");
        Reply reply;
        Answer answer = AskPcp(kLifetime, reply, kGiveUp);
        if (answer == Answer::kStopped) return false;
        if (answer == Answer::kSilent) {
            error = "no answer to PCP or NAT-PMP from the router at " + where_;
            return false;
        }
        if (reply.kind == Reply::Kind::kPcpMap) {
            if (reply.result != 0) {
                error = "the router at " + where_ + " said " + PcpResultText(reply.result);
                return false;
            }
            return Granted(Method::kPcp, reply.external_port, reply.external_ipv4, reply.lifetime_s, mapping,
                           error);
        }

        context_->trying(Method::kNatPmp);
        mapping.method = Method::kNatPmp;
        Log("port mapping: the router at " + where_ + " doesn't speak PCP; asking by NAT-PMP");
        answer = AskNatPmpExternal(reply);
        if (answer == Answer::kStopped) return false;
        if (answer == Answer::kSilent) {
            error = "no answer to NAT-PMP from the router at " + where_;
            return false;
        }
        if (reply.kind == Reply::Kind::kUnsupportedVersion) {
            error = "the router at " + where_ + " speaks neither PCP nor NAT-PMP";
            return false;
        }
        if (reply.result != 0) {
            error = "the router at " + where_ + " said " + NatPmpResultText(reply.result);
            return false;
        }
        const uint32_t external = reply.external_ipv4;
        answer = AskNatPmpMap(kLifetime, reply, kGiveUp);
        if (answer == Answer::kStopped) return false;
        if (answer == Answer::kSilent || reply.kind != Reply::Kind::kNatPmpMap) {
            error = "no answer to NAT-PMP's mapping from the router at " + where_;
            return false;
        }
        if (reply.result != 0) {
            error = "the router at " + where_ + " said " + NatPmpResultText(reply.result);
            return false;
        }
        return Granted(Method::kNatPmp, reply.external_port, external, reply.lifetime_s, mapping, error);
    }

    // The UPnP router's control URL: straight from liveless_upnp_url's
    // description, or found by SSDP discovery on the local network.
    bool OpenUpnp(std::string& error) {
        if (have_igd_) return true;
        if (!config_.upnp_url.empty()) {
            // straight to the description, as a router's SSDP answer would point
            Log("port mapping: asking the UPnP router at " + config_.upnp_url);
            if (UPNP_GetIGDFromUrl(config_.upnp_url.c_str(), &urls_, &data_, lan_, sizeof(lan_)) != 1) {
                error = "no UPnP router description at " + config_.upnp_url;
                return false;
            }
            have_igd_ = true;
        } else {
            Log("port mapping: looking for a UPnP router");
            int discover_error = 0;
            UPNPDev* devices =
                upnpDiscover(kDiscoverMs, nullptr, nullptr, UPNP_LOCAL_PORT_ANY, 0, 2, &discover_error);
            if (!devices) {
                error = "no UPnP router answered";
                return false;
            }
            char wan[64] = {};
            const int found = UPNP_GetValidIGD(devices, &urls_, &data_, lan_, sizeof(lan_), wan, sizeof(wan));
            freeUPNPDevlist(devices);
            if (found == UPNP_NO_IGD) {
                error = "no UPnP internet gateway answered";
                return false;
            }
            have_igd_ = true;
            if (found == UPNP_DISCONNECTED_IGD) {
                error = "the UPnP router isn't connected to the internet";
                return false;
            }
            if (found == UPNP_UNKNOWN_DEVICE) {
                error = "no UPnP internet gateway answered, only other UPnP devices";
                return false;
            }
        }
        if (!urls_.controlURL || !urls_.controlURL[0] || !data_.first.servicetype[0]) {
            error = "the UPnP router has no WANIPConnection to map ports with";
            return false;
        }
        return true;
    }

    // UPnP's GetExternalIPAddress, which maps nothing; 0 if it didn't say
    uint32_t UpnpExternalAddress() {
        char external_text[40] = {};
        uint32_t external = 0;
        if (UPNP_GetExternalIPAddress(urls_.controlURL, data_.first.servicetype, external_text) !=
                UPNPCOMMAND_SUCCESS ||
            inet_pton(AF_INET, external_text, &external) != 1) {
            return 0;
        }
        return external;
    }

    bool MapWithUpnp(Mapping& mapping, std::string& error) {
        context_->trying(Method::kUpnp);
        mapping.method = Method::kUpnp;
        Log("port mapping: asking UPnP for " + Port());
        if (!OpenUpnp(error)) return false;
        if (Stopping()) return false;
        const uint32_t external = UpnpExternalAddress();
        uint32_t lease = 0;
        if (!AddUpnp(lease, error)) return false;
        return Granted(Method::kUpnp, config_.port, external, lease, mapping, error);
    }

    bool AddUpnp(uint32_t& lease, std::string& error) {
        const std::string lifetime = std::to_string(kLifetime);
        std::string holder;
        int result = AddUpnpMapping(lifetime.c_str(), holder);
        lease = kLifetime;
        if (result == kUpnpPermanentOnly) {
            Log("port mapping: the UPnP router only maps for good; asking for that, and band3 deletes it when "
                "the game leaves online or band3 closes");
            result = AddUpnpMapping("0", holder);
            lease = 0;
        }
        if (result != UPNPCOMMAND_SUCCESS) {
            const char* text = strupnperror(result);
            error = !holder.empty() ? "the UPnP router forwards " + Port() + " to " + holder + " already"
                                    : "the UPnP router refused the mapping: " + std::to_string(result) +
                                          (text ? std::string(" ") + text : std::string());
            return false;
        }
        return true;
    }

    // One AddPortMapping. A conflict with band3's own mapping to this PC is
    // one a band3 that crashed or was killed didn't delete (a router that only
    // maps for good keeps it), which some routers won't overwrite: that's
    // deleted and asked for again, once. Another PC's or another program's
    // isn't touched; `holder` then says whose it is.
    int AddUpnpMapping(const char* lifetime, std::string& holder) {
        const std::string port = std::to_string(config_.port);
        auto add = [&] {
            return UPNP_AddPortMapping(urls_.controlURL, data_.first.servicetype, port.c_str(), port.c_str(), lan_,
                                       kUpnpDescription, "UDP", nullptr, lifetime);
        };
        const int result = add();
        if (result != kUpnpConflict) return result;
        char client[16] = {}, internal_port[6] = {}, description[80] = {}, enabled[4] = {}, lease[16] = {};
        if (UPNP_GetSpecificPortMappingEntry(urls_.controlURL, data_.first.servicetype, port.c_str(), "UDP",
                                             nullptr, client, internal_port, description, enabled,
                                             lease) != UPNPCOMMAND_SUCCESS) {
            return result;
        }
        if (std::strcmp(client, lan_) != 0 || std::strcmp(description, kUpnpDescription) != 0) {
            holder = std::string(client[0] ? client : "another address") +
                     (description[0] ? " (\"" + std::string(description) + "\")" : std::string());
            return result;
        }
        Log("port mapping: the UPnP router has an old band3 mapping of " + Port() +
            " to this PC that it won't replace (error 718); deleting it and asking again");
        const int deleted =
            UPNP_DeletePortMapping(urls_.controlURL, data_.first.servicetype, port.c_str(), "UDP", nullptr);
        if (deleted != UPNPCOMMAND_SUCCESS) {
            Log("port mapping: deleting the old mapping failed (" + std::to_string(deleted) + "); asking again anyway");
        }
        return add();
    }

    // The router's answer to a mapping: only the port asked for will do, as
    // RB3Enhanced has it, since players reach the game at liveless_port
    bool Granted(Method method, uint16_t external_port, uint32_t external, uint32_t lifetime, Mapping& mapping,
                 std::string& error) {
        mapping.method = method;
        mapping.external_ipv4 = external;
        if (external_port != config_.port) {
            error = std::string(MethodLabel(method)) + " mapped it to port " + std::to_string(external_port) +
                    " outside, not " + std::to_string(config_.port);
            // let go of the mapping that's no use, without waiting to hear
            if (method == Method::kPcp) {
                const auto request = EncodePcpMap(nonce_, client_ipv4_, config_.port, 0);
                Send(request.data(), request.size());
            } else if (method == Method::kNatPmp) {
                const auto request = EncodeNatPmpMap(config_.port, 0, 0);
                Send(request.data(), request.size());
            }
            return false;
        }
        mapping.lease_s = lifetime;
        return true;
    }

    Config config_;
    const Context* context_ = nullptr;
#ifdef _WIN32
    bool started_ = false;
#endif
    // PCP and NAT-PMP
    socket_t socket_ = kNoSocket;
    uint32_t gateway_ = 0;
    std::string where_;  // the router's address and port, for messages
    uint32_t client_ipv4_ = 0;
    Nonce nonce_{};
    // UPnP: the router's control URL and service, and this PC's address as it sees it
    UPNPUrls urls_{};
    IGDdatas data_{};
    char lan_[64] = {};
    bool have_igd_ = false;
};

Mapper g_mapper;

}  // namespace

void Start(const Config& config) {
    if (config.harness && config.gateway.empty() && config.upnp_url.empty()) {
        // a test run never asks the real router: only the overrides' mock
        g_mapper.Skip(config.port, "skipped under the test harness");
        REXLOG_INFO("port mapping: skipped under the test harness");
        return;
    }
    if (config.harness && config.gateway.empty()) {
        REXLOG_INFO("port mapping: PCP and NAT-PMP skipped under the test harness (no liveless_gateway)");
    }
    if (config.harness && config.upnp_url.empty()) {
        REXLOG_INFO("port mapping: UPnP skipped under the test harness (no liveless_upnp_url)");
    }
    g_mapper.Start(config.port, std::make_unique<RealRouter>(config), [](bool warn, const std::string& line) {
        if (warn) {
            REXLOG_WARN("{}", line);
        } else {
            REXLOG_INFO("{}", line);
        }
    });
}

void Stop() {
    if (!g_mapper.Stop()) REXLOG_WARN("port mapping: the router is slow to answer; leaving the mapping to lapse");
}

void SetGameOnline(bool online) { g_mapper.SetGameOnline(online); }

Status GetStatus() { return g_mapper.GetStatus(); }

uint32_t ExternalAddress() { return g_mapper.PublicAddress(); }

bool Settled() { return g_mapper.Settled(); }

}  // namespace band3::port_mapping
