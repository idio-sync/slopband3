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
    CHECK(IsLikely(ranked[0]));
    CHECK(Find(ranked, "lyric").penalized);
    CHECK_FALSE(IsLikely(Find(ranked, "lyric")));
    CHECK(Find(ranked, "topic").rejected);
    CHECK_FALSE(IsLikely(Find(ranked, "topic")));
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
    s.candidates.back().official = true;
    TriedCandidate lyric;
    lyric.candidate = Score(kPuppets, Video("lyr", "Master of Puppets (Lyrics)", "X", 515));
    lyric.not_official = "lyric video";
    s.candidates.push_back(lyric);
    statuses["other"].end = FetchEnd::kNoVideo;
    // a verified label's strong hit stays one, read back
    const SongInfo lobster{"x", "Rock Lobster", "The B-52's", 303375};
    TriedCandidate rhino;
    rhino.candidate.video = Video("n4QSYx4wVQg", "The B-52's - Rock Lobster (Official Music Video)", "RHINO", 290);
    rhino.candidate.video.verified = true;
    statuses["rocklobster"].candidates.push_back(rhino);
    SongVideoStatus& unchecked = statuses["unchecked"];
    unchecked.end = FetchEnd::kNoOfficial;
    unchecked.lookup_failed = true;

    const SongVideoStatuses back = ParseVideoStatuses(FormatVideoStatuses(statuses));
    REQUIRE(back.size() == 4);
    REQUIRE(back.at("rocklobster").candidates.size() == 1);
    CHECK(back.at("rocklobster").candidates[0].candidate.video.verified);
    CHECK(IsStrongHit(lobster, back.at("rocklobster").candidates[0].candidate));
    CHECK_FALSE(back.at("masterofpuppets").candidates[1].candidate.video.verified);
    CHECK(back.at("unchecked").end == FetchEnd::kNoOfficial);
    CHECK(back.at("unchecked").lookup_failed);
    CHECK_FALSE(back.at("masterofpuppets").lookup_failed);
    CHECK(back.at("masterofpuppets").candidates[0].official);
    CHECK(back.at("masterofpuppets").candidates[0].not_official.empty());
    CHECK_FALSE(back.at("masterofpuppets").candidates[1].official);
    CHECK(back.at("masterofpuppets").candidates[1].not_official == "lyric video");
    // a file from before the check reads as unchecked
    const SongVideoStatuses old = ParseVideoStatuses(
        R"({"version": 1, "songs": {"x": {"end": "review", "message": "", "when": 1, "candidates": [{"url": "u", "title": "t"}]}}})");
    REQUIRE(old.size() == 1);
    CHECK_FALSE(old.at("x").lookup_failed);
    REQUIRE(old.at("x").candidates.size() == 1);
    CHECK_FALSE(old.at("x").candidates[0].official);
    CHECK_FALSE(old.at("x").candidates[0].candidate.video.verified);
    CHECK(old.at("x").candidates[0].not_official.empty());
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
    CHECK(IsLikely(own));
    CHECK(IsStrongHit(song, own));
    CHECK_FALSE(IsStrongHit(song, vevo));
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
    CHECK(IsLikely(ranked[0]));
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
    CHECK(IsLikely(al));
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
    CHECK_FALSE(IsLikely(ranked[0]));
    CHECK(ranked[0].note == "its title isn't the song's");
    const SongInfo gump{"x", "Gump", "\\qWeird Al\\q Yankovic", 130000};
    ranked = Rank(gump, {Video("b", "Forrest Gump", "thedbdmusic", 130, 765)});
    CHECK_FALSE(IsLikely(ranked[0]));
    // a subtitle in brackets needn't be in its title
    const SongInfo relax{"x", "Relax (Come Fighting)", "Frankie Goes to Hollywood", 236000};
    ranked = Rank(relax, {Video("c", "Frankie Goes To Hollywood - Relax (Official Video)", "Frankie Goes To Hollywood",
                                236, 33464299)});
    CHECK(IsLikely(ranked[0]));
}

