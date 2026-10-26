#include "scrobble_account.h"

#include <SDL3/SDL_misc.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "src/Net/scrobble_protocol.h"
#include "src/Net/web_client.h"
#include "src/settings.h"

namespace band3::scrobble {

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// as the scrobbler's own sign-in (scrobble.cpp): Last.fm's tokens last an hour
constexpr auto kAuthPoll = 5s;
constexpr auto kAuthWait = 10min;
constexpr int kListenBrainzTimeoutMs = 15000;

// Each sign-in and check is numbered: a thread whose number isn't the latest
// was cancelled or replaced, and leaves the state be. The threads are
// detached, so the state is never destroyed (a thread may outlive main).
struct Shared {
    std::mutex mutex;
    std::condition_variable cv;
    uint64_t sign_in_number = 0;
    LastfmSignIn sign_in;
    uint64_t check_number = 0;
    TokenCheck check;
};

Shared& Get() {
    static Shared* shared = new Shared;
    return *shared;
}

std::string Describe(const web::Reply& reply, const std::string& message) {
    if (!message.empty()) return message;
    if (reply.status == 0) return reply.error.empty() ? "no reply" : reply.error;
    return "HTTP " + std::to_string(reply.status);
}

// sets the sign-in's state if it's still `number`'s; false once it isn't
bool Update(uint64_t number, const LastfmSignIn& next) {
    Shared& shared = Get();
    std::lock_guard lock(shared.mutex);
    if (shared.sign_in_number != number) return false;
    shared.sign_in = next;
    return true;
}

// waits `wait`, or until the sign-in is cancelled or replaced; false then
bool Wait(uint64_t number, Clock::duration wait) {
    Shared& shared = Get();
    std::unique_lock lock(shared.mutex);
    return !shared.cv.wait_for(lock, wait, [&] { return shared.sign_in_number != number; });
}

// `open_browser` false under the test harness (test_port), which the page
// would only get in the way of
void RunSignIn(uint64_t number, LastfmApp app, std::string api_url, bool open_browser) {
    auto call = [&](const Params& params) {
        return web::PostForm(api_url, LastfmForm(params, app.secret), 64 * 1024);
    };
    auto fail = [&](std::string message) {
        Update(number, {.state = LastfmSignIn::State::kFailed, .message = std::move(message)});
    };

    const web::Reply token_reply = call(LastfmGetToken(app.key));
    std::string message;
    const Outcome outcome = LastfmOutcome(token_reply.status, token_reply.body, &message);
    const std::string token = outcome == Outcome::kOk ? LastfmToken(token_reply.body) : std::string();
    if (token.empty()) {
        fail("Couldn't reach Last.fm: " + Describe(token_reply, message));
        return;
    }
    const std::string url = LastfmAuthUrl(app.key, token);
    if (!Update(number, {.state = LastfmSignIn::State::kWaiting, .url = url})) return;
    if (open_browser) SDL_OpenURL(url.c_str());

    const auto deadline = Clock::now() + kAuthWait;
    while (Clock::now() < deadline) {
        if (!Wait(number, kAuthPoll)) return;
        const web::Reply reply = call(LastfmGetSession(app.key, token));
        message.clear();
        const Outcome got = LastfmOutcome(reply.status, reply.body, &message);
        if (got == Outcome::kOk) {
            const std::string session = LastfmSessionKey(reply.body);
            if (session.empty()) {
                fail("Last.fm's answer had no session in it");
                return;
            }
            Update(number, {.state = LastfmSignIn::State::kSignedIn, .session = session,
                            .user = LastfmSessionUser(reply.body)});
            return;
        }
        // not allowed yet, or Last.fm busy: ask again
        if (got != Outcome::kNotAuthorized && got != Outcome::kRetry) {
            fail("Last.fm refused: " + Describe(reply, message));
            return;
        }
    }
    fail("Band3 wasn't allowed in time. Sign in again to try once more.");
}

void RunCheck(uint64_t number, std::string token, std::string api_url) {
    while (!api_url.empty() && api_url.back() == '/') api_url.pop_back();
    const web::Reply reply =
        web::Get(api_url + "/1/validate-token", 64 * 1024, "Token " + token);
    const TokenValidity validity = ListenBrainzTokenValidity(reply.status, reply.body);
    TokenCheck result{.token = token};
    switch (validity.outcome) {
    case Outcome::kOk:
        result.state = TokenCheck::State::kValid;
        result.user = validity.user;
        break;
    case Outcome::kBadCredentials: result.state = TokenCheck::State::kInvalid; break;
    default:
        result.state = TokenCheck::State::kFailed;
        result.message = "Couldn't reach ListenBrainz: " + Describe(reply, {});
        break;
    }
    Shared& shared = Get();
    std::lock_guard lock(shared.mutex);
    if (shared.check_number == number) shared.check = std::move(result);
}

}

void StartLastfmSignIn(LastfmApp app, std::string api_url) {
    Shared& shared = Get();
    uint64_t number;
    {
        std::lock_guard lock(shared.mutex);
        number = ++shared.sign_in_number;
        shared.sign_in = {.state = LastfmSignIn::State::kStarting};
    }
    shared.cv.notify_all();
    std::thread(RunSignIn, number, std::move(app), std::move(api_url), REXCVAR_GET(test_port) == 0)
        .detach();
}

void CancelLastfmSignIn() {
    Shared& shared = Get();
    {
        std::lock_guard lock(shared.mutex);
        ++shared.sign_in_number;
        shared.sign_in = {};
    }
    shared.cv.notify_all();
}

LastfmSignIn CurrentLastfmSignIn() {
    Shared& shared = Get();
    std::lock_guard lock(shared.mutex);
    return shared.sign_in;
}

std::optional<LastfmSignIn> TakeFinishedLastfmSignIn() {
    Shared& shared = Get();
    std::lock_guard lock(shared.mutex);
    if (shared.sign_in.state != LastfmSignIn::State::kSignedIn &&
        shared.sign_in.state != LastfmSignIn::State::kFailed) {
        return std::nullopt;
    }
    LastfmSignIn done = std::move(shared.sign_in);
    shared.sign_in = {};
    ++shared.sign_in_number;
    return done;
}

void CheckListenBrainzToken(std::string token, std::string api_url) {
    Shared& shared = Get();
    uint64_t number;
    {
        std::lock_guard lock(shared.mutex);
        number = ++shared.check_number;
        shared.check = {.state = TokenCheck::State::kChecking, .token = token};
    }
    std::thread(RunCheck, number, std::move(token), std::move(api_url)).detach();
}

TokenCheck CurrentTokenCheck() {
    Shared& shared = Get();
    std::lock_guard lock(shared.mutex);
    return shared.check;
}

}
