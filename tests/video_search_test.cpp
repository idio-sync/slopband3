// Checks matching songs to their music videos' search results
// (src/Video/video_search.cpp).

#include <doctest/doctest.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "src/Video/video_job_state.h"
#include "src/Video/video_search.h"
#include "src/Video/video_suggestions.h"

using namespace band3::video;

namespace {

YtCandidate Video(std::string id, std::string title, std::string channel, double duration,
                  int64_t views = 1000000, std::string description = {}) {
    YtCandidate c;
    c.id = std::move(id);
    c.url = "https://www.youtube.com/watch?v=" + c.id;
    c.title = std::move(title);
    c.channel = std::move(channel);
    c.duration = duration;
    c.views = views;
    c.description = std::move(description);
    return c;
}

const SongInfo kPuppets{"masterofpuppets", "Master of Puppets", "Metallica", 519095};

const ScoredCandidate& Find(const std::vector<ScoredCandidate>& ranked, std::string_view id) {
    return *std::find_if(ranked.begin(), ranked.end(),
                         [&](const ScoredCandidate& s) { return s.video.id == id; });
}

}

TEST_CASE("titles are compared by their words, without case, accents or punctuation") {
    CHECK(Normalized("Metallica: Master of Puppets (Official Music Video)") ==
          "metallica master of puppets official music video");
    CHECK(Normalized("Beyonc\xC3\xA9 \xE2\x80\x93 D\xC3\xA9j\xC3\xA0 Vu") == "beyonce deja vu");
    CHECK(Normalized("Guns N' Roses - Sweet Child O' Mine") == "guns n roses sweet child o mine");
    CHECK(Normalized("AC/DC & Friends") == "ac dc and friends");
    CHECK(Normalized("  ") == "");
}

TEST_CASE("a chart's title loses what charts add to it, not what the song's called") {
    CHECK(ChartTitle("Master of Puppets (2x Bass Pedal)") == "Master of Puppets");
    CHECK(ChartTitle("Through the Fire and Flames (Rerecord)") == "Through the Fire and Flames");
    CHECK(ChartTitle("Hysteria [RB3 Version]") == "Hysteria");
    CHECK(ChartTitle("Paranoid (feat. Someone)") == "Paranoid");
    CHECK(ChartTitle("Crazy Train (Album Version)") == "Crazy Train");
    // part of the song's name
    CHECK(ChartTitle("(Don't Fear) The Reaper") == "(Don't Fear) The Reaper");
    CHECK(ChartTitle("Hey Jude (Live)") == "Hey Jude (Live)");
}

TEST_CASE("a song's search asks for its official video by its artist and title") {
    CHECK(SearchQuery(kPuppets) == "Metallica Master of Puppets official music video");
    CHECK(PlainQuery({"x", "Master of Puppets (2x Bass Pedal)", "Metallica", 0}) ==
          "Metallica Master of Puppets");
}

TEST_CASE("the official video ranks first; lyric, live, cover and art tracks don't pass") {
    const std::vector<YtCandidate> results = {
        Video("lyric", "Metallica - Master of Puppets (Lyrics)", "Lyric Vault", 515, 9000000),
        Video("offic", "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517,
              120000000),
        Video("topic", "Master of Puppets (Remastered)", "Metallica - Topic", 516, 50000000,
              "Provided to YouTube by Universal Music Group"),
        Video("live", "Metallica - Master of Puppets (Live in Seattle 1989)", "Metallica", 560),
        Video("cover", "Master of Puppets - Guitar Cover", "Shreds McGee", 480, 40000),
        Video("other", "Metallica - Enter Sandman (Official Music Video)", "Metallica", 330),
    };
    const auto ranked = Rank(kPuppets, results);
    REQUIRE(ranked.size() == results.size());
    CHECK(ranked[0].video.id == "offic");
    CHECK(CanAutoAccept(ranked[0]));
    CHECK(Find(ranked, "lyric").penalized);
    CHECK_FALSE(CanAutoAccept(Find(ranked, "lyric")));
    CHECK(Find(ranked, "topic").rejected);
    CHECK_FALSE(CanAutoAccept(Find(ranked, "topic")));
    CHECK(Find(ranked, "live").penalized);
    CHECK(Find(ranked, "cover").penalized);
    // another song by the same band isn't it
    CHECK(Find(ranked, "other").score < kPlausibleScore);
    CHECK_FALSE(Find(ranked, "lyric").note.empty());
    CHECK_FALSE(Find(ranked, "topic").note.empty());
}

