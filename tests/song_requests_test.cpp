// Checks Discord song requests' protocol (src/Net/song_requests_protocol.cpp):
// what band3 sends a band3-bot and makes of its answers, as
// tools/requests_bot_mock.py and the bot's PROTOCOL.md have them, and the
// RhythmVerse lookup a request's file ID goes through (rhythmverse.h).

#include <doctest/doctest.h>
#include <ostream>
#include <string>
#include <vector>
#include "src/Net/json.h"
#include "src/Net/rhythmverse.h"
#include "src/Net/song_requests_protocol.h"

using namespace band3::requests;
namespace json = band3::json;
namespace rv = band3::rhythmverse;

TEST_CASE("requests: the discovery packet") {
    const auto packet = json::Parse(DiscoveryPacket("6f1c-uuid"));
    REQUIRE(packet);
    CHECK((*packet)["band3"].Number() == 1);
    CHECK((*packet)["want"].Text() == "requests");
    CHECK((*packet)["game_id"].Text() == "6f1c-uuid");
}

TEST_CASE("requests: a bot's discovery answer") {
    const auto bot = ParseDiscoveryReply(
        R"({"band3_bot": 1, "protocol": 1, "bot_id": "b-1", "name": "Garage", "url": "http://192.168.1.20:8080/"})");
    REQUIRE(bot);
    CHECK(bot->bot_id == "b-1");
    CHECK(bot->name == "Garage");
    CHECK(bot->url == "http://192.168.1.20:8080");

    // nameless: a name to show all the same
    const auto nameless = ParseDiscoveryReply(R"({"band3_bot":1,"protocol":1,"bot_id":"x","url":"https://bot.example"})");
    REQUIRE(nameless);
    CHECK(nameless->name == "band3-bot");

    CHECK_FALSE(ParseDiscoveryReply(R"({"band3_bot":1,"protocol":2,"bot_id":"x","url":"http://a"})"));
    CHECK_FALSE(ParseDiscoveryReply(R"({"band3_bot":1,"protocol":1,"url":"http://a"})"));
    CHECK_FALSE(ParseDiscoveryReply(R"({"band3_bot":1,"protocol":1,"bot_id":"x","url":"ftp://a"})"));
    CHECK_FALSE(ParseDiscoveryReply(R"({"band3":1,"want":"requests","game_id":"g"})"));
    CHECK_FALSE(ParseDiscoveryReply("not json"));
}

TEST_CASE("requests: server addresses") {
    CHECK(NormalizeServer(" http://10.0.0.5:8080/ ") == "http://10.0.0.5:8080");
    CHECK(NormalizeServer("https://bot.example.com/base") == "https://bot.example.com/base");
    CHECK(NormalizeServer("10.0.0.5:8080").empty());
    CHECK(NormalizeServer("http://").empty());
    CHECK(NormalizeServer("http://:80").empty());
    CHECK(NormalizeServer("http://a b").empty());
}

TEST_CASE("requests: pairing") {
    const auto start_body = json::Parse(PairStartBody("game-1", "Jake \"J\""));
    REQUIRE(start_body);
    CHECK((*start_body)["game_id"].Text() == "game-1");
    CHECK((*start_body)["name"].Text() == "Jake \"J\"");

    const auto start = ParsePairStart(R"({"pair_id":"p9","code":"4821","expires_in":300})");
    REQUIRE(start);
    CHECK(start->pair_id == "p9");
    CHECK(start->code == "4821");
    CHECK(start->expires_in == 300);
    CHECK_FALSE(ParsePairStart(R"({"code":"4821"})"));

    CHECK(json::Parse(PairFinishBody("p9")).value()["pair_id"].Text() == "p9");

    CHECK(ParsePairFinish(202, R"({"state":"waiting"})").state == PairFinish::State::kWaiting);
    CHECK(ParsePairFinish(410, R"({"state":"expired"})").state == PairFinish::State::kExpired);
    const PairFinish paired =
        ParsePairFinish(200, R"({"state":"paired","token":"t0k","bot_id":"b-1","name":"Garage"})");
    CHECK(paired.state == PairFinish::State::kPaired);
    CHECK(paired.token == "t0k");
    CHECK(paired.bot_id == "b-1");
    CHECK(paired.name == "Garage");
    CHECK(ParsePairFinish(200, R"({"state":"paired"})").state == PairFinish::State::kFailed);
    const PairFinish failed = ParsePairFinish(500, "oops");
    CHECK(failed.state == PairFinish::State::kFailed);
    CHECK(failed.error == "the bot answered 500");
}

TEST_CASE("requests: a poll's answer") {
    CHECK(RequestsUrl("http://bot:8080/", 42) == "http://bot:8080/api/v1/requests?since=42");
    const auto poll = ParsePoll(R"({
        "cursor": 42,
        "requests": [
            {"id": 42, "file_id": "abc.123", "title": "Song B", "artist": "Band", "requested_by": "someone",
             "requested_at": 1763049600},
            {"id": 41, "file_id": "def", "title": "Song A", "artist": "Band"},
            {"file_id": "no-id"}
        ],
        "want_library": true,
        "want_art": ["short1", "short1", "bad/name", "short2"]
    })");
    REQUIRE(poll);
    CHECK(poll->cursor == 42);
    CHECK(poll->listed == 3);
    REQUIRE(poll->requests.size() == 2);
    CHECK(poll->requests[0].id == 41);
    CHECK(poll->requests[1].id == 42);
    CHECK(poll->requests[1].requested_by == "someone");
    CHECK(poll->requests[1].requested_at == 1763049600);
    CHECK(poll->want_library);
    CHECK(poll->want_art == std::vector<std::string>{"short1", "short2"});

    const auto empty = ParsePoll(R"({"cursor":0,"requests":[],"want_library":false,"want_art":[]})");
    REQUIRE(empty);
    CHECK(empty->requests.empty());
    CHECK_FALSE(empty->want_library);
    CHECK_FALSE(ParsePoll(R"({"cursor":0})"));
    CHECK_FALSE(ParsePoll("<html>"));
}

TEST_CASE("requests: statuses") {
    CHECK(StatusUrl("http://bot", 7) == "http://bot/api/v1/requests/7/status");
    const auto body = json::Parse(StatusBody(State::kDownloading, 100, 2000, ""));
    REQUIRE(body);
    CHECK((*body)["state"].Text() == "downloading");
    CHECK((*body)["received"].Number() == 100);
    CHECK((*body)["total"].Number() == 2000);
    CHECK((*body)["error"].Text() == "");

    for (const State s : {State::kQueued, State::kDownloading, State::kDone, State::kInLibrary, State::kHave,
                          State::kFailed, State::kNotHosted, State::kNoFolder}) {
        CHECK(StateFromName(StateName(s)) == s);
    }
    CHECK(StateName(State::kInLibrary) == "in_library");
    CHECK(StateName(State::kNotHosted) == "not_hosted");
    CHECK(StateName(State::kNoFolder) == "no_folder");
    CHECK_FALSE(StateFromName("nope"));
    CHECK_FALSE(Finished(State::kDone));
    CHECK(Finished(State::kHave));

    // a new state goes at once; downloading's progress at most every 2 s
    CHECK(ShouldSend(std::nullopt, 0, State::kQueued, 0));
    CHECK_FALSE(ShouldSend(State::kQueued, 0, State::kQueued, 100000));
    CHECK(ShouldSend(State::kQueued, 1000, State::kDownloading, 1001));
    CHECK_FALSE(ShouldSend(State::kDownloading, 1000, State::kDownloading, 2999));
    CHECK(ShouldSend(State::kDownloading, 1000, State::kDownloading, 3000));
    CHECK(ShouldSend(State::kDownloading, 1000, State::kDone, 1001));
}

TEST_CASE("requests: the library") {
    LibrarySong song;
    song.shortname = "ugc_song";
    song.song_id = 1234;
    song.title = "Caf\xC3\xA9";
    song.artist = "Band";
    song.origin = "ugc_plus";
    song.genre = "Rock";
    song.year = 1999;
    song.length_ms = 180000;
    song.vocal_parts = 3;
    song.tiers = {{"guitar", 3}, {"drum", 0}};
    const std::vector<LibrarySong> songs{song};

    const std::string hash = LibraryHash(songs);
    CHECK(hash.size() == 40);
    CHECK(hash == LibraryHash(songs));
    LibrarySong changed = song;
    changed.year = 2000;
    CHECK(hash != LibraryHash({changed}));

    const auto body = json::Parse(LibraryBody(songs, hash));
    REQUIRE(body);
    CHECK((*body)["hash"].Text() == hash);
    const json::Value& s = (*body)["songs"].Items().at(0);
    CHECK(s["shortname"].Text() == "ugc_song");
    CHECK(s["song_id"].Number() == 1234);
    CHECK(s["title"].Text() == "Caf\xC3\xA9");
    CHECK(s["origin"].Text() == "ugc_plus");
    CHECK(s["year"].Number() == 1999);
    CHECK(s["length_ms"].Number() == 180000);
    CHECK(s["vocal_parts"].Number() == 3);
    CHECK(s["tiers"]["guitar"].Number() == 3);
    CHECK(s["tiers"]["drum"].Number() == 0);

    CHECK(ArtUrl("http://bot/", "ugc_song") == "http://bot/api/v1/art/ugc_song");
    CHECK(ArtUrl("http://bot", "../etc").empty());
    CHECK(ArtUrl("http://bot", "a b").empty());
}

TEST_CASE("requests: band3_requests.json") {
    Cursor cursor;
    cursor.bot_id = "b-1";
    cursor.name = "Garage";
    cursor.since = 42;
    auto add = [&](int64_t id, std::string file_id, State state) -> Active& {
        Active& a = cursor.active.emplace_back();
        a.id = id;
        a.file_id = std::move(file_id);
        a.state = state;
        return a;
    };
    Active& first = add(41, "abc.1", State::kDownloading);
    first.title = "T";
    first.artist = "A";
    add(42, "def", State::kDone).song_id = 77;
    add(43, "ghi", State::kFailed).error = "no such file";
    const Cursor read = ParseCursor(FormatCursor(cursor));
    CHECK(read.bot_id == "b-1");
    CHECK(read.name == "Garage");
    CHECK(read.since == 42);
    REQUIRE(read.active.size() == 3);
    CHECK(read.active[0].state == State::kDownloading);
    CHECK(read.active[0].title == "T");
    CHECK(read.active[1].song_id == 77);
    CHECK(read.active[2].error == "no such file");

    CHECK(ParseCursor("").since == 0);
    CHECK(ParseCursor(R"({"since": -5, "active": [{"id": 0}, {"id": 3, "state": "bogus"}]})").active.empty());
}

TEST_CASE("requests: game IDs") {
    const uint8_t bytes[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                               0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    CHECK(FormatUuid(bytes) == "00112233-4455-4677-8899-aabbccddeeff");
}

TEST_CASE("rhythmverse: looking up a request's file ID") {
    const auto searches = rv::LookupSearches(" Never Gonna Stop ", "Rob Zombie");
    REQUIRE(searches.size() == 3);
    CHECK(searches[0].url.ends_with("/songfiles/search/live"));
    CHECK(searches[0].form.find("text=Never%20Gonna%20Stop") != std::string::npos);
    CHECK(searches[0].page_size == 100);
    CHECK(searches[1].form.find("text=Rob%20Zombie") != std::string::npos);
    // the newest uploads, which the search may not have yet
    CHECK(searches[2].url.ends_with("/songfiles/list"));
    CHECK(searches[2].form.find("sort_by%5D=release_date") != std::string::npos);

    // nothing to search for: the newest only
    CHECK(rv::LookupSearches("", " ").size() == 1);

    rv::SearchResult result;
    result.songs.emplace_back().file_id = "a.1";
    rv::Song& found = result.songs.emplace_back();
    found.file_id = "b.2";
    found.title = "Found";
    REQUIRE(rv::FindFile(result, "b.2"));
    CHECK(rv::FindFile(result, "b.2")->title == "Found");
    CHECK_FALSE(rv::FindFile(result, "c.3"));
}

TEST_CASE("rhythmverse: a request's lookup tells an upload that isn't there from no answer") {
    const std::string none = R"({"status":"success","data":{"songs":false}})";
    const std::string has = R"json({"status":"success","data":{"songs":[
        {"data":{},"file":{"file_id":"a.1"}},{"data":{"title":"Found"},"file":{"file_id":"b.2"}}]}})json";
    const std::string too_short = R"({"status":"error","error":{"message":"You need to provide a text"}})";
    size_t seen = 0;
    // the replies in turn; nullopt for none
    const auto look_up = [&](std::vector<std::optional<std::string>> replies, size_t asks) {
        size_t asked = 0;
        seen = 0;
        const rv::Lookup lookup = rv::LookUpFile(
            "b.2", "Title", "Artist",
            [&](const rv::SearchRequest&) {
                REQUIRE(asked < replies.size());
                return replies[asked++];
            },
            [&](const std::vector<rv::Song>& songs) { seen += songs.size(); });
        CHECK(asked == asks);
        return lookup;
    };

    // found: no more is asked, and everything the reply had is passed on
    rv::Lookup lookup = look_up({none, has}, 2);
    REQUIRE(lookup.song);
    CHECK(lookup.song->title == "Found");
    CHECK(lookup.answered);
    CHECK(seen == 2);

    // every search answered, and none has it
    lookup = look_up({none, none, none}, 3);
    CHECK_FALSE(lookup.song);
    CHECK(lookup.answered);

    // no answer, at first or partway, or a page that isn't the API's
    CHECK_FALSE(look_up({std::nullopt}, 1).answered);
    CHECK_FALSE(look_up({none, std::nullopt}, 2).answered);
    CHECK_FALSE(look_up({"<html>Cloudflare</html>"}, 1).answered);

    // a title too short to search for: on to the artist's songs
    lookup = look_up({too_short, has}, 2);
    CHECK(lookup.song);
}

TEST_CASE("requests: RhythmVerse is asked again after longer and longer") {
    CHECK(LookUpAgainMs(1) == 30'000);  // the next poll
    CHECK(LookUpAgainMs(2) == 60'000);
    CHECK(LookUpAgainMs(5) == 480'000);
    CHECK(LookUpAgainMs(7) == 1'800'000);
    CHECK(LookUpAgainMs(1000) == 1'800'000);
    CHECK(LookUpAgainMs(0) == 30'000);
}
