// Checks the YouTube Music lookup's request and the reading of its reply
// (src/Video/ytmusic.cpp), over a reply saved from the real thing.

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "src/Net/json.h"
#include "src/Video/ytmusic.h"

using namespace band3::video;

namespace {

// tests/data/ytmusic_search_take_on_me.json: YouTube Music's videos search for
// "a-ha Take On Me", saved 2026-11-09 (the first result is the band's music video)
std::string SavedReply() {
    const std::filesystem::path path =
        std::filesystem::path(BAND3_ROOT_DIR) / "tests" / "data" / "ytmusic_search_take_on_me.json";
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

}

TEST_CASE("the request asks for videos only, for the query as given") {
    const std::string body = YtMusicSearchBody("a-ha Take On Me");
    const auto parsed = band3::json::Parse(body);
    REQUIRE(parsed);
    CHECK((*parsed)["query"].Text() == "a-ha Take On Me");
    CHECK((*parsed)["params"].Text() == "EgWKAQIQAWoMEA4QChADEAQQCRAF");
    CHECK((*parsed)["context"]["client"]["clientName"].Text() == "WEB_REMIX");
    CHECK((*parsed)["context"]["client"]["clientVersion"].Text().rfind("1.", 0) == 0);
}

TEST_CASE("a query with quotes and backslashes stays one JSON string") {
    const std::string query = "Say \"Hi\" \\ Tab\there";
    const std::string body = YtMusicSearchBody(query);
    CHECK(body.find("Say \\\"Hi\\\" \\\\ Tab\\there") != std::string::npos);
    const auto parsed = band3::json::Parse(body);
    REQUIRE(parsed);
    CHECK((*parsed)["query"].Text() == query);
}

TEST_CASE("a saved search reply gives its videos with their IDs, artists and types") {
    const std::string reply = SavedReply();
    REQUIRE(!reply.empty());
    const std::vector<YtMusicVideo> videos = ParseYtMusicSearch(reply, 10);
    REQUIRE(videos.size() == 10);
    CHECK(videos[0].id == "djV11Xbc914");
    CHECK(videos[0].title == "Take On Me");
    CHECK(videos[0].type == "MUSIC_VIDEO_TYPE_OMV");
    CHECK(videos[0].type == kYtMusicOfficial);
    REQUIRE(videos[0].artists.size() == 1);
    CHECK(videos[0].artists[0] == "a-ha");
    // a fan's upload is told apart from it
    CHECK(videos[1].id == "3zoGr0b2ys0");
    CHECK(videos[1].type == "MUSIC_VIDEO_TYPE_UGC");
    for (const YtMusicVideo& v : videos) {
        CHECK(!v.id.empty());
        CHECK(!v.title.empty());
        CHECK(!v.type.empty());
    }
}

TEST_CASE("only as many videos as asked for are read") {
    const std::string reply = SavedReply();
    CHECK(ParseYtMusicSearch(reply, 3).size() == 3);
    CHECK(ParseYtMusicSearch(reply, 0).empty());
    CHECK(ParseYtMusicSearch(reply, 1000).size() >= 10);
    // a song's lookup reads all of a reply's
    CHECK(ParseYtMusicSearch(reply, kYtMusicResults).size() == ParseYtMusicSearch(reply, 1000).size());
}

TEST_CASE("an empty, broken or differently shaped reply gives no videos") {
    CHECK(ParseYtMusicSearch("", 10).empty());
    CHECK(ParseYtMusicSearch("not json", 10).empty());
    CHECK(ParseYtMusicSearch("{", 10).empty());
    CHECK(ParseYtMusicSearch("[]", 10).empty());
    CHECK(ParseYtMusicSearch("{}", 10).empty());
    CHECK(ParseYtMusicSearch(R"({"contents":{"tabbedSearchResultsRenderer":{"tabs":[]}}})", 10).empty());
    CHECK(ParseYtMusicSearch(R"({"contents":{"tabbedSearchResultsRenderer":{"tabs":[{"tabRenderer":
        {"content":{"sectionListRenderer":{"contents":[{"musicShelfRenderer":{"contents":
        [{"musicResponsiveListItemRenderer":{}}, 5, null]}}]}}}}]}}})", 10).empty());
    // half a reply
    const std::string reply = SavedReply();
    CHECK(ParseYtMusicSearch(reply.substr(0, reply.size() / 2), 10).empty());
}

