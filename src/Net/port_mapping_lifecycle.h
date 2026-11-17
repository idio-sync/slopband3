#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include "port_mapping.h"

// When band3 asks the router what, apart from how: port_mapping.h's
// lifecycle on a thread of its own. At start it asks the router's public
// address (Router::LearnAddress), mapping nothing; the game going online
// maps the port, kept renewed; the game leaving online (its socket closed
// for Timing::leave_grace) deletes the mapping, and going online again maps
// it again; Stop deletes it too. port_mapping.cpp drives it with the real
// router (PCP, NAT-PMP, UPnP); tests/port_mapping_lifecycle_test.cpp with a
// fake. No SDK and no sockets of its own, so it's tested off Windows too.
namespace band3::port_mapping {

// The router, as Mapper asks it, on Mapper's thread.
class Router {
public:
    // what a Router has from Mapper while it works
    struct Context {
        std::function<bool()> stopping;               // Stop came: give up
        std::function<void(Method)> trying;           // asking this way now (the status says so)
        std::function<void(const std::string&)> log;  // a line for the log
    };
    struct Mapping {
        Method method = Method::kNone;
        uint32_t external_ipv4 = 0;  // network order; 0 if the router didn't say
        uint32_t lease_s = 0;        // 0: until it's deleted
    };

    virtual ~Router() = default;
    // The router's public address without mapping anything, network order;
    // 0 if no way told it, and `error` says why. `method` is the way that
    // answered, or the last tried.
    virtual uint32_t LearnAddress(const Context& context, Method& method, std::string& error) = 0;
    // Maps the port: true once it's mapped, with `mapping` what the router
    // granted; false with `error` why not (or Stop came).
    virtual bool Map(const Context& context, Mapping& mapping, std::string& error) = 0;
    // The same mapping again before its lease runs out; false if the router
    // didn't, and `error` why.
    virtual bool Renew(const Context& context, Mapping& mapping, std::string& error) = 0;
    // Lets go of the mapping, after Stop too: whether the router said it did.
    virtual bool Delete(const Context& context, const Mapping& mapping) = 0;
};

struct Timing {
    // the game's socket closed this long is the game gone offline: joining a
    // game closes it and opens it again in under a second
    std::chrono::milliseconds leave_grace{3000};
    // the most the Rooms port check waits for the mapping (Settled)
    std::chrono::milliseconds settle_cap{10000};
    // the shortest wait before renewing, whatever lease a router grants
    std::chrono::milliseconds min_renew{30000};
    // how long Stop waits for the thread: deleting the mapping, and a UPnP
    // call already under way, which miniupnpc doesn't let band3 cut short
    std::chrono::milliseconds stop_wait{3000};
};

class Mapper {
public:
    using Clock = std::chrono::steady_clock;
    // log(warn, line)
    using Log = std::function<void(bool warn, const std::string& line)>;

    Mapper() = default;
    Mapper(const Mapper&) = delete;
    Mapper& operator=(const Mapper&) = delete;
    // a thread Stop wasn't called for is let go, logging nothing more
    ~Mapper();

    // Starts the thread with `router`, which it owns from then on. Once only.
    void Start(uint16_t port, std::unique_ptr<Router> router, Log log, Timing timing = {});
    // Not starting, and why (the status's error): the harness guard.
    void Skip(uint16_t port, std::string why);
    // Deletes the mapping and ends the thread, waiting up to Timing::stop_wait;
    // false if it gave up waiting (the thread is left to finish, logging
    // nothing more).
    bool Stop();
    void SetGameOnline(bool online);
    Status GetStatus() const;
    // Status::external_ipv4 while it's a public address, else 0. Never locks.
    uint32_t PublicAddress() const;
    // port_mapping.h's Settled, at `now`.
    bool Settled(Clock::time_point now = Clock::now()) const;

    // what the thread and everyone else share; the thread holds it too, so a
    // thread Stop stopped waiting for still has it
    struct Shared;

private:
    std::shared_ptr<Shared> Get() const;

    mutable std::mutex control_;  // Start and Stop, one at a time, and shared_
    std::shared_ptr<Shared> shared_;
    // shared_'s, for PublicAddress, which doesn't lock; set once, and shared_
    // keeps it alive as long as this is
    std::atomic<Shared*> fast_{nullptr};
    std::thread thread_;
};

}  // namespace band3::port_mapping
