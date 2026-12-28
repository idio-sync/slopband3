// Checks getting a song's music video into the videos folder
// (src/Video/video_fetch.cpp), with tests/fake_ytdlp.cpp for yt-dlp: its
// search gives tests/data/ytdlp_search.jsonl (Master of Puppets' results),
// the official video's sound is sync_clicks_late.m4a (the tones 2.5 s late)
// and its picture the red-blue clip. The song's sound stands in as
// sync_clicks.webm's first 12 s.

#include <doctest/doctest.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include "src/Video/sync_cache.h"
#include "src/Video/video_decoder.h"
#include "src/Video/video_fetch.h"
#include "src/Video/video_files.h"
#include "src/Video/video_jobs.h"

#ifdef BAND3_HAVE_FFMPEG

using namespace band3::video;
namespace fs = std::filesystem;

namespace {

const fs::path kFake = fs::path(BAND3_FAKE_YTDLP);

std::string Clip(const char* name) { return std::string(BAND3_ROOT_DIR) + "/tests/data/" + name; }

std::string Read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

void SetStill(bool still) {
#ifdef _WIN32
    _putenv_s("FAKE_YTDLP_STILL", still ? "1" : "");
#else
    if (still) setenv("FAKE_YTDLP_STILL", "1", 1);
    else unsetenv("FAKE_YTDLP_STILL");
#endif
}

const SongInfo kSong{"masterofpuppets", "Master of Puppets", "Metallica", 519095};

struct Fixture {
    fs::path folder = fs::temp_directory_path() / "band3_video_fetch_test";
    YtDlp yt{kFake, {}};
    FetchSetup setup;
    bool song_sound = true;
    std::vector<FetchStage> stages;

    Fixture() {
        fs::remove_all(folder);
        std::string error;
        StartVideoThread(error);
        setup.ytdlp = &yt;
        setup.folder = folder;
        setup.min_overlap = 8.0;
        setup.song_envelope = [this](const SongInfo&, std::vector<float>& env, std::string& why) {
            if (!song_sound) {
                why = "its song's audio is encrypted";
                return false;
            }
            std::string error;
            env = SoundtrackEnvelope(Clip("sync_clicks.webm"), 12.0, error);
            return !env.empty();
        };
        setup.progress = [this](FetchStage s, double) {
            if (stages.empty() || stages.back() != s) stages.push_back(s);
        };
    }
    ~Fixture() {
        EndVideoThread();
        SetStill(false);
        fs::remove_all(folder);
    }
    fs::path Ini() const { return folder / "masterofpuppets.ini"; }
    // YouTube Music's answer, as the lookup would give it
    void Official(std::vector<YtMusicVideo> videos) {
        setup.official_lookup = [videos](const SongInfo&) {
            YtMusicLookup l;
            l.ran = true;
            l.videos = videos;
            return l;
        };
    }
    void Unreachable() {
        setup.official_lookup = [](const SongInfo&) {
            YtMusicLookup l;
            l.error = "the network is down";
            return l;
        };
    }
};

const TriedCandidate* Find(const FetchResult& r, std::string_view id) {
    for (const TriedCandidate& t : r.candidates)
        if (t.candidate.video.id == id) return &t;
    return nullptr;
}

YtMusicVideo Omv(std::string id, std::string title, std::string artist) {
    return {std::move(id), std::move(title), {std::move(artist)}, std::string(kYtMusicOfficial)};
}

// a result; one with "offic" or "clicks_late" in its link has the song's sound (fake_ytdlp.cpp)
YtCandidate Result(std::string id, std::string title, std::string channel, double duration, int64_t views = 1000000) {
    YtCandidate c;
    c.id = std::move(id);
    c.url = "https://www.youtube.com/watch?v=" + c.id;
    c.title = std::move(title);
    c.channel = std::move(channel);
    c.duration = duration;
    c.views = views;
    return c;
}

}

