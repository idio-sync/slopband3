// Checks when band3 asks the router what (src/Net/port_mapping_lifecycle.cpp):
// the public address alone at start, the port mapped only while the game is
// online, deleted when it leaves and at Stop, mapped again online, and the
// Rooms port check's wait for it (Settled). Against a fake router that
// records what it was asked, on the Mapper's own thread.

#include <doctest/doctest.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "src/Net/port_mapping_lifecycle.h"

using namespace band3::port_mapping;
using namespace std::chrono_literals;

namespace {

constexpr uint32_t kPublic = 0x057100CB;   // 203.0.113.5
constexpr uint32_t kPrivate = 0x0101A8C0;  // 192.168.1.1
constexpr uint16_t kPort = 9103;

// What the fake was asked, and what it answers, shared with the test, which
// keeps it after the Mapper's thread (which owns the fake) is gone.
struct Script {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::string> calls;  // "learn", "map", "renew", "delete"
    // LearnAddress's answer: the address, or 0 with this error
    uint32_t address = kPublic;
    std::string address_error = "no answer to NAT-PMP from the router at 127.0.0.1:5451";
    // Map's: mapped or not, the address and lease it says
    bool map_ok = true;
    uint32_t map_address = kPublic;
    uint32_t lease_s = 3600;
    bool renew_ok = true;
    bool delete_ok = true;
    // Map waits until this is false (or Stop), as a slow router would
    bool hold_map = false;

    void Note(const std::string& call) {
        std::lock_guard<std::mutex> lock(mutex);
        calls.push_back(call);
        changed.notify_all();
    }
    std::vector<std::string> Calls() {
        std::lock_guard<std::mutex> lock(mutex);
        return calls;
    }
    size_t Count(const std::string& call) {
        std::lock_guard<std::mutex> lock(mutex);
        return static_cast<size_t>(std::count(calls.begin(), calls.end(), call));
    }
    void Release() {
        std::lock_guard<std::mutex> lock(mutex);
        hold_map = false;
        changed.notify_all();
    }
};

class FakeRouter : public Router {
public:
    explicit FakeRouter(std::shared_ptr<Script> script) : script_(std::move(script)) {}

    uint32_t LearnAddress(const Context& context, Method& method, std::string& error) override {
        script_->Note("learn");
        context.trying(Method::kNatPmp);
        method = Method::kNatPmp;
        std::lock_guard<std::mutex> lock(script_->mutex);
        if (!script_->address) error = script_->address_error;
        return script_->address;
    }

    bool Map(const Context& context, Mapping& mapping, std::string& error) override {
        script_->Note("map");
        context.trying(Method::kPcp);
        mapping.method = Method::kPcp;
        {
            std::unique_lock<std::mutex> lock(script_->mutex);
            while (script_->hold_map && !context.stopping()) script_->changed.wait_for(lock, 10ms);
        }
        if (context.stopping()) return false;
        std::lock_guard<std::mutex> lock(script_->mutex);
        if (!script_->map_ok) {
            error = "the router at 127.0.0.1:5451 said PCP error 2 (not authorized)";
            return false;
        }
        mapping.external_ipv4 = script_->map_address;
        mapping.lease_s = script_->lease_s;
        return true;
    }

    bool Renew(const Context&, Mapping&, std::string& error) override {
        script_->Note("renew");
        std::lock_guard<std::mutex> lock(script_->mutex);
        if (!script_->renew_ok) error = "no answer from the router at 127.0.0.1:5451";
        return script_->renew_ok;
    }

    bool Delete(const Context&, const Mapping&) override {
        script_->Note("delete");
        std::lock_guard<std::mutex> lock(script_->mutex);
        return script_->delete_ok;
    }

private:
    std::shared_ptr<Script> script_;
};

// Short enough to test: leaving online takes 100 ms, the port check waits
// up to 300 ms, and a 1 s lease renews at 200 ms.
Timing FastTiming() {
    Timing timing;
    timing.leave_grace = 100ms;
    timing.settle_cap = 300ms;
    timing.min_renew = 200ms;
    timing.stop_wait = 2000ms;
    return timing;
}

struct Fixture {
    std::shared_ptr<Script> script = std::make_shared<Script>();
    std::vector<std::string> log;
    std::mutex log_mutex;
    Mapper mapper;

    void Start(Timing timing = FastTiming()) {
        mapper.Start(kPort, std::make_unique<FakeRouter>(script), [this](bool, const std::string& line) {
            std::lock_guard<std::mutex> lock(log_mutex);
            log.push_back(line);
        }, timing);
    }

    bool Logged(const std::string& text) {
        std::lock_guard<std::mutex> lock(log_mutex);
        for (const auto& line : log) {
            if (line.find(text) != std::string::npos) return true;
        }
        return false;
    }

    // the status once `state` is reached, failing after 3 s
    Status WaitFor(State state) {
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        Status status = mapper.GetStatus();
        while (status.state != state && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(5ms);
            status = mapper.GetStatus();
        }
        INFO("waiting for ", StateName(state), ", at ", StateName(status.state));
        CHECK(status.state == state);
        return status;
    }

