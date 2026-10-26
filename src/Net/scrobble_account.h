#pragma once
#include <optional>
#include <string>
#include "src/Net/scrobble.h"

// The settings' scrobbling accounts (the Settings screen's Scrobbling rows):
// signing in to Last.fm, and checking a ListenBrainz token. Each runs on a
// thread of its own; the screen asks how it's going every frame. Nothing here
// writes the log: a session or token mustn't reach it, and the screen says
// what happened.

namespace band3::scrobble {

struct LastfmSignIn {
    enum class State {
        kIdle,
        // asking Last.fm for a token
        kStarting,
        // the browser is open at `url`, for the player to allow band3
        kWaiting,
        // `session` and `user` are the player's
        kSignedIn,
        // `message` says why
        kFailed,
    };
    State state = State::kIdle;
    std::string url;
    std::string session;
    std::string user;
    std::string message;
};

// signs in with `app` at `api_url` (lastfm_api_url): a token, Last.fm's page in
// the browser, then a wait for the player to allow it (up to 10 minutes). A
// sign-in already going is left for this one.
void StartLastfmSignIn(LastfmApp app, std::string api_url);
void CancelLastfmSignIn();
LastfmSignIn CurrentLastfmSignIn();
// a finished sign-in (kSignedIn or kFailed), once; it's idle again after
std::optional<LastfmSignIn> TakeFinishedLastfmSignIn();

struct TokenCheck {
    enum class State {
        kIdle,
        kChecking,
        // ListenBrainz knows `token`, as `user`'s
        kValid,
        // it doesn't
        kInvalid,
        // no answer, or one that says neither: `message`
        kFailed,
    };
    State state = State::kIdle;
    std::string token;
    std::string user;
    std::string message;
};

// asks ListenBrainz at `api_url` (listenbrainz_api_url) whose `token` is; a
// check already going is left for this one
void CheckListenBrainzToken(std::string token, std::string api_url);
TokenCheck CurrentTokenCheck();

}