TEST_CASE("a search takes the official video once its sound matches the song's") {
    Fixture f;
    const FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.video == f.folder / "masterofpuppets.mp4");
    CHECK(fs::exists(r.video));
    REQUIRE(r.offset);
    CHECK(std::abs(*r.offset - 2.5) < 0.03);
    const std::string ini = Read(f.Ini());
    CHECK(FindIniValue(ini, "video_source") == "https://www.youtube.com/watch?v=offic0001");
    CHECK_FALSE(FindIniValue(ini, "video_pinned"));
    REQUIRE(FindStartTime(ini));
    CHECK(std::abs(*FindStartTime(ini) - 2.5) < 0.03);
    // its sound's envelope is kept for aligning again, the sound itself not
    CHECK(LoadEnvelope(VideoEnvelopePath(r.video), FileStamp(r.video)));
    CHECK(LoadResult(ResultPath(r.video)));
    CHECK_FALSE(fs::exists(f.folder / ".downloads"));
    // the lyric video wasn't fetched: it says what it is
    const TriedCandidate* lyric = Find(r, "lyric0001");
    REQUIRE(lyric);
    CHECK_FALSE(lyric->match);
    CHECK(lyric->candidate.penalized);
    CHECK(Find(r, "offic0001")->match);
    CHECK(std::find(f.stages.begin(), f.stages.end(), FetchStage::kChecking) != f.stages.end());
}

TEST_CASE("a still picture isn't taken, and with nothing else official there's no official video") {
    Fixture f;
    f.Official({});
    SetStill(true);
    const FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kNoOfficial);
    CHECK_FALSE(r.lookup_failed);
    CHECK_FALSE(fs::exists(f.folder / "masterofpuppets.mp4"));
    const TriedCandidate* official = Find(r, "offic0001");
    REQUIRE(official);
    CHECK(official->problem.find("still") != std::string::npos);
}

TEST_CASE("without the song's sound, a likely video is taken to sync as it plays") {
    Fixture f;
    f.song_sound = false;
    const FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kUnsynced, r.message);
    CHECK(r.message.find("encrypted") != std::string::npos);
    CHECK_FALSE(FindStartTime(Read(f.Ini())));
    // its soundtrack's envelope is kept for when the song's sound is
    CHECK(LoadEnvelope(VideoEnvelopePath(r.video), FileStamp(r.video)));
}