TEST_CASE("a strong hit is the artist's own official video, scored without its views") {
    const auto strong = [](const SongInfo& song, const char* title, const char* channel, double duration) {
        return IsStrongHit(song, Score(song, Video("a", title, channel, duration)));
    };
    // the study's songs YouTube Music calls user uploads, though they're the artists' own
    CHECK(strong({"x", "20th Century Boy", "T. Rex", 236108}, "T.Rex - 20th Century Boy (Official Video)", "T. Rex",
                 220));
    CHECK(strong({"x", "Relax (Come Fighting)", "Frankie Goes to Hollywood", 238063},
                 "Frankie Goes To Hollywood - Relax (Official Video)", "Frankie Goes To Hollywood", 236));
    CHECK(strong({"x", "L.E.S. Artistes", "Santigold", 211520}, "Santigold - L.E.S Artistes (Official Music Video)",
                 "Santigold", 211));
    CHECK(strong({"x", "One Vision (RB3 version)", "Queen", 242959},
                 "Queen - One Vision (Extended) 1985 [Official Video]", "Queen Official", 390));
    CHECK(strong({"x", "Worst Day (ft. MAX)", "ILLENIUM", 171876}, "ILLENIUM & MAX - Worst Day (Official Music Video)",
                 "ILLENIUM", 172));
    CHECK(strong({"x", "The Waiting (Live)", "Tom Petty and the Heartbreakers", 252727},
                 "Tom Petty And The Heartbreakers - The Waiting (Official Music Video)", "Tom Petty & The Heartbreakers",
                 240));
    // their VEVO
    CHECK(strong({"x", "Take On Me", "a-ha", 225000}, "a-ha - Take On Me (Official Video)", "ahaVEVO", 228));
    // the fans' uploads taken at 0.80 before, and a re-uploader's "Official Music Video"
    CHECK_FALSE(strong({"x", "Linoleum", "NOFX", 128779}, "linoleum nofx", "Stixy Pa", 130));
    CHECK_FALSE(strong({"x", "King George", "Dover", 177042}, "Dover - King George", "Kike", 177));
    CHECK_FALSE(strong({"x", "Tik Tok", "Ke$ha", 206000}, "Ke$ha - Tik Tok Official Music Video", "Bad Boy Edd", 277));
    // the artist's, but without "official video" in its title, or a live one
    CHECK_FALSE(strong(kPuppets, "Metallica - Master of Puppets", "Metallica", 517));
    CHECK_FALSE(strong(kPuppets, "Metallica - Master of Puppets (Live) [Official Video]", "Metallica", 517));
    // a verified label's, though not the artist's own channel (RHINO's Rock
    // Lobster, n4QSYx4wVQg); an unverified label's isn't (No Sleep Records' Flagpole Sitta)
    const SongInfo lobster{"x", "Rock Lobster", "The B-52's", 303375};
    YtCandidate rhino = Video("n4QSYx4wVQg", "The B-52's - Rock Lobster (Official Music Video)", "RHINO", 290);
    rhino.verified = true;
    CHECK(IsStrongHit(lobster, Score(lobster, rhino)));
    rhino.verified = false;
    CHECK_FALSE(IsStrongHit(lobster, Score(lobster, rhino)));
    CHECK_FALSE(strong({"x", "Flagpole Sitta", "Harvey Danger", 222436},
                       "Harvey Danger - Flagpole Sitta (Official Music Video)", "No Sleep Records", 222));
    // a score the views bring over kStrongScore doesn't count
    const SongInfo relax{"x", "Relax", "Frankie Goes to Hollywood", 236000};
    const auto ranked =
        Rank(relax, {Video("b", "Frankie Goes To Hollywood - Relax (Official Video)", "Frankie Goes To Hollywood", 136)});
    CHECK(ranked[0].score >= kStrongScore);
    CHECK_FALSE(IsStrongHit(relax, ranked[0]));
}