TEST_CASE("a word in the chart's own title isn't held against a video") {
    const SongInfo live{"heyjudelive", "Hey Jude (Live)", "The Beatles", 420000};
    const auto s = Score(live, Video("a", "The Beatles - Hey Jude (Live at Shea)", "The Beatles", 430));
    CHECK_FALSE(s.penalized);
    const SongInfo acoustic{"x", "Layla (Acoustic)", "Eric Clapton", 280000};
    CHECK_FALSE(Score(acoustic, Video("b", "Eric Clapton - Layla (Acoustic) [Official Video]",
                                      "Eric Clapton", 290))
                    .penalized);
}

TEST_CASE("a video much shorter than the song scores less; a longer one is usual") {
    const auto right = Score(kPuppets, Video("a", "Metallica - Master of Puppets", "Metallica", 520));
    const auto longer = Score(kPuppets, Video("b", "Metallica - Master of Puppets", "Metallica", 580));
    const auto edit = Score(kPuppets, Video("c", "Metallica - Master of Puppets", "Metallica", 300));
    CHECK(longer.score > right.score - 0.01);
    CHECK(edit.score < right.score - 0.1);
    CHECK(edit.note == "219 s shorter than the song: likely another edit");
    CHECK(right.note.empty());
    // not known: no matter
    const auto unknown = Score({"x", "Master of Puppets", "Metallica", 0},
                               Video("d", "Metallica - Master of Puppets", "Metallica", 520));
    CHECK(unknown.score > 0.5);
}

TEST_CASE("what each song's search came to is saved and read back") {
    SongVideoStatuses statuses;
    SongVideoStatus& s = statuses["masterofpuppets"];
    s.end = FetchEnd::kReview;
    s.message = "nothing sure \"enough\"";
    s.when = 1791800000;
    TriedCandidate t;
    t.candidate = Score(kPuppets, Video("offic", "Metallica: Master of Puppets", "Metallica", 517.5));
    t.problem = "its sound doesn't surely match";
    SyncResult r;
    r.found = true;
    r.offset = -3.252;
    r.score = 0.81;
    r.margin = 1.2;
    t.match = r;
    s.candidates.push_back(t);
    TriedCandidate lyric;
    lyric.candidate = Score(kPuppets, Video("lyr", "Master of Puppets (Lyrics)", "X", 515));
    s.candidates.push_back(lyric);
    statuses["other"].end = FetchEnd::kNoVideo;

    const SongVideoStatuses back = ParseVideoStatuses(FormatVideoStatuses(statuses));
    REQUIRE(back.size() == 2);
    const SongVideoStatus& b = back.at("masterofpuppets");
    CHECK(b.end == FetchEnd::kReview);
    CHECK(b.message == s.message);
    CHECK(b.when == 1791800000);
    REQUIRE(b.candidates.size() == 2);
    CHECK(b.candidates[0].candidate.video.url == "https://www.youtube.com/watch?v=offic");
    CHECK(b.candidates[0].candidate.video.duration == 517.5);
    CHECK(b.candidates[0].candidate.score == doctest::Approx(t.candidate.score));
    REQUIRE(b.candidates[0].match);
    CHECK(b.candidates[0].match->offset == doctest::Approx(-3.252));
    CHECK_FALSE(b.candidates[0].match->confident);
    CHECK(b.candidates[1].candidate.penalized);
    CHECK_FALSE(b.candidates[1].match);
    CHECK(back.at("other").end == FetchEnd::kNoVideo);
    CHECK(ParseVideoStatuses("").empty());
    CHECK(ParseVideoStatuses(R"({"version": 2, "songs": {"x": {"end": "done"}}})").empty());
}

TEST_CASE("an artist's own channel or VEVO counts for it") {
    const SongInfo song{"x", "Take On Me", "a-ha", 225000};
    const auto vevo = Score(song, Video("a", "Take On Me", "ahaVEVO", 228));
    const auto own = Score(song, Video("b", "Take On Me (Official Video)", "a-ha", 228));
    const auto stranger = Score(song, Video("c", "Take On Me", "Random 80s", 228));
    CHECK(vevo.score > stranger.score);
    CHECK(own.score > stranger.score);
    CHECK(CanAutoAccept(own));
}

TEST_CASE("The Beatles: Rock Band's songs have its footage to offer, whatever their version") {
    const std::string_view beatles = "The Beatles";
    const auto bulldog = SuggestedVideoFor("tbrb_heybulldogv2", beatles);
    REQUIRE(bulldog);
    CHECK(bulldog->collection == "The Beatles: Rock Band footage");
    CHECK(bulldog->url == "https://www.youtube.com/watch?v=SC2nOdmcd_M");
    CHECK(bulldog->whole);
    // measured once (tools/video_offsets.py): near the song's start, as every upload of it
    REQUIRE(bulldog->offset);
    CHECK(std::abs(*bulldog->offset) < 0.5);
    CHECK(SuggestedVideoFor("TBRB_HeyBulldog", "the beatles")->url == bulldog->url);
    CHECK(SuggestedVideoFor("tbrb_heybulldogv13", beatles)->url == bulldog->url);
    // a medley's part: the medley's video
    const auto sun_king = SuggestedVideoFor("tbrb_sunkingv2", beatles);
    REQUIRE(sun_king);
    CHECK_FALSE(sun_king->whole);
    CHECK(sun_king->url == SuggestedVideoFor("tbrb_sunkingmeanmustardv2", beatles)->url);
    // a number that's the song's own stays
    CHECK(SuggestedVideoFor("tbrb_whenim64v2", beatles));
    CHECK_FALSE(SuggestedVideoFor("tbrb_whenim6", beatles));
    CHECK_FALSE(SuggestedVideoFor("heybulldog", beatles));
    CHECK_FALSE(SuggestedVideoFor("", beatles));
}