TEST_CASE("a video taken without the song's sound, flagged once it's heard, is unflagged by another found") {
    Fixture f;
    f.song_sound = false;
    FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kUnsynced, r.message);
    CHECK_FALSE(SoundFlagged(LoadResult(ResultPath(r.video)), Read(f.Ini())));
    // the song played: its sound's another recording's
    REQUIRE(SaveResult(ResultPath(r.video), {.found = true, .offset = 12.0, .mismatch = true}));
    CHECK(SoundFlagged(LoadResult(ResultPath(r.video)), Read(f.Ini())));
    // nothing else matching: it and its flag stay
    f.song_sound = true;
    f.setup.replacing = true;
    f.setup.has_source = r.source;
    f.setup.results = {Result("offic0001", "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517)};
    FetchResult again = FindSongVideo(kSong, f.setup);
    CHECK(again.end == FetchEnd::kNoVideo);
    CHECK(SoundFlagged(LoadResult(ResultPath(r.video)), Read(f.Ini())));
    // another whose sound matches takes its place
    f.setup.results.push_back(Result("offic0002", "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517));
    again = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(again.end == FetchEnd::kDone, again.message);
    CHECK(again.source == "https://www.youtube.com/watch?v=offic0002");
    CHECK_FALSE(SoundFlagged(LoadResult(ResultPath(again.video)), Read(f.Ini())));
}

TEST_CASE("with taking without asking off, a search only proposes") {
    Fixture f;
    f.setup.auto_accept = false;
    const FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kReview);
    CHECK_FALSE(fs::exists(f.folder / "masterofpuppets.mp4"));
    const TriedCandidate* official = Find(r, "offic0001");
    REQUIRE(official);
    REQUIRE(official->match);
    CHECK(official->match->confident);
}

TEST_CASE("a song nothing looks like gets none") {
    Fixture f;
    const FetchResult r = FindSongVideo({"zzz", "Zzyzx Road Hymn", "Nobody Known", 200000}, f.setup);
    CHECK(r.end == FetchEnd::kNoVideo);
}

TEST_CASE("a search for a sharper copy takes only a taller picture that matches the song") {
    Fixture f;
    // the official video's 1080p: sharper than a 360p one, so it's taken, synced
    f.setup.sharper_than = 360;
    FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kDone);
    CHECK(r.source.find("offic0001") != std::string::npos);
    // a 1080p one has nothing sharper (at the 1080p downloaded): nothing's taken
    Fixture again;
    again.setup.sharper_than = 1080;
    r = FindSongVideo(kSong, again.setup);
    CHECK(r.end == FetchEnd::kNoVideo);
    CHECK(r.video.empty());
    const auto offic = std::find_if(r.candidates.begin(), r.candidates.end(), [](const TriedCandidate& t) {
        return t.candidate.video.id == "offic0001";
    });
    REQUIRE(offic != r.candidates.end());
    CHECK(offic->problem == "no sharper than the video it has (1080p)");
    // without the song's sound, a copy can't be checked: none's fetched
    Fixture unheard;
    unheard.song_sound = false;
    unheard.setup.sharper_than = 360;
    r = FindSongVideo(kSong, unheard.setup);
    CHECK(r.end == FetchEnd::kFailed);
    CHECK(r.candidates.empty());
}

TEST_CASE("a search's kept results are ranked again, the song's video kept unless one matches") {
    std::vector<TriedCandidate> tried(3);
    tried[0].candidate.video = {.id = "offic0001", .url = "https://www.youtube.com/watch?v=offic0001",
                                .title = "Metallica: Master of Puppets (Official Music Video)",
                                .channel = "Metallica", .duration = 517, .views = 120000000};
    tried[1].candidate.video = {.id = "still01", .url = "https://www.youtube.com/watch?v=still01",
                                .title = "Metallica - Master of Puppets", .channel = "Metallica", .duration = 515,
                                .views = 200000000};
    tried[1].problem = "its picture doesn't move (a still picture)";
    tried[2].candidate.video = {.id = "fan01", .url = "https://www.youtube.com/watch?v=fan01",
                                .title = "Metallica - Master of Puppets Music Video", .channel = "A Fan",
                                .duration = 515, .views = 40000};
    // the still picture's left out; of the rest the official one's picked
    const auto worth = ResultsWorthTrying(tried);
    CHECK(worth.size() == 2);
    const auto now = PickNow(kSong, tried);
    REQUIRE(now);
    CHECK(now->id == "offic0001");
    // the fan's alone is never picked, likely as it looks; called official by
    // YouTube Music it is, but after the artist's own strong hit
    std::vector<TriedCandidate> fans = {tried[2]};
    fans[0].candidate.video.title = "Metallica - Master of Puppets";
    CHECK_FALSE(PickNow(kSong, fans));
    fans[0].official = true;
    REQUIRE(PickNow(kSong, fans));
    CHECK(PickNow(kSong, fans)->id == "fan01");
    fans.push_back(tried[0]);
    CHECK(PickNow(kSong, fans)->id == "offic0001");
    // on a verified channel (a label's), YouTube Music's comes first
    fans[0].candidate.video.verified = true;
    CHECK(PickNow(kSong, fans)->id == "fan01");

    // replacing the fan's with them: the official one taken, no search
    Fixture f;
    f.setup.results = worth;
    f.setup.replacing = true;
    f.setup.has_source = "https://www.youtube.com/watch?v=fan01";
    // the fan's flagged as not official (CheckDownloadedVideo)
    fs::create_directories(f.folder);
    std::ofstream(f.Ini()) << "[song]\nvideo_source = https://www.youtube.com/watch?v=fan01\n"
                              "video_official_checked = 1\nvideo_not_official = 1\n"
                              "video_not_official_why = not an official upload\nvideo_not_official_by = A Fan\n";
    FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kDone);
    CHECK(r.source == "https://www.youtube.com/watch?v=offic0001");
    // its flag went with it; the official one needn't be checked
    const OfficialFlag flag = ParseOfficialFlag(Read(f.Ini()));
    CHECK(flag.checked);
    CHECK_FALSE(flag.not_official);
    CHECK_FALSE(FindIniValue(Read(f.Ini()), "video_not_official_why"));
    // the video it has isn't fetched again; with none else, it's kept
    Fixture kept;
    kept.setup.results = {worth[1]};
    kept.setup.replacing = true;
    kept.setup.has_source = worth[1].url;
    r = FindSongVideo(kSong, kept.setup);
    CHECK(r.end == FetchEnd::kNoVideo);
    CHECK(r.video.empty());
    REQUIRE(r.candidates.size() == 1);
    CHECK(r.candidates[0].problem == "the video it has");
}