    ~Fixture() { mapper.Stop(); }
};

}  // namespace

TEST_CASE("at start only the address is asked, and the port stays closed until the game goes online") {
    Fixture f;
    f.Start();
    const Status status = f.WaitFor(State::kWaiting);
    CHECK(status.method == Method::kNatPmp);
    CHECK(status.external_ipv4 == kPublic);
    CHECK(status.port == kPort);
    CHECK(status.lease_s == 0);
    CHECK(status.error.empty());
    // the address players are told, known before the game is online
    CHECK(f.mapper.PublicAddress() == kPublic);
    std::this_thread::sleep_for(150ms);
    CHECK(f.script->Calls() == std::vector<std::string>{"learn"});
    CHECK(f.Logged("port mapping: the router's public address is 203.0.113.5 (asked by NAT-PMP); UDP 9103 "
                   "stays closed until the game goes online"));
    // offline, there's no mapping for the port check to wait for
    CHECK(f.mapper.Settled());
}

TEST_CASE("the game going online maps the port; leaving deletes it; going online again maps it again") {
    Fixture f;
    f.Start();
    f.WaitFor(State::kWaiting);
    f.mapper.SetGameOnline(true);
    Status status = f.WaitFor(State::kMapped);
    CHECK(status.method == Method::kPcp);
    CHECK(status.lease_s == 3600);
    CHECK(f.Logged("port mapping: UDP 9103 mapped by PCP, public address 203.0.113.5, for 3600 s"));

    f.mapper.SetGameOnline(false);
    status = f.WaitFor(State::kRemoved);
    CHECK(status.lease_s == 0);
    CHECK(f.Logged("port mapping: the game left online; deleting the mapping of UDP 9103"));
    CHECK(f.Logged("port mapping: UDP 9103 unmapped (PCP)"));
    // the address stays known, for Discord's joins from the menus
    CHECK(status.external_ipv4 == kPublic);
    CHECK(f.mapper.PublicAddress() == kPublic);
    CHECK(f.script->Calls() == std::vector<std::string>{"learn", "map", "delete"});

    f.mapper.SetGameOnline(true);
    f.WaitFor(State::kMapped);
    CHECK(f.script->Calls() == std::vector<std::string>{"learn", "map", "delete", "map"});

    // band3 closing deletes it as well
    CHECK(f.mapper.Stop());
    CHECK(f.script->Calls() == std::vector<std::string>{"learn", "map", "delete", "map", "delete"});
    CHECK(f.mapper.GetStatus().state == State::kOff);
}

TEST_CASE("a join closing the game's socket and opening it again keeps the mapping") {
    Fixture f;
    f.Start();
    f.WaitFor(State::kWaiting);
    f.mapper.SetGameOnline(true);
    f.WaitFor(State::kMapped);
    f.mapper.SetGameOnline(false);
    std::this_thread::sleep_for(30ms);  // under leave_grace
    f.mapper.SetGameOnline(true);
    std::this_thread::sleep_for(250ms);
    CHECK(f.mapper.GetStatus().state == State::kMapped);
    CHECK(f.script->Count("delete") == 0);
    CHECK(f.script->Count("map") == 1);
}

TEST_CASE("Stop with the game online deletes the mapping; offline it deletes nothing") {
    SUBCASE("online") {
        Fixture f;
        f.Start();
        f.WaitFor(State::kWaiting);
        f.mapper.SetGameOnline(true);
        f.WaitFor(State::kMapped);
        CHECK(f.mapper.Stop());
        CHECK(f.script->Calls() == std::vector<std::string>{"learn", "map", "delete"});
    }
    SUBCASE("offline") {
        Fixture f;
        f.Start();
        f.WaitFor(State::kWaiting);
        CHECK(f.mapper.Stop());
        CHECK(f.script->Calls() == std::vector<std::string>{"learn"});
        CHECK(f.mapper.GetStatus().state == State::kOff);
    }
    SUBCASE("left online") {
        Fixture f;
        f.Start();
        f.WaitFor(State::kWaiting);
        f.mapper.SetGameOnline(true);
        f.WaitFor(State::kMapped);
        f.mapper.SetGameOnline(false);
        f.WaitFor(State::kRemoved);
        CHECK(f.mapper.Stop());
        // deleted once, as the game left
        CHECK(f.script->Count("delete") == 1);
    }
}

TEST_CASE("a mapping that fails is failed while online, and asked again next time online") {
    Fixture f;
    f.script->map_ok = false;
    f.Start();
    f.WaitFor(State::kWaiting);
    f.mapper.SetGameOnline(true);
    Status status = f.WaitFor(State::kFailed);
    CHECK(status.error.find("not authorized") != std::string::npos);
    CHECK(status.method == Method::kPcp);
    CHECK(f.Logged("port mapping: UDP 9103 not mapped: "));
    // failed is done with: the port check can go (and finds it closed)
    CHECK(f.mapper.Settled());

    f.mapper.SetGameOnline(false);
    status = f.WaitFor(State::kWaiting);
    CHECK(status.error.empty());
    CHECK(f.script->Count("delete") == 0);

    f.script->map_ok = true;
    f.mapper.SetGameOnline(true);
    f.WaitFor(State::kMapped);
    CHECK(f.script->Count("map") == 2);
}

