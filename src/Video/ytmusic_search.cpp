// The YouTube Music lookup's network call (ytmusic.h), apart from ytmusic.cpp
// so that the request and the reading of the reply can be tested without the
// web client.

#include <optional>
#include <string>

#include "src/Net/json.h"
#include "src/Net/web_client.h"
#include "src/Video/ytmusic.h"

namespace band3::video {

namespace {

constexpr const char* kSearchUrl = "https://music.youtube.com/youtubei/v1/search?prettyPrint=false";
constexpr int kTimeoutMs = 15000;

}

YtMusicLookup SearchYtMusic(std::string_view query, int max) {
    YtMusicLookup lookup;
    const web::Reply reply = web::PostJson(kSearchUrl, YtMusicSearchBody(query), kTimeoutMs);
    if (reply.status == 0) {
        lookup.error = reply.error.empty() ? "no reply from YouTube Music" : reply.error;
        return lookup;
    }
    if (reply.status != 200) {
        lookup.error = "YouTube Music answered " + std::to_string(reply.status);
        return lookup;
    }
    const std::optional<json::Value> root = json::Parse(reply.body);
    if (!root || !root->IsObject()) {
        lookup.error = "YouTube Music's reply wasn't JSON";
        return lookup;
    }
    lookup.videos = ParseYtMusicSearch(reply.body, max);
    // results that none could be read from mean the reply's shape changed; a
    // reply with no results at all is YouTube Music having nothing for the query
    if (lookup.videos.empty() &&
        reply.body.find("musicResponsiveListItemRenderer") != std::string::npos) {
        lookup.error = "YouTube Music's reply wasn't in the shape expected";
        return lookup;
    }
    if (!YtMusicVideosUsable(lookup.videos)) {
        lookup.videos.clear();
        lookup.error = "YouTube Music's reply wasn't in the shape expected";
        return lookup;
    }
    lookup.ran = true;
    return lookup;
}

}