TEST_CASE("a link chosen by hand is taken, pinned, in place of the song's old video") {
    Fixture f;
    fs::create_directories(f.folder);
    std::ofstream(f.folder / "masterofpuppets.webm") << "old";
    std::ofstream(f.Ini()) << "[song]\nvideo_official_checked = 1\nvideo_not_official = 1\n";
    const std::string url = "https://vimeo.com/clicks_late";
    FetchResult r = FetchSongVideo(kSong, url, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(fs::exists(f.folder / "masterofpuppets.mp4"));
    CHECK_FALSE(fs::exists(f.folder / "masterofpuppets.webm"));
    const std::string ini = Read(f.Ini());
    CHECK(FindIniValue(ini, "video_pinned") == "1");
    CHECK(FindIniValue(ini, "video_source") == url);
    // the old video's flag and check go: a hand choice is never checked
    CHECK_FALSE(ParseOfficialFlag(ini).checked);
    CHECK_FALSE(ParseOfficialFlag(ini).not_official);
    // a link that fails leaves the video as it was
    r = FetchSongVideo(kSong, "https://x/fail", f.setup);
    CHECK(r.end == FetchEnd::kFailed);
    CHECK(r.message == "Video unavailable");
    CHECK(fs::exists(f.folder / "masterofpuppets.mp4"));
    CHECK(FindIniValue(Read(f.Ini()), "video_source") == url);
}

TEST_CASE("a link with its offset known is synced at it, whatever its sound") {
    Fixture f;
    // the song's sound isn't there to match, and isn't needed
    f.song_sound = false;
    f.setup.known_offset = 1.25;
    const FetchResult r = FetchSongVideo(kSong, "https://vimeo.com/clicks_late", f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.offset == 1.25);
    CHECK(fs::exists(f.folder / "masterofpuppets.mp4"));
    CHECK(std::find(f.stages.begin(), f.stages.end(), FetchStage::kFetchingSound) == f.stages.end());
    const std::string ini = Read(f.Ini());
    CHECK(FindIniValue(ini, "video_start_time") == "1250");
    CHECK(FindIniValue(ini, "video_pinned") == "1");
}

TEST_CASE("a picture refused on its own is fetched as one file with its sound") {
    Fixture f;
    const FetchResult r = FetchSongVideo(kSong, "https://www.youtube.com/watch?v=clicks_late_flaky", f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(fs::exists(f.folder / "masterofpuppets.mp4"));
}

TEST_CASE("a file of the player's is copied in, pinned; without sound it's set by hand") {
    Fixture f;
    const FetchResult r = UseVideoFile(kSong, Clip("music_video_red_blue.mp4"), f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kGuessed, r.message);
    CHECK(fs::exists(f.folder / "masterofpuppets.mp4"));
    CHECK(fs::exists(Clip("music_video_red_blue.mp4")));
    const std::string ini = Read(f.Ini());
    CHECK(FindIniValue(ini, "video_pinned") == "1");
    CHECK_FALSE(FindIniValue(ini, "video_source"));
}

TEST_CASE("YouTube Music's official upload is tried first, though the search didn't find it") {
    Fixture f;
    f.Official({Omv("officomv01", "Master of Puppets", "Metallica")});
    const FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=officomv01");
    const TriedCandidate* omv = Find(r, "officomv01");
    REQUIRE(omv);
    CHECK(omv->official);
    CHECK(omv->not_official.empty());
    CHECK(omv->candidate.video.channel == "Metallica");
    CHECK_FALSE(r.lookup_failed);
    // the others say why they aren't official
    CHECK(Find(r, "lyric0001")->not_official == "lyric video");
    CHECK(Find(r, "live00001")->not_official == "live");
    // a strong hit isn't YouTube Music's, but is the song's video
    CHECK_FALSE(Find(r, "offic0001")->official);
    CHECK(Find(r, "offic0001")->not_official.empty());
}

TEST_CASE("an official upload of another song, or another artist's, isn't taken") {
    Fixture f;
    f.Official({Omv("officsandman", "Enter Sandman", "Metallica"), Omv("officcover", "Master of Puppets", "Some Band")});
    // both have the song's sound, here: only the rule keeps them out
    f.setup.results = {Result("officsandman", "Metallica - Enter Sandman (Official Music Video)", "Metallica", 330),
                       Result("officcover", "Master of Puppets", "Some Band", 517),
                       Result("clicks_late_fan", "Metallica - Master of Puppets", "Stixy Pa", 517, 40000)};
    const FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kNoOfficial);
    CHECK(r.video.empty());
    CHECK_FALSE(fs::exists(f.folder / "masterofpuppets.mp4"));
    REQUIRE(Find(r, "officsandman"));
    CHECK_FALSE(Find(r, "officsandman")->official);
    CHECK(Find(r, "officsandman")->not_official == "another song");
    REQUIRE(Find(r, "officcover"));
    CHECK_FALSE(Find(r, "officcover")->official);
    CHECK(Find(r, "officcover")->not_official == "another artist's");
    CHECK(Find(r, "officcover")->problem == "another artist's");
    CHECK_FALSE(Find(r, "officcover")->match);
}

TEST_CASE("with no official upload, the artist's own official video is taken") {
    Fixture f;
    f.Official({});
    const FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=offic0001");
    CHECK_FALSE(r.lookup_failed);
}

TEST_CASE("a fan's upload, however likely it looks, ends with no official video, its candidates kept") {
    Fixture f;
    f.Official({});
    // the album's sound, from a fan's channel: scored 0.80, taken before
    f.setup.results = {Result("clicks_late_fan", "Metallica - Master of Puppets", "Stixy Pa", 517, 40000)};
    const FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kNoOfficial);
    CHECK_FALSE(r.lookup_failed);
    CHECK(r.video.empty());
    CHECK_FALSE(fs::exists(f.folder / "masterofpuppets.mp4"));
    CHECK(std::find(f.stages.begin(), f.stages.end(), FetchStage::kFetchingSound) == f.stages.end());
    REQUIRE(r.candidates.size() == 1);
    CHECK(IsLikely(r.candidates[0].candidate));
    CHECK(r.candidates[0].not_official == "not an official upload");
}

