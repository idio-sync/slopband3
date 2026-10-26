#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

// Scrobbling: the songs played told to Last.fm (lastfm_enabled) and
// ListenBrainz (listenbrainz_enabled), as "now playing" when a song starts and
// as a listen when it ends, if it was played long enough (ShouldScrobble in
// scrobble_protocol.h). All the HTTP runs on a background thread; the game
// thread only hands songs over. Listens that couldn't be sent are kept, in
// memory, and sent with the next.
//
// Last.fm needs the player's permission once: the settings' Last.fm account
// row signs in (scrobble_account.h), or with no lastfm_session at the start,
// band3 opens Last.fm's page in the browser, waits for the player to allow it,
// and saves the session it gets to band3.toml.

namespace band3::scrobble {

// the Last.fm API account calls are signed with
struct LastfmApp {
    std::string key;
    std::string secret;
    bool empty() const { return key.empty() || secret.empty(); }
};

// lastfm_api_key and lastfm_api_secret when both are given, else the one band3
// was built with (BAND3_LASTFM_API_KEY); empty when there's neither
LastfmApp ChooseLastfmApp(std::string_view key, std::string_view secret);
bool BuiltWithLastfmApp();
// the one a sign-in now must use: the running scrobbler's, as a session is for
// one API account, else the settings' as they are now
LastfmApp SignInApp();

// a session from the settings (signed in, or "" signed out), for the running
// scrobbler to use from now on; the settings save it
void SetLastfmSession(const std::string& session);

// starts the worker when either is turned on; `config_path` is band3.toml,
// where a new Last.fm session is saved
void Start(const std::filesystem::path& config_path);

// sends what's waiting (briefly) and stops the worker; safe to call more than once
void Stop();

// true once Start() has launched the worker
bool Enabled();

// from the game thread (rb3e_events.cpp): a song starting ends the one before
void SongStarted(const std::string& title, const std::string& artist, int32_t length_ms);
void SongEnded();

}