TEST_CASE("Green Day: Rock Band's songs have its footage, and only Green Day's") {
    const auto holiday = SuggestedVideoFor("holiday", "Green Day");
    REQUIRE(holiday);
    CHECK(holiday->collection == "Green Day: Rock Band footage");
    CHECK(holiday->url == "https://www.youtube.com/watch?v=VZgxZed7HCo");
    CHECK(holiday->whole);
    // its uploads lead in by a few seconds before the song
    REQUIRE(holiday->offset);
    CHECK(*holiday->offset == doctest::Approx(4.71).epsilon(0.01));
    // the 21st Century Breakdown songs, Rock Band DLC of their own, too;
    // not in the import measured, so synced by their sound
    const auto guns = SuggestedVideoFor("21guns", "Green Day");
    REQUIRE(guns);
    CHECK_FALSE(guns->offset);
    // another band's song of the same shortname isn't offered it
    CHECK_FALSE(SuggestedVideoFor("holiday", "Madonna"));
    CHECK_FALSE(SuggestedVideoFor("holiday", ""));
    CHECK_FALSE(SuggestedVideoFor("tbrb_heybulldog", "Green Day"));
}

namespace {

ScoredCandidate Scored(std::string id, double score, int64_t views, int max_height = 0) {
    ScoredCandidate c;
    c.video = Video(std::move(id), "x", "y", 240, views);
    c.video.max_height = max_height;
    c.score = score;
    return c;
}

}

TEST_CASE("of results about as likely, the sharpest is tried first, not a little-watched upscale") {
    // Mastodon's Blood and Thunder, as searched: the official upload's 240p,
    // the label's HD one 1080p, a fan's "4K remaster" 2160p with 233 views
    std::vector<ScoredCandidate> ranked = {
        Scored("labytsb3gfI", 0.843, 8943053, 240), Scored("TsdIO8RHMTc", 0.840, 2424234, 1080),
        Scored("TNzkzluDMvk", 0.815, 233, 2160), Scored("v-Su1YXQYek", 0.743, 7498010, 480)};
    const std::vector<size_t> ties = NearTies(ranked);
    // the fan's copy left out, and what scored well under them
    CHECK(ties == std::vector<size_t>{0, 1});
    PreferSharper(ranked, ties, 1080);
    CHECK(ranked[0].video.id == "TsdIO8RHMTc");
    CHECK(ranked[1].video.id == "labytsb3gfI");
    CHECK(ranked[2].video.id == "TNzkzluDMvk");
    CHECK(ranked[3].video.id == "v-Su1YXQYek");

    // past the height downloaded, a taller picture's no better: the likelier stays first
    std::vector<ScoredCandidate> sharp = {Scored("a", 0.9, 1000, 1080), Scored("b", 0.88, 1000, 2160)};
    PreferSharper(sharp, NearTies(sharp), 1080);
    CHECK(sharp[0].video.id == "a");
    // a size not known goes after the known ones
    std::vector<ScoredCandidate> unknown = {Scored("a", 0.9, 1000, 0), Scored("b", 0.88, 1000, 360)};
    PreferSharper(unknown, NearTies(unknown), 1080);
    CHECK(unknown[0].video.id == "b");

    // one alone, or ones that can't be taken without asking, aren't compared
    CHECK(NearTies({Scored("a", 0.9, 1000)}).empty());
    std::vector<ScoredCandidate> penalized = {Scored("a", 0.9, 1000), Scored("b", 0.89, 1000)};
    penalized[1].penalized = true;
    CHECK(NearTies(penalized).empty());
    CHECK(NearTies({Scored("a", 0.9, 1000), Scored("b", 0.8, 1000)}).empty());
}