TEST_CASE("without YouTube Music's word, only a strong hit is taken") {
    // the fan's upload: no official video, and it says the check couldn't run
    Fixture f;
    f.Unreachable();
    f.setup.results = {Result("clicks_late_fan", "Metallica - Master of Puppets", "Stixy Pa", 517, 40000)};
    FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kNoOfficial);
    CHECK(r.lookup_failed);
    CHECK(r.message.find("couldn't") != std::string::npos);
    CHECK(r.message.find("the network is down") != std::string::npos);
    REQUIRE(r.candidates.size() == 1);
    CHECK(r.candidates[0].not_official == "not known to be official: YouTube Music couldn't be asked");
    // with no lookup set up, the same
    Fixture none;
    none.setup.results = f.setup.results;
    r = FindSongVideo(kSong, none.setup);
    CHECK(r.end == FetchEnd::kNoOfficial);
    CHECK(r.lookup_failed);
    // the artist's own official video is taken all the same
    Fixture strong;
    strong.Unreachable();
    r = FindSongVideo(kSong, strong.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=offic0001");
    CHECK(r.lookup_failed);
}

TEST_CASE("with taking without asking off, the review's candidates say which are official") {
    Fixture f;
    f.setup.auto_accept = false;
    f.Official({Omv("officomv01", "Master of Puppets", "Metallica")});
    const FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kReview);
    CHECK_FALSE(fs::exists(f.folder / "masterofpuppets.mp4"));
    REQUIRE(Find(r, "officomv01"));
    CHECK(Find(r, "officomv01")->official);
    CHECK(Find(r, "officomv01")->problem == "for you to choose");
    CHECK(Find(r, "lyric0001")->not_official == "lyric video");
    CHECK(Find(r, "cover0001")->not_official == "cover");
    // the official upload's first
    CHECK(r.candidates[0].candidate.video.id == "officomv01");
}

TEST_CASE("a sharper copy is taken only if it's itself official") {
    Fixture f;
    f.Official({});
    f.setup.sharper_than = 360;
    // 1080p and the song's sound, but a stranger's upload
    f.setup.results = {Result("offic_hd_reup", "Metallica - Master of Puppets 1080p", "HD Uploads", 517)};
    const FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kNoVideo);
    CHECK(r.video.empty());
    REQUIRE(r.candidates.size() == 1);
    CHECK(r.candidates[0].problem == "not an official upload");
    CHECK_FALSE(r.candidates[0].match);
}

