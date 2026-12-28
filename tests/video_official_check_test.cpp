// Checks the check of videos downloaded before band3 took only official music
// videos (src/Video/video_fetch.cpp's CheckDownloadedVideo): flagged only when
// YouTube Music answered and the video is neither its official upload nor a
// strong hit; left unchecked when it couldn't be asked; never for a video
// chosen by hand or not from a page. YouTube Music and yt-dlp are fakes.

#include <doctest/doctest.h>
#include <optional>
#include <string>
#include <vector>
#include "src/Video/video_fetch.h"
#include "src/Video/video_files.h"

using namespace band3::video;

namespace {

const SongInfo kLobster{"rocklobster", "Rock Lobster", "The B-52's", 303375};

YtCandidate Video(std::string id, std::string title, std::string channel, double duration, bool verified = false) {
    YtCandidate c;
    c.id = std::move(id);
    c.url = "https://www.youtube.com/watch?v=" + c.id;
    c.title = std::move(title);
    c.channel = std::move(channel);
    c.duration = duration;
    c.verified = verified;
    return c;
}

TriedCandidate Saved(const YtCandidate& c) {
    TriedCandidate t;
    t.candidate.video = c;
    return t;
}

VideoFile Downloaded(const YtCandidate& c) {
    VideoFile v;
    v.path = "rocklobster.mp4";
    v.source = c.url;
    return v;
}

// the fakes, counting their calls
struct Fakes {
    std::optional<YtMusicLookup> answer;  // none: YouTube Music unreachable
    std::optional<YtCandidate> page;      // none: yt-dlp can't read it
    int asked = 0, infos = 0;

    std::function<YtMusicLookup(const SongInfo&)> Lookup() {
        return [this](const SongInfo&) {
            asked++;
            if (answer) return *answer;
            YtMusicLookup l;
            l.error = "the network is down";
            return l;
        };
    }
    std::function<std::optional<YtCandidate>(std::string_view, std::string&)> Info() {
        return [this](std::string_view, std::string& error) {
            infos++;
            if (!page) error = "Video unavailable";
            return page;
        };
    }
    void Answer(std::vector<YtMusicVideo> videos) {
        YtMusicLookup l;
        l.ran = true;
        l.videos = std::move(videos);
        answer = l;
    }
};

const YtCandidate kFan = Video("fan00000001", "Rock Lobster - The B-52's", "Stixy Pa", 300);
const YtCandidate kRhino =
    Video("n4QSYx4wVQg", "The B-52's - Rock Lobster (Official Music Video)", "RHINO", 290, true);

}

TEST_CASE("a video chosen by hand, not from a page, or checked before isn't looked at") {
    Fakes f;
    f.Answer({});
    VideoFile pinned = Downloaded(kFan);
    pinned.pinned = true;
    CHECK(CheckDownloadedVideo(kLobster, pinned, {}, f.Lookup(), f.Info()).check == OfficialCheck::kSkipped);
    VideoFile dropped_in = Downloaded(kFan);
    dropped_in.source.clear();
    CHECK(CheckDownloadedVideo(kLobster, dropped_in, {}, f.Lookup(), f.Info()).check == OfficialCheck::kSkipped);
    VideoFile checked = Downloaded(kFan);
    checked.official.checked = true;
    CHECK(CheckDownloadedVideo(kLobster, checked, {}, f.Lookup(), f.Info()).check == OfficialCheck::kSkipped);
    CHECK(f.asked == 0);
    CHECK(f.infos == 0);
    CHECK(OfficialFlagValues({OfficialCheck::kSkipped}).empty());
}

TEST_CASE("a fan's upload is flagged once YouTube Music has answered, with why and whose") {
    Fakes f;
    f.Answer({{"other", "Rock Lobster", {"The B-52's"}, std::string(kYtMusicOfficial)}});
    f.page = kFan;
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(kFan), {Saved(kFan)}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kNotOfficial);
    CHECK(v.why == "not an official upload");
    CHECK(v.by == "Stixy Pa");
    // what was kept of it, from before "verified" was, is confirmed first
    CHECK(f.infos == 1);
    // the flag as the .ini keeps it
    const OfficialFlag flag = ParseOfficialFlag(WithIniValues("[song]\nvideo_source = x\n", OfficialFlagValues(v)));
    CHECK(flag.checked);
    CHECK(flag.not_official);
    CHECK(flag.why == "not an official upload");
    CHECK(flag.by == "Stixy Pa");
}