TEST_CASE("the official video beats re-uploads of it, however their titles read") {
    // TiK ToK: a re-uploader's "Official Music Video" at 34 thousand views,
    // the artist's at 773 million
    const SongInfo tiktok{"TikTok", "Tik Tok", "Ke$ha", 206000};
    auto ranked = Rank(tiktok, {Video("edd", "Ke$ha - Tik Tok Official Music Video", "Bad Boy Edd", 277, 34036),
                                Video("own", "Ke$ha - TiK ToK (Official HD Video)", "kesha", 216, 773482679)});
    CHECK(ranked[0].video.id == "own");
    // Amber: the official video's an edit 34 s shorter than the album's; the
    // fan's has the album's sound, to the second
    const SongInfo amber{"amber", "Amber", "311", 213000};
    ranked = Rank(amber, {Video("fan", "Amber 311 Music Video", "Rachel Gerber", 209, 41648),
                          Video("own", "311 - Amber (Official Music Video)", "311", 179, 51306708)});
    CHECK(ranked[0].video.id == "own");
    CHECK(CanAutoAccept(ranked[0]));
    // a band renamed since: the channel's the new name's end
    const SongInfo earl{"x", "Goodbye Earl", "Dixie Chicks", 264000};
    ranked = Rank(earl, {Video("fan", "Dixie Chicks - Goodbye Earl Music Video 2004", "Mary Mojica", 260, 104389),
                         Video("own", "The Chicks - Goodbye Earl (Official Video)", "The Chicks", 259, 58447597)});
    CHECK(ranked[0].video.id == "own");
}

TEST_CASE("an artist's channel is told from a fan's named after them") {
    const SongInfo huey{"x", "Back in Time", "Huey Lewis and the News", 252000};
    const SongInfo florence{"x", "Kiss With A Fist", "Florence + The Machine", 131000};
    const SongInfo blondie{"x", "Heart of Glass", "Blondie", 0};
    const SongInfo gogos{"x", "We Got the Beat", "Go-Go's", 161000};
    const auto own = [](const SongInfo& song, const char* channel) {
        const auto mine = Score(song, Video("a", song.artist + " - " + song.title, channel, song.length_ms / 1000.0));
        const auto other = Score(song, Video("b", song.artist + " - " + song.title, "Someone Else", song.length_ms / 1000.0));
        return mine.score > other.score + 0.1;
    };
    CHECK(own(huey, "hueylewisofficial"));
    CHECK(own(florence, "florencemachine"));
    CHECK(own(blondie, "BlondieMusicOfficial"));
    CHECK(own(gogos, "Official GoGos"));
    CHECK_FALSE(own(blondie, "BlondieClips"));
}

TEST_CASE("someone else's take is held against a video, but not the artist's own") {
    const SongInfo picture{"x", "Take a Picture", "Filter", 362000};
    CHECK(Score(picture, Video("a", "Filter - Take A Picture (Official Music Video Parody)", "Zmusic", 459)).penalized);
    CHECK(Score(picture, Video("b", "Filter - Take A Picture (Fan-Made Music Video)", "Someone", 362)).penalized);
    // Weird Al's are parodies; the chart writes his quotes as \q
    const SongInfo amish{"x", "Amish Paradise", "\\qWeird Al\\q Yankovic", 200000};
    const auto al = Score(amish, Video("c", "\"Weird\" Al Yankovic - Amish Paradise (Parody of \"Gangsta's Paradise\") "
                                            "- Official Video", "alyankovic", 214));
    CHECK_FALSE(al.penalized);
    CHECK(CanAutoAccept(al));
    CHECK(PlainQuery(amish) == "\"Weird Al\" Yankovic Amish Paradise");
    // a show's performance is another take of the song
    const SongInfo sabotage{"x", "Sabotage", "Beastie Boys", 178000};
    CHECK(Score(sabotage, Video("d", "Beastie Boys Performs Sabotage | Letterman", "Letterman", 190)).penalized);
}

TEST_CASE("another of the artist's songs, or another artist's of the name, isn't taken") {
    // MSI's own channel, its "Music Video", watched most: not Prescription
    const SongInfo prescription{"x", "Prescription", "Mindless Self Indulgence", 160000};
    auto ranked = Rank(prescription, {Video("a", "Mindless Self Indulgence \"Never Wanted To Dance\" Music Video",
                                            "Mindless Self Indulgence", 200, 15061463)});
    CHECK_FALSE(CanAutoAccept(ranked[0]));
    CHECK(ranked[0].note == "its title isn't the song's");
    const SongInfo gump{"x", "Gump", "\\qWeird Al\\q Yankovic", 130000};
    ranked = Rank(gump, {Video("b", "Forrest Gump", "thedbdmusic", 130, 765)});
    CHECK_FALSE(CanAutoAccept(ranked[0]));
    // a subtitle in brackets needn't be in its title
    const SongInfo relax{"x", "Relax (Come Fighting)", "Frankie Goes to Hollywood", 236000};
    ranked = Rank(relax, {Video("c", "Frankie Goes To Hollywood - Relax (Official Video)", "Frankie Goes To Hollywood",
                                236, 33464299)});
    CHECK(CanAutoAccept(ranked[0]));
}

