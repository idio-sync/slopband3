#include "src/Video/ytmusic.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <optional>

#include "src/Net/json.h"

namespace band3::video {

namespace {

// ytmusicapi's filter for videos, with the spelling suggestions it asks for
constexpr const char* kVideosFilter = "EgWKAQIQAWoMEA4QChADEAQQCRAF";

std::string JsonQuoted(std::string_view s) {
    std::string out = "\"";
    for (const unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char escaped[8];
                    std::snprintf(escaped, sizeof escaped, "\\u%04x", c);
                    out += escaped;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out + "\"";
}

// ytmusicapi's client version: "1." and today's date (UTC) and ".01.00"
std::string ClientVersion() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char version[24];
    std::snprintf(version, sizeof version, "1.%04d%02d%02d.01.00", utc.tm_year + 1900,
                  utc.tm_mon + 1, utc.tm_mday);
    return version;
}

// a result's text in one of its columns, as the runs it is made of
const json::Value::Array& Runs(const json::Value& item, size_t column) {
    static const json::Value::Array none;
    const json::Value& columns = item["flexColumns"];
    if (columns.Items().size() <= column) return none;
    return columns.Items()[column]["musicResponsiveListItemFlexColumnRenderer"]["text"]["runs"]
        .Items();
}

// a result's play button has the video and its type: watchEndpoint { videoId,
// watchEndpointMusicSupportedConfigs { watchEndpointMusicConfig {
// musicVideoType } } }; its title's link has the same, as a second place to look
const json::Value& WatchEndpoint(const json::Value& item) {
    const json::Value& play =
        item["overlay"]["musicItemThumbnailOverlayRenderer"]["content"]["musicPlayButtonRenderer"]
            ["playNavigationEndpoint"]["watchEndpoint"];
    if (play["videoId"].IsString()) return play;
    const json::Value::Array& title = Runs(item, 0);
    return title.empty() ? play : title[0]["navigationEndpoint"]["watchEndpoint"];
}

bool ParseItem(const json::Value& item, YtMusicVideo& out) {
    const json::Value& watch = WatchEndpoint(item);
    out.id = watch["videoId"].Text();
    if (out.id.empty()) return false;
    out.type = watch["watchEndpointMusicSupportedConfigs"]["watchEndpointMusicConfig"]
                    ["musicVideoType"].Text();
    for (const json::Value& run : Runs(item, 0)) out.title += run["text"].Text();
    // the second column is "artist . views . length": the artists are the runs
    // that link to an artist's page (several, for a collaboration); a user's
    // upload has their channel there
    for (const json::Value& run : Runs(item, 1)) {
        const json::Value& browse = run["navigationEndpoint"]["browseEndpoint"];
        const std::string page = browse["browseEndpointContextSupportedConfigs"]
                                       ["browseEndpointContextMusicConfig"]["pageType"].Text();
        const std::string name = run["text"].Text();
        if (page == "MUSIC_PAGE_TYPE_ARTIST") {
            if (!name.empty()) out.artists.push_back(name);
        } else if (page == "MUSIC_PAGE_TYPE_USER_CHANNEL") {
            out.uploader = name;
        }
    }
    return true;
}

}

std::string YtMusicSearchBody(std::string_view query) {
    return "{\"context\":{\"client\":{\"clientName\":\"WEB_REMIX\",\"clientVersion\":\"" +
           ClientVersion() + "\"},\"user\":{}},\"query\":" + JsonQuoted(query) +
           ",\"params\":\"" + kVideosFilter + "\"}";
}

std::vector<YtMusicVideo> ParseYtMusicSearch(std::string_view reply, int max) {
    std::vector<YtMusicVideo> videos;
    const std::optional<json::Value> root = json::Parse(reply);
    if (!root || max <= 0) return videos;
    const json::Value& tabs = (*root)["contents"]["tabbedSearchResultsRenderer"]["tabs"];
    if (tabs.Items().empty()) return videos;
    const json::Value& sections =
        tabs.Items()[0]["tabRenderer"]["content"]["sectionListRenderer"]["contents"];
    for (const json::Value& section : sections.Items()) {
        for (const json::Value& entry : section["musicShelfRenderer"]["contents"].Items()) {
            YtMusicVideo video;
            if (!ParseItem(entry["musicResponsiveListItemRenderer"], video)) continue;
            videos.push_back(std::move(video));
            if (static_cast<int>(videos.size()) >= max) return videos;
        }
    }
    return videos;
}

bool YtMusicVideosUsable(const std::vector<YtMusicVideo>& videos) {
    if (videos.empty()) return true;
    bool typed = false, credited = false;
    for (const YtMusicVideo& v : videos) {
        typed = typed || !v.type.empty();
        credited = credited || !v.artists.empty() || !v.uploader.empty();
    }
    return typed && credited;
}

}