TEST_CASE("a title says it's the official video with words for its picture between, not for its kind") {
    const SongInfo everlong{"x", "Everlong", "Foo Fighters", 250000};
    const auto says = [&](const char* tail) {
        return Score(everlong, Video("a", std::string("Foo Fighters - Everlong ") + tail, "Foo Fighters", 291))
            .official_title;
    };
    for (const char* tail : {"(Official Video)", "[OFFICIAL MUSIC VIDEO]", "(Official HD Video)", "(Official 4K Video)",
                             "(Official HD Music Video)", "(Official Remastered Video)", "(Video Oficial)",
                             "(Videoclip Oficial)"}) {
        CAPTURE(tail);
        CHECK(says(tail));
    }
    for (const char* tail : {"", "(Official Audio)", "(Official Lyric Video)", "(Official Live Video)",
                             "(Official Fan Video)", "(Official Visualizer Video)", "(Official) - a video", "(HD Video)",
                             "(Unofficial Video)"}) {
        CAPTURE(tail);
        CHECK_FALSE(says(tail));
    }
    // the band's own, on 409 million views, is a strong hit; a fan's named so isn't
    const auto strong = [&](const char* channel) {
        return IsStrongHit(everlong,
                           Score(everlong, Video("a", "Foo Fighters - Everlong (Official HD Video)", channel, 291)));
    };
    CHECK(strong("Foo Fighters"));
    CHECK_FALSE(strong("Shayne Baker"));
}

TEST_CASE("the artist's own upload is their verified channel's, titled as the song and no more") {
    const SongInfo heaven{"x", "Just Like Heaven", "The Cure", 212000};
    const auto own = [](const SongInfo& song, const char* title, const char* channel, bool verified = true,
                        const char* description = "") {
        YtCandidate v = Video("a", title, channel, song.length_ms / 1000.0, 1000000, description);
        v.verified = verified;
        // never a strong hit too: nothing says it's official
        CHECK_FALSE(IsStrongHit(song, Score(song, v)));
        return IsOwnUpload(song, Score(song, v));
    };
    CHECK(own(heaven, "The Cure - Just Like Heaven", "The Cure"));
    CHECK(own({"x", "Foolin'", "Def Leppard", 0}, "Def Leppard - Foolin'", "DEF LEPPARD"));
    CHECK(own({"x", "Free Bird (RB3 version)", "Lynyrd Skynyrd", 0}, "Lynyrd Skynyrd - Free Bird", "LynyrdSkynyrdVEVO"));
    CHECK(own({"x", "Relax (Come Fighting)", "Frankie Goes to Hollywood", 0}, "Frankie Goes To Hollywood - Relax",
              "Frankie Goes To Hollywood"));
    // a fan's, or a channel only named as the artist's
    CHECK_FALSE(own(heaven, "The Cure - Just Like Heaven", "daniel banuelos"));
    CHECK_FALSE(own(heaven, "The Cure - Just Like Heaven", "The Cure", false));
    // verified, but someone else's: a show's
    CHECK_FALSE(own(heaven, "The Cure - Just Like Heaven", "The Midnight Special"));
    // anything more in its title, or less, may be another take or another song
    CHECK_FALSE(own(heaven, "The Cure - Just Like Heaven (Live)", "The Cure"));
    CHECK_FALSE(own(heaven, "The Cure - Just Like Heaven - Hyde Park 2018", "The Cure"));
    CHECK_FALSE(own(heaven, "Just Like Heaven", "The Cure"));
    CHECK_FALSE(own({"x", "Outer Space", "Ace Frehley", 0}, "Ace Frehley - Space Truckin'", "Ace Frehley"));
    // an art track
    CHECK_FALSE(own(heaven, "The Cure - Just Like Heaven", "The Cure", true, "Provided to YouTube by Elektra"));
}