TEST_CASE("an address the router won't say at start is learned from the mapping, and kept") {
    Fixture f;
    f.script->address = 0;
    f.Start();
    Status status = f.WaitFor(State::kWaiting);
    CHECK(status.external_ipv4 == 0);
    CHECK(status.error == "no answer to NAT-PMP from the router at 127.0.0.1:5451");
    CHECK(f.mapper.PublicAddress() == 0);
    CHECK(f.Logged("port mapping: the router didn't say its public address (no answer to NAT-PMP"));

    f.mapper.SetGameOnline(true);
    f.WaitFor(State::kMapped);
    CHECK(f.mapper.PublicAddress() == kPublic);
    f.mapper.SetGameOnline(false);
    status = f.WaitFor(State::kRemoved);
    CHECK(status.external_ipv4 == kPublic);
    CHECK(status.error.empty());
    CHECK(f.mapper.PublicAddress() == kPublic);
}

TEST_CASE("a private address is shown, but not handed to players") {
    Fixture f;
    f.script->address = kPrivate;
    f.Start();
    const Status status = f.WaitFor(State::kWaiting);
    CHECK(status.external_ipv4 == kPrivate);
    CHECK(f.mapper.PublicAddress() == 0);
    CHECK(f.Logged("is a private one (is it behind another router?)"));
}

TEST_CASE("the port check waits for the mapping, at most settle_cap") {
    Fixture f;
    f.script->hold_map = true;
    f.Start();
    f.WaitFor(State::kWaiting);
    CHECK(f.mapper.Settled());
    const auto online = std::chrono::steady_clock::now();
    f.mapper.SetGameOnline(true);
    // online, before the thread has even started asking
    CHECK_FALSE(f.mapper.Settled(online + 1ms));
    f.WaitFor(State::kSearching);
    CHECK_FALSE(f.mapper.Settled(online + 100ms));
    // a router that takes too long: the check goes anyway
    CHECK(f.mapper.Settled(online + 400ms));
    f.script->Release();
    f.WaitFor(State::kMapped);
    CHECK(f.mapper.Settled(online + 1ms));
}

TEST_CASE("the mapping is renewed at half its lease, and asked again if renewing fails") {
    Fixture f;
    f.script->lease_s = 1;  // renewed after min_renew, 200 ms
    f.Start();
    f.WaitFor(State::kWaiting);
    f.mapper.SetGameOnline(true);
    f.WaitFor(State::kMapped);
    std::this_thread::sleep_for(800ms);
    CHECK(f.script->Count("renew") >= 1);
    CHECK(f.Logged("port mapping: UDP 9103 renewed by PCP for 1 s"));

    f.script->renew_ok = false;
    const size_t maps = f.script->Count("map");
    std::this_thread::sleep_for(800ms);
    CHECK(f.script->Count("map") > maps);
    CHECK(f.Logged("port mapping: renewing UDP 9103 failed (no answer from the router at 127.0.0.1:5451); "
                   "asking again"));
    CHECK(f.mapper.GetStatus().state == State::kMapped);
}

TEST_CASE("a router that doesn't confirm the delete is warned of, and the mapping lapses") {
    Fixture f;
    f.script->delete_ok = false;
    f.Start();
    f.WaitFor(State::kWaiting);
    f.mapper.SetGameOnline(true);
    f.WaitFor(State::kMapped);
    f.mapper.SetGameOnline(false);
    f.WaitFor(State::kRemoved);
    CHECK(f.Logged("port mapping: the router didn't confirm deleting UDP 9103; it lapses within 3600 s"));
}

TEST_CASE("skipped, nothing runs: off, and the check needn't wait") {
    Mapper mapper;
    mapper.Skip(kPort, "skipped under the test harness");
    mapper.SetGameOnline(true);
    const Status status = mapper.GetStatus();
    CHECK(status.state == State::kOff);
    CHECK(status.error == "skipped under the test harness");
    CHECK(status.port == kPort);
    CHECK(mapper.Settled());
    CHECK(mapper.PublicAddress() == 0);
    CHECK(mapper.Stop());
}

TEST_CASE("Stop during a slow mapping gives up without deleting") {
    Fixture f;
    f.script->hold_map = true;
    f.Start();
    f.WaitFor(State::kWaiting);
    f.mapper.SetGameOnline(true);
    f.WaitFor(State::kSearching);
    CHECK(f.mapper.Stop());
    CHECK(f.script->Count("delete") == 0);
    CHECK(f.mapper.GetStatus().state == State::kOff);
}