TEST_CASE("a live video of the song is flagged as live") {
    Fakes f;
    f.Answer({});
    const YtCandidate live = Video("live0000001", "The B-52's - Rock Lobster (Live 1980)", "Some Taper", 320);
    f.page = live;
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(live), {}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kNotOfficial);
    CHECK(v.why == "live");
}

TEST_CASE("YouTube Music's official upload of the song isn't flagged") {
    Fakes f;
    const YtCandidate own = Video("omv00000001", "Rock Lobster", "B52sVEVO", 300);
    f.Answer({{"omv00000001", "Rock Lobster", {"The B-52's"}, std::string(kYtMusicOfficial)}});
    f.page = own;
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(own), {Saved(own)}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kOfficial);
    CHECK(f.infos == 0);
    // checked, nothing flagged
    const OfficialFlag flag = ParseOfficialFlag(
        WithIniValues("[song]\nvideo_not_official = 1\nvideo_not_official_why = live\n", OfficialFlagValues(v)));
    CHECK(flag.checked);
    CHECK_FALSE(flag.not_official);
}

TEST_CASE("an official upload whose YouTube title is another take's, by yt-dlp, is flagged") {
    Fakes f;
    // YouTube Music calls it the song; yt-dlp's title says it's a live take
    const YtCandidate live = Video("omvlive0001", "The B-52's - Rock Lobster (Live at the Capitol)", "The B-52's", 300);
    f.Answer({{"omvlive0001", "Rock Lobster", {"The B-52's"}, std::string(kYtMusicOfficial)}});
    f.page = live;
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(live), {}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kNotOfficial);
    CHECK(v.why == "live");
}

TEST_CASE("a strong hit isn't flagged, from the song's saved candidates without asking yt-dlp") {
    Fakes f;
    f.Answer({});
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(kRhino), {Saved(kRhino)}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kOfficial);
    CHECK(f.infos == 0);
}

TEST_CASE("the artist's own upload of the song isn't flagged, though nothing calls it official") {
    Fakes f;
    f.Answer({});
    const YtCandidate own = Video("own00000001", "The B-52's - Rock Lobster", "The B-52's", 300, true);
    CHECK(CheckDownloadedVideo(kLobster, Downloaded(own), {Saved(own)}, f.Lookup(), f.Info()).check ==
          OfficialCheck::kOfficial);
}

TEST_CASE("a strong hit kept from before \"verified\" was is cleared by yt-dlp's word, not flagged") {
    Fakes f;
    f.Answer({});
    YtCandidate old = kRhino;
    old.verified = false;  // as a status file from before reads it
    f.page = kRhino;
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(kRhino), {Saved(old)}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kOfficial);
    CHECK(f.infos == 1);
}

TEST_CASE("a video not among the saved candidates is described by yt-dlp, once") {
    Fakes f;
    f.Answer({});
    f.page = kRhino;
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(kRhino), {Saved(kFan)}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kOfficial);
    CHECK(f.infos == 1);
}

TEST_CASE("when YouTube Music can't be asked, nothing is flagged and it's left for a later pass") {
    Fakes f;
    f.page = kFan;
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(kFan), {Saved(kFan)}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kUnchecked);
    CHECK(v.why.find("the network is down") != std::string::npos);
    CHECK(OfficialFlagValues(v).empty());
}

TEST_CASE("when yt-dlp can't describe it, nothing is flagged") {
    Fakes f;
    f.Answer({});
    // not among the saved candidates
    CHECK(CheckDownloadedVideo(kLobster, Downloaded(kFan), {}, f.Lookup(), f.Info()).check ==
          OfficialCheck::kUnchecked);
    // among them, but a flag isn't confirmed
    const OfficialVerdict v = CheckDownloadedVideo(kLobster, Downloaded(kFan), {Saved(kFan)}, f.Lookup(), f.Info());
    CHECK(v.check == OfficialCheck::kUnchecked);
    CHECK(v.why.find("Video unavailable") != std::string::npos);
}

TEST_CASE("YouTube Music's official upload is cleared without yt-dlp, though yt-dlp can't describe it") {
    Fakes f;
    f.Answer({{"omv00000001", "Rock Lobster", {"The B-52's"}, std::string(kYtMusicOfficial)}});
    VideoFile v;
    v.source = "https://youtu.be/omv00000001";
    CHECK(CheckDownloadedVideo(kLobster, v, {}, f.Lookup(), f.Info()).check == OfficialCheck::kOfficial);
}