TEST_CASE("the artist's own official video goes before a copy YouTube Music calls official") {
    const SongInfo misery{"x", "Misery Business", "Paramore", 211000};
    const auto hit = [](const SongInfo& song, const char* title, const char* channel, bool verified, bool official) {
        YtCandidate v = Video("a", title, channel, song.length_ms / 1000.0);
        v.verified = verified;
        return HitOf(song, Score(song, v), official);
    };
    const char* title = "Paramore - Misery Business (Official Music Video)";
    // as found: dvHFVGvISSQ, typed official, and aCyGvGEtOwc, the band's, typed a user's
    CHECK(hit(misery, title, "Song des Tages", false, true) == Hit::kOfficialOther);
    CHECK(hit(misery, "Paramore: Misery Business [OFFICIAL VIDEO]", "Paramore", true, false) == Hit::kOwnStrong);
    CHECK(Hit::kOwnStrong < Hit::kOfficialOther);
    // on the artist's channel or a verified one (a label's), YouTube Music's word still comes first
    CHECK(hit(misery, title, "Paramore", false, true) == Hit::kOfficial);
    CHECK(hit(misery, title, "RHINO", true, true) == Hit::kOfficial);
    CHECK(Hit::kOfficial < Hit::kOwnStrong);
    // a label's strong hit, or the artist's upload that doesn't say it's official, doesn't go before it
    CHECK(hit(misery, title, "RHINO", true, false) == Hit::kStrong);
    CHECK(hit(misery, "Paramore - Misery Business", "Paramore", true, false) == Hit::kOwnUpload);
    CHECK(Hit::kOfficialOther < Hit::kStrong);
    CHECK(Hit::kStrong < Hit::kOwnUpload);
    CHECK(hit(misery, title, "Bad Boy Edd", false, false) == Hit::kNone);
    // a live chart: the studio video, though the band's own, stays behind the live one
    const SongInfo live{"x", "Good Vibrations (Live)", "The Beach Boys", 0};
    const Hit studio = hit(live, "The Beach Boys - Good Vibrations (Official Music Video)", "The Beach Boys", true, false);
    CHECK(studio == Hit::kStrong);
    CHECK(hit(live, "The Beach Boys - Good Vibrations (Live Aid 1985)", "Live Aid", false, true) < studio);
}

namespace {

YtMusicVideo Omv(std::string id, std::string title, std::vector<std::string> artists,
                 std::string_view type = kYtMusicOfficial) {
    return {std::move(id), std::move(title), std::move(artists), std::string(type)};
}

}

TEST_CASE("an official upload is YouTube Music's, the song's artist's, the song's, and the song as released") {
    CHECK(IsOfficialUpload(kPuppets, Omv("a", "Master of Puppets", {"Metallica"})));
    CHECK(IsOfficialUpload(kPuppets, Omv("a", "Metallica: Master of Puppets (Official Music Video)", {"MetallicaVEVO"})));
    CHECK_FALSE(IsOfficialUpload(kPuppets, Omv("a", "Master of Puppets", {"Metallica"}, "MUSIC_VIDEO_TYPE_UGC")));
    // another of theirs, another artist's cover
    CHECK_FALSE(IsOfficialUpload(kPuppets, Omv("a", "Enter Sandman", {"Metallica"})));
    const SongInfo take_on_me{"x", "Take On Me", "a-ha", 225000};
    CHECK(IsOfficialUpload(take_on_me, Omv("a", "a-ha - Take On Me (Official Video)", {"a-ha"})));
    CHECK_FALSE(IsOfficialUpload(take_on_me, Omv("a", "Take On Me", {"Hindley Street Country Club"})));
    // one of the artists credited is enough; "the", a trailing "official" or "vevo" don't count
    CHECK(IsOfficialUpload({"x", "Worst Day (ft. MAX)", "ILLENIUM", 0}, Omv("a", "Worst Day", {"ILLENIUM", "MAX"})));
    CHECK(IsOfficialUpload({"x", "Hey Jude", "The Beatles", 0}, Omv("a", "Hey Jude", {"Beatles"})));
    CHECK(IsOfficialUpload({"x", "Du Hast", "Rammstein", 0}, Omv("a", "Du Hast", {"Rammstein Official"})));
    CHECK(IsOfficialUpload({"x", "The Waiting", "Tom Petty and the Heartbreakers", 0},
                           Omv("a", "The Waiting", {"Tom Petty & The Heartbreakers"})));
    // a chart artist that is several: "X & Y", "X feat. Y" match a credit of X, but not the reverse
    CHECK(IsOfficialUpload({"x", "Song", "Foo & Bar", 0}, Omv("a", "Song", {"Foo", "Bar"})));
    CHECK(IsOfficialUpload({"x", "Song", "Foo feat. Bar", 0}, Omv("a", "Song", {"Foo"})));
    CHECK_FALSE(IsOfficialUpload({"x", "Song", "Prince", 0}, Omv("a", "Song", {"Prince Royce"})));
    CHECK_FALSE(IsOfficialUpload({"x", "Song", "Princess", 0}, Omv("a", "Song", {"Prince"})));
    // the artist's official lyric, live or audio uploads aren't the video
    CHECK_FALSE(IsOfficialUpload(kPuppets, Omv("a", "Master of Puppets (Lyric Video)", {"Metallica"})));
    CHECK_FALSE(IsOfficialUpload(kPuppets, Omv("a", "Master of Puppets (Live in Seattle)", {"Metallica"})));
    CHECK_FALSE(IsOfficialUpload(kPuppets, Omv("a", "Master of Puppets (Official Audio)", {"Metallica"})));
    // yt-dlp's title for the same video says which take it is: YouTube Music's can be another's
    const SongInfo hysteria{"x", "Hysteria", "Muse", 0};
    const YtMusicVideo wembley = Omv("a", "Hysteria (Live from Wembley Stadium)", {"Muse"});
    CHECK_FALSE(IsOfficialUpload(hysteria, wembley));
    CHECK(IsOfficialUpload(hysteria, wembley, "Muse - Hysteria [Official Music Video]"));
    // a live chart takes its official live video
    CHECK(IsOfficialUpload({"x", "Good Vibrations (Live)", "The Beach Boys", 0},
                           Omv("a", "Good Vibrations (Live at Live Aid, John F. Kennedy Stadium, 13th July 1985)",
                               {"The Beach Boys"})));
    // a subtitle in brackets needn't be in its title
    CHECK(IsOfficialUpload({"x", "Relax (Come Fighting)", "Frankie Goes to Hollywood", 0},
                           Omv("a", "Relax", {"Frankie Goes To Hollywood"})));
}