TEST_CASE("a sharper copy that's official is taken") {
    // YouTube Music's official upload, at 1080p (fake_ytdlp.cpp: "offic" links are)
    Fixture f;
    f.Official({Omv("officomv01", "Master of Puppets", "Metallica")});
    f.setup.sharper_than = 360;
    FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=officomv01");
    // a verified label's strong hit, YouTube Music saying none is official
    Fixture label;
    label.Official({});
    label.setup.sharper_than = 360;
    YtCandidate rhino = Result("offic_label", "Metallica - Master of Puppets (Official Music Video)", "Label Records", 517);
    rhino.verified = true;
    label.setup.results = {rhino};
    r = FindSongVideo(kSong, label.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=offic_label");
}

TEST_CASE("the artist's own official video is tried before a stranger's copy YouTube Music calls official") {
    const YtCandidate copy = Result("offic_copy", "Metallica - Master of Puppets (Official Music Video)",
                                    "Song des Tages", 517, 780000);
    Fixture f;
    f.Official({Omv("offic_copy", "Master of Puppets", "Metallica")});
    f.setup.results = {copy, Result("offic_own", "Metallica: Master of Puppets [OFFICIAL VIDEO]", "Metallica", 517)};
    FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=offic_own");
    REQUIRE(Find(r, "offic_copy"));
    CHECK(Find(r, "offic_copy")->official);
    CHECK_FALSE(Find(r, "offic_copy")->match);
    // the copy's still taken when the artist's own can't be had
    Fixture gone;
    gone.setup.official_lookup = f.setup.official_lookup;
    gone.setup.results = {copy, Result("unavailable_own", "Metallica: Master of Puppets [OFFICIAL VIDEO]", "Metallica", 517)};
    r = FindSongVideo(kSong, gone.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=offic_copy");
}

TEST_CASE("the artist's own upload, not called official, is taken only once its sound matches") {
    YtCandidate own = Result("clicks_late_own", "Metallica - Master of Puppets", "Metallica", 517);
    own.verified = true;
    Fixture f;
    f.Official({});
    f.setup.results = {own};
    FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == own.url);
    // another recording's sound
    Fixture other;
    other.Official({});
    other.setup.results = {own};
    other.setup.song_envelope = [](const SongInfo&, std::vector<float>& env, std::string&) {
        uint32_t n = 1;
        env.assign(size_t(12 * kEnvelopeRate), 0.0f);
        for (float& e : env) e = float((n = n * 1664525 + 1013904223) >> 24) / 255.0f;
        return true;
    };
    r = FindSongVideo(kSong, other.setup);
    CHECK(r.end == FetchEnd::kNoOfficial);
    CHECK(r.video.empty());
    REQUIRE(Find(r, own.id));
    CHECK(Find(r, own.id)->match);
    CHECK(Find(r, own.id)->problem.find("match") != std::string::npos);
    // without the song's sound it isn't even fetched, only offered
    Fixture unheard;
    unheard.Official({});
    unheard.song_sound = false;
    unheard.setup.results = {own};
    r = FindSongVideo(kSong, unheard.setup);
    CHECK(r.end == FetchEnd::kNoOfficial);
    CHECK(r.video.empty());
    CHECK(std::find(unheard.stages.begin(), unheard.stages.end(), FetchStage::kFetchingSound) == unheard.stages.end());
    REQUIRE(Find(r, own.id));
    CHECK(Find(r, own.id)->problem == "its sound can't be checked against the song's");
}

TEST_CASE("a live chart takes the artist's official live video") {
    Fixture f;
    const SongInfo live{"puppetslive", "Master of Puppets (Live)", "Metallica", 519095};
    f.Official({Omv("officlive01", "Metallica - Master of Puppets (Live in Seattle 1989)", "Metallica")});
    const FetchResult r = FindSongVideo(live, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK(r.source == "https://www.youtube.com/watch?v=officlive01");
    CHECK(Find(r, "officlive01")->official);
}

TEST_CASE("an official video that can't be downloaded is a failure, not a song without one") {
    const auto run = [](const char* id, const char* other = nullptr) {
        Fixture f;
        f.Official({});
        f.setup.results = {Result(id, "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517)};
        if (other)
            f.setup.results.push_back(
                Result(other, "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517, 1000));
        return FindSongVideo(kSong, f.setup);
    };
    // the machine's trouble: the queue reads it from the message, and pauses
    FetchResult r = run("diskfull");
    CHECK(r.end == FetchEnd::kFailed);
    CHECK(TroubleOf(r.message) == Trouble::kDisk);
    r = run("offic_nopicture");
    CHECK(r.end == FetchEnd::kFailed);
    CHECK(TroubleOf(r.message) == Trouble::kDisk);
    // and no other's tried: it would meet the same
    r = run("netdown", "offic0002");
    CHECK(r.end == FetchEnd::kFailed);
    CHECK(TroubleOf(r.message) == Trouble::kNetwork);
    REQUIRE(Find(r, "offic0002"));
    CHECK(Find(r, "offic0002")->problem.empty());
    // the video's own: the next is tried, and without one it's a failure
    r = run("refused", "offic0002");
    CHECK(r.end == FetchEnd::kDone);
    CHECK(r.source == "https://www.youtube.com/watch?v=offic0002");
    r = run("refused");
    CHECK(r.end == FetchEnd::kFailed);
    CHECK(TroubleOf(r.message) == Trouble::kNone);
    CHECK(r.message.find("403") != std::string::npos);
    CHECK(r.candidates.size() == 1);
}

TEST_CASE("a replacement that meets a full disk fails, for the queue to try again") {
    Fixture f;
    f.Official({});
    f.setup.replacing = true;
    f.setup.results = {Result("diskfull", "Metallica: Master of Puppets (Official Music Video)", "Metallica", 517)};
    const FetchResult r = FindSongVideo(kSong, f.setup);
    CHECK(r.end == FetchEnd::kFailed);
    CHECK(TroubleOf(r.message) == Trouble::kDisk);
}

TEST_CASE("a video downloaded without its sound can be synced again") {
    Fixture f;
    const FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    std::string error;
    // the picture alone
    REQUIRE(SoundtrackEnvelope(r.video, kVideoSoundtrackSeconds, error).empty());
    int fetched = 0;
    const RefetchSound again = [&](const fs::path& video, const std::string& url, std::string& why) {
        fetched++;
        return FetchSoundEnvelope(video.stem().string(), url, f.setup, why);
    };
    const std::vector<float> kept = VideoSoundtrack(r.video, again, error);
    REQUIRE_FALSE(kept.empty());
    // its time changed, as a copy's can: what's kept is still its sound
    fs::last_write_time(r.video, fs::last_write_time(r.video) + std::chrono::hours(1));
    CHECK_FALSE(LoadEnvelope(VideoEnvelopePath(r.video), FileStamp(r.video)));
    CHECK(VideoSoundtrack(r.video, again, error) == kept);
    CHECK(LoadEnvelope(VideoEnvelopePath(r.video), FileStamp(r.video)));
    CHECK(fetched == 0);
    // .sync deleted: not downloaded unasked, and it says what to do
    fs::remove_all(SyncFolder(r.video));
    CHECK(VideoSoundtrack(r.video, {}, error).empty());
    CHECK(error.find("Music Videos screen") != std::string::npos);
    // asked, it's fetched from its page, once, and matches as it did
    const std::vector<float> back = VideoSoundtrack(r.video, again, error);
    CHECK(back == kept);
    CHECK(VideoSoundtrack(r.video, again, error) == kept);
    CHECK(fetched == 1);
    CHECK_FALSE(fs::exists(f.folder / ".downloads"));
    // one that can't be fetched says why
    fs::remove_all(SyncFolder(r.video));
    REQUIRE(WriteIniValues(r.video, {{"video_source", "https://www.youtube.com/watch?v=refused"}}));
    CHECK(VideoSoundtrack(r.video, again, error).empty());
    CHECK(error.find("403") != std::string::npos);
}

TEST_CASE("a video's sound kept is read to sync it again, and goes with the video") {
    Fixture f;
    f.setup.keep_audio = true;
    FetchResult r = FindSongVideo(kSong, f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    REQUIRE(KeptSound(r.video));
    fs::remove(VideoEnvelopePath(r.video));
    std::string error;
    CHECK_FALSE(VideoSoundtrack(r.video, {}, error).empty());
    // another video of the song's, its sound not kept: the old one's isn't taken for it
    f.setup.keep_audio = false;
    r = FetchSongVideo(kSong, "https://www.youtube.com/watch?v=clicks_late", f.setup);
    REQUIRE_MESSAGE(r.end == FetchEnd::kDone, r.message);
    CHECK_FALSE(KeptSound(r.video));
}

TEST_CASE("a silent file of the player's has no sound to sync by") {
    Fixture f;
    const FetchResult r = UseVideoFile(kSong, Clip("music_video_red_blue.mp4"), f.setup);
    REQUIRE(fs::exists(r.video));
    std::string error;
    bool asked = false;
    CHECK(VideoSoundtrack(r.video, [&](const fs::path&, const std::string&, std::string&) {
              asked = true;
              return std::vector<float>();
          }, error).empty());
    CHECK_FALSE(asked);
    CHECK_FALSE(error.empty());
}

TEST_CASE("a download that's stopped or fails leaves nothing behind") {
    std::atomic<bool> cancel{false};
    const auto left = [](const fs::path& folder) {
        std::error_code ec;
        return fs::exists(folder / ".downloads", ec);
    };
    {
        Fixture f;
        f.setup.cancel = &cancel;
        bool part = false;
        f.setup.progress = [&](FetchStage, double share) {
            if (share <= 0) return;
            part = part || fs::exists(f.folder / ".downloads" / "masterofpuppets.chosen.sound.part");
            cancel = part;
        };
        const FetchResult r = FetchSongVideo(kSong, "https://x/slow", f.setup);
        CHECK(r.end == FetchEnd::kStopped);
        CHECK(part);
        CHECK_FALSE(left(f.folder));
    }
    // stopped as the picture comes in: its sound goes too
    cancel = false;
    {
        Fixture f;
        f.setup.cancel = &cancel;
        f.setup.progress = [&](FetchStage stage, double share) {
            if (stage == FetchStage::kFetchingVideo && share > 0) cancel = true;
        };
        CHECK(FetchSongVideo(kSong, "https://x/clicks_late", f.setup).end == FetchEnd::kStopped);
        CHECK_FALSE(left(f.folder));
    }
    cancel = false;
    {
        Fixture f;
        f.setup.cancel = &cancel;
        f.setup.progress = [&](FetchStage stage, double share) {
            if (stage == FetchStage::kFetchingVideo && share > 0) cancel = true;
        };
        CHECK(FindSongVideo(kSong, f.setup).end == FetchEnd::kStopped);
        CHECK_FALSE(left(f.folder));
    }
    // a full disk, for the sound and for the picture
    for (const char* link : {"https://x/diskfull", "https://x/clicks_late_nopicture"}) {
        Fixture f;
        CHECK(FetchSongVideo(kSong, link, f.setup).end == FetchEnd::kFailed);
        CHECK_FALSE(left(f.folder));
    }
}

TEST_CASE("what an earlier band3 left half downloaded goes, but not what may still be downloading") {
    Fixture f;
    const fs::path work = f.folder / ".downloads";
    fs::create_directories(work);
    for (const char* name : {"othersong.picture.mp4.part", "another.again.sound.webm.part"})
        std::ofstream(work / name) << "x";
    fs::last_write_time(work / "othersong.picture.mp4.part",
                        fs::file_time_type::clock::now() - std::chrono::hours(48));
    REQUIRE(FindSongVideo(kSong, f.setup).end == FetchEnd::kDone);
    CHECK_FALSE(fs::exists(work / "othersong.picture.mp4.part"));
    CHECK(fs::exists(work / "another.again.sound.webm.part"));
}

TEST_CASE("a search asked for by hand replaces a video chosen by hand; one for many songs leaves it") {
    VideoJob job;
    CHECK(LeavesChosenVideo(job));
    job.fresh_lookup = true;
    CHECK_FALSE(LeavesChosenVideo(job));
    job.kind = VideoJob::Kind::kCheck;
    CHECK(LeavesChosenVideo(job));
    for (const VideoJob::Kind kind : {VideoJob::Kind::kLink, VideoJob::Kind::kFile}) {
        VideoJob chosen;
        chosen.kind = kind;
        CHECK_FALSE(LeavesChosenVideo(chosen));
    }
    // the search itself takes the chosen one's place, found and not chosen
    Fixture f;
    REQUIRE(UseVideoFile(kSong, Clip("music_video_red_blue.webm"), f.setup).video == f.folder / "masterofpuppets.webm");
    REQUIRE(FindIniValue(Read(f.Ini()), "video_pinned") == "1");
    REQUIRE(FindSongVideo(kSong, f.setup).end == FetchEnd::kDone);
    CHECK_FALSE(fs::exists(f.folder / "masterofpuppets.webm"));
    CHECK(fs::exists(f.folder / "masterofpuppets.mp4"));
    CHECK_FALSE(FindIniValue(Read(f.Ini()), "video_pinned"));
}

TEST_CASE("a search for another video doesn't fetch the one the song has again") {
    const char* title = "Metallica: Master of Puppets (Official Music Video)";
    // its link as a search gives it, and as one may be pasted
    for (const char* has : {"https://www.youtube.com/watch?v=offic0001", "https://youtu.be/offic0001?t=5"}) {
        Fixture f;
        f.Official({});
        f.setup.has_source = has;
        f.setup.results = {Result("offic0001", title, "Metallica", 517)};
        // only that one: it's kept, and the song isn't said to have no official video
        FetchResult r = FindSongVideo(kSong, f.setup);
        CHECK(r.end == FetchEnd::kNoVideo);
        CHECK(r.message.find("its video kept") != std::string::npos);
        CHECK(std::find(f.stages.begin(), f.stages.end(), FetchStage::kFetchingSound) == f.stages.end());
        REQUIRE(Find(r, "offic0001"));
        CHECK(Find(r, "offic0001")->problem == "the video it has");
        // with another, that's taken, the song's sound to match it by or not
        f.setup.results.push_back(Result("offic0002", title, "Metallica", 517, 1000));
        r = FindSongVideo(kSong, f.setup);
        CHECK(r.end == FetchEnd::kDone);
        CHECK(r.source == "https://www.youtube.com/watch?v=offic0002");
        f.song_sound = false;
        CHECK(FindSongVideo(kSong, f.setup).end == FetchEnd::kUnsynced);
    }
}

#endif