TEST_CASE("a result without a type or artist is still a video") {
    const std::string reply = R"({"contents":{"tabbedSearchResultsRenderer":{"tabs":[{"tabRenderer":
        {"content":{"sectionListRenderer":{"contents":[{"musicShelfRenderer":{"contents":
        [{"musicResponsiveListItemRenderer":{"flexColumns":[{"musicResponsiveListItemFlexColumnRenderer":
        {"text":{"runs":[{"text":"Song","navigationEndpoint":{"watchEndpoint":{"videoId":"abc"}}}]}}}]}}]}}]}}}}]}}})";
    const std::vector<YtMusicVideo> videos = ParseYtMusicSearch(reply, 10);
    REQUIRE(videos.size() == 1);
    CHECK(videos[0].id == "abc");
    CHECK(videos[0].title == "Song");
    CHECK(videos[0].type.empty());
    CHECK(videos[0].artists.empty());
}

TEST_CASE("a reply of users' uploads alone is an answer: none is official") {
    // one result, credited to a page of this type
    const auto reply = [](const std::string& page) {
        return R"({"contents":{"tabbedSearchResultsRenderer":{"tabs":[{"tabRenderer":
        {"content":{"sectionListRenderer":{"contents":[{"musicShelfRenderer":{"contents":
        [{"musicResponsiveListItemRenderer":{"flexColumns":[{"musicResponsiveListItemFlexColumnRenderer":
        {"text":{"runs":[{"text":"The Cure - Just Like Heaven","navigationEndpoint":{"watchEndpoint":{"videoId":"abc",
        "watchEndpointMusicSupportedConfigs":{"watchEndpointMusicConfig":{"musicVideoType":"MUSIC_VIDEO_TYPE_UGC"}}}}}]}}},
        {"musicResponsiveListItemFlexColumnRenderer":{"text":{"runs":[{"text":"A Fan","navigationEndpoint":
        {"browseEndpoint":{"browseEndpointContextSupportedConfigs":{"browseEndpointContextMusicConfig":
        {"pageType":")" + page + R"("}}}}},{"text":" \u2022 "},{"text":"10K views"}]}}}]}}]}}]}}}}]}}})";
    };
    const std::vector<YtMusicVideo> videos = ParseYtMusicSearch(reply("MUSIC_PAGE_TYPE_USER_CHANNEL"), 10);
    REQUIRE(videos.size() == 1);
    CHECK(videos[0].type == "MUSIC_VIDEO_TYPE_UGC");
    CHECK(videos[0].uploader == "A Fan");
    // a user's channel isn't an artist's credit
    CHECK(videos[0].artists.empty());
    CHECK(YtMusicVideosUsable(videos));
    // a credit to a kind of page not known is the reply's shape changed
    CHECK_FALSE(YtMusicVideosUsable(ParseYtMusicSearch(reply("MUSIC_PAGE_TYPE_NEW"), 10)));
}

TEST_CASE("a reply whose results lost their types or artists isn't an answer") {
    const std::string typeless = R"({"contents":{"tabbedSearchResultsRenderer":{"tabs":[{"tabRenderer":
        {"content":{"sectionListRenderer":{"contents":[{"musicShelfRenderer":{"contents":
        [{"musicResponsiveListItemRenderer":{"flexColumns":[{"musicResponsiveListItemFlexColumnRenderer":
        {"text":{"runs":[{"text":"Song","navigationEndpoint":{"watchEndpoint":{"videoId":"abc"}}}]}}}]}}]}}]}}}}]}}})";
    CHECK_FALSE(YtMusicVideosUsable(ParseYtMusicSearch(typeless, 10)));
    CHECK_FALSE(YtMusicVideosUsable({{"a", "Song", {"Artist"}, ""}}));
    CHECK_FALSE(YtMusicVideosUsable({{"a", "Song", {}, "MUSIC_VIDEO_TYPE_OMV"}}));
    // one result with both is enough
    CHECK(YtMusicVideosUsable({{"a", "Song", {}, ""}, {"b", "Song", {"Artist"}, "MUSIC_VIDEO_TYPE_UGC"}}));
    // no results at all is YouTube Music having nothing, which the caller tells apart
    CHECK(YtMusicVideosUsable({}));
    CHECK(YtMusicVideosUsable(ParseYtMusicSearch(SavedReply(), 10)));
}