TEST_CASE("why a result isn't the song's official music video") {
    YtMusicLookup lookup;
    lookup.ran = true;
    lookup.videos = {Omv("omv", "Master of Puppets", {"Metallica"}), Omv("sandman", "Enter Sandman", {"Metallica"}),
                     Omv("cover", "Master of Puppets", {"Some Band"}), Omv("fan", "Master of Puppets", {"A Fan"}, "")};
    const auto why = [&](const YtCandidate& v) { return NotOfficialReason(kPuppets, Score(kPuppets, v), lookup); };
    // YouTube Music's official upload, or a strong hit
    CHECK_FALSE(why(Video("omv", "Master of Puppets", "Metallica", 517)));
    CHECK_FALSE(why(Video("offic", "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517)));
    YtCandidate own = Video("own", "Metallica - Master of Puppets", "Metallica", 517);
    CHECK(why(own) == "not an official upload");
    own.verified = true;
    CHECK_FALSE(why(own));
    const YtCandidate fan = Video("fan", "Metallica - Master of Puppets", "A Fan", 517);
    CHECK(why(fan) == "not an official upload");
    CHECK(why(Video("lyric", "Metallica - Master of Puppets (Lyrics)", "Lyric Vault", 515)) == "lyric video");
    CHECK(why(Video("live", "Metallica - Master of Puppets (Live in Seattle 1989)", "Metallica", 560)) == "live");
    CHECK(why(Video("sandman", "Metallica - Enter Sandman (Official Music Video)", "Metallica", 330)) ==
          "another song");
    CHECK(why(Video("cover", "Master of Puppets", "Some Band", 517)) == "another artist's");
    CHECK(why(Video("topic", "Master of Puppets (Remastered)", "Metallica - Topic", 516, 1000,
                    "Provided to YouTube by Universal Music Group")) == "an art track");
    // without YouTube Music's word, nothing but a strong hit is known to be official
    lookup.ran = false;
    CHECK(why(fan) == "not known to be official: YouTube Music couldn't be asked");
    CHECK_FALSE(why(Video("offic", "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517)));
}


TEST_CASE("a song's YouTube Music answer is kept with its status, and a failed one is asked again") {
    SongVideoStatuses statuses;
    SongVideoStatus& s = statuses["rocklobster"];
    s.end = FetchEnd::kNoOfficial;
    YtMusicLookup ran;
    ran.ran = true;
    ran.videos.push_back({"abc123", "Rock Lobster \"Live\"", {"The B-52's", "Fred"}, "MUSIC_VIDEO_TYPE_OMV"});
    ran.videos.push_back({"def456", "Roam", {"The B-52's"}, ""});
    s.lookup = ran;
    s.lookup_when = 1791800123;
    SongVideoStatus& none = statuses["none"];
    none.end = FetchEnd::kNoOfficial;
    none.lookup = YtMusicLookup{true, "", {}};
    SongVideoStatus& failed = statuses["failed"];
    failed.end = FetchEnd::kNoOfficial;
    failed.lookup_failed = true;
    failed.lookup = YtMusicLookup{false, "no network", {}};
    statuses["never"].end = FetchEnd::kDone;

    const SongVideoStatuses back = ParseVideoStatuses(FormatVideoStatuses(statuses));
    REQUIRE(back.size() == 4);
    REQUIRE(back.at("rocklobster").lookup);
    const YtMusicLookup& l = *back.at("rocklobster").lookup;
    CHECK(l.ran);
    CHECK(back.at("rocklobster").lookup_when == 1791800123);
    REQUIRE(l.videos.size() == 2);
    CHECK(l.videos[0].id == "abc123");
    CHECK(l.videos[0].title == "Rock Lobster \"Live\"");
    CHECK(l.videos[0].artists == std::vector<std::string>{"The B-52's", "Fred"});
    CHECK(l.videos[0].type == "MUSIC_VIDEO_TYPE_OMV");
    CHECK(l.videos[1].type.empty());
    REQUIRE(back.at("none").lookup);
    CHECK(back.at("none").lookup->ran);
    CHECK(back.at("none").lookup->videos.empty());
    REQUIRE(back.at("failed").lookup);
    CHECK_FALSE(back.at("failed").lookup->ran);
    CHECK(back.at("failed").lookup->error == "no network");
    CHECK_FALSE(back.at("never").lookup);

    // an answer that ran is reused, one that didn't or none at all is asked for
    CHECK(LookupToReuse(back.at("rocklobster")));
    CHECK(LookupToReuse(back.at("none")));
    CHECK_FALSE(LookupToReuse(back.at("failed")));
    CHECK_FALSE(LookupToReuse(back.at("never")));
}

TEST_CASE("a library run leaves out what a search gave up on, and tries again a check that couldn't run") {
    SongVideoStatus s;
    for (const FetchEnd end : {FetchEnd::kNoVideo, FetchEnd::kReview}) {
        s.end = end;
        CHECK(LibraryRunSkips(s));
    }
    for (const FetchEnd end : {FetchEnd::kDone, FetchEnd::kGuessed, FetchEnd::kUnsynced, FetchEnd::kFailed,
                               FetchEnd::kStopped}) {
        s.end = end;
        CHECK_FALSE(LibraryRunSkips(s));
    }
    s.end = FetchEnd::kNoOfficial;
    s.lookup_failed = false;
    CHECK(LibraryRunSkips(s));
    s.lookup_failed = true;
    CHECK_FALSE(LibraryRunSkips(s));

    // kept so by a band3 that didn't tell a failed download from no official video
    s.lookup_failed = false;
    s.candidates.resize(1);
    TriedCandidate& t = s.candidates[0];
    for (const char* problem : {"unable to write data: [Errno 28] No space left on device",
                                "unable to download video data: HTTP Error 403: Forbidden"}) {
        t.problem = problem;
        t.not_official.clear();
        CHECK_FALSE(LibraryRunSkips(s));
        // one that wouldn't have been taken anyway changes nothing
        t.not_official = "live";
        CHECK(LibraryRunSkips(s));
    }
    t.not_official.clear();
    t.problem = "its picture doesn't move (a still picture)";
    CHECK(LibraryRunSkips(s));
}
