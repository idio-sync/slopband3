#include "src/Video/video_search.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

namespace band3::video {

namespace {

// a Latin letter with an accent (Latin-1 and Latin Extended-A), as plain
// letters; nullptr for anything else
const char* Plain(char32_t c) {
    static constexpr struct {
        char32_t from, to;
        const char* plain;
    } kRanges[] = {
        {0xC0, 0xC5, "a"}, {0xC6, 0xC6, "ae"}, {0xC7, 0xC7, "c"}, {0xC8, 0xCB, "e"},
        {0xCC, 0xCF, "i"}, {0xD0, 0xD0, "d"},  {0xD1, 0xD1, "n"}, {0xD2, 0xD6, "o"},
        {0xD8, 0xD8, "o"}, {0xD9, 0xDC, "u"},  {0xDD, 0xDD, "y"}, {0xDF, 0xDF, "ss"},
        {0xE0, 0xE5, "a"}, {0xE6, 0xE6, "ae"}, {0xE7, 0xE7, "c"}, {0xE8, 0xEB, "e"},
        {0xEC, 0xEF, "i"}, {0xF0, 0xF0, "d"},  {0xF1, 0xF1, "n"}, {0xF2, 0xF6, "o"},
        {0xF8, 0xF8, "o"}, {0xF9, 0xFC, "u"},  {0xFD, 0xFD, "y"}, {0xFF, 0xFF, "y"},
        {0x100, 0x105, "a"}, {0x106, 0x10D, "c"}, {0x10E, 0x111, "d"}, {0x112, 0x11B, "e"},
        {0x11C, 0x123, "g"}, {0x124, 0x127, "h"}, {0x128, 0x131, "i"}, {0x134, 0x135, "j"},
        {0x136, 0x138, "k"}, {0x139, 0x142, "l"}, {0x143, 0x14B, "n"}, {0x14C, 0x151, "o"},
        {0x152, 0x153, "oe"}, {0x154, 0x159, "r"}, {0x15A, 0x161, "s"}, {0x162, 0x167, "t"},
        {0x168, 0x173, "u"}, {0x174, 0x175, "w"}, {0x176, 0x178, "y"}, {0x179, 0x17E, "z"},
    };
    for (const auto& r : kRanges)
        if (c >= r.from && c <= r.to) return r.plain;
    return nullptr;
}

// the next code point of UTF-8 text, from `at`; a stray byte as itself
char32_t Next(std::string_view s, size_t& at, size_t& length) {
    const auto b = static_cast<unsigned char>(s[at]);
    length = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
    if (at + length > s.size()) length = 1;
    char32_t c = length == 1 ? b : b & (0xFF >> (length + 1));
    for (size_t k = 1; k < length; k++) c = (c << 6) | (static_cast<unsigned char>(s[at + k]) & 0x3F);
    const char32_t out = c;
    at += length;
    return out;
}

std::vector<std::string> Words(std::string_view normalized) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at < normalized.size()) {
        const size_t space = normalized.find(' ', at);
        const size_t end = space == std::string_view::npos ? normalized.size() : space;
        if (end > at) out.emplace_back(normalized.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

// the words that matter for a match
std::vector<std::string> KeyWords(std::string_view text) {
    std::vector<std::string> out;
    for (std::string& w : Words(Normalized(text)))
        if (w != "the" && w != "a" && w != "an") out.push_back(std::move(w));
    return out;
}

// whether `phrase` is a whole word, or whole words, of normalized text
bool HasPhrase(std::string_view normalized, std::string_view phrase) {
    const std::string padded = " " + std::string(normalized) + " ";
    return padded.find(" " + std::string(phrase) + " ") != std::string::npos;
}

// in a bracketed part of a chart's title: what charts add
constexpr std::string_view kChartWords[] = {
    "2x",   "bass pedal", "rerecord", "re record", "rb3",       "rb2",      "rb4",
    "rbn",  "version",    "ver",      "feat",      "ft",        "featuring", "remaster",
    "remastered", "album", "radio edit", "single", "original", "explicit", "clean",
};
// ... unless it says what kind of take it is
constexpr std::string_view kTakeWords[] = {"live", "acoustic", "unplugged", "remix", "demo",
                                           "instrumental", "cover"};

// words in a video's title that say it's another kind of upload
constexpr std::string_view kOtherUploads[] = {
    "lyric",      "lyrics",       "visualizer", "visualiser", "live",       "cover",
    "karaoke",    "remix",        "sped up",    "slowed",     "8d",         "nightcore",
    "reaction",   "reacts",       "reacting",   "first time hearing", "first time listening",
    "playthrough", "rock band",   "full album", "tutorial",
    "lesson",     "instrumental", "backing track", "audio",   "how to play", "isolated",
    "drum cam",   "guitar cam",
    // a performance on a stage or a show: another take of the song
    "performs",   "performance",  "concert",    "tour",       "session",    "sessions",
    "unplugged",  "acoustic",     "festival",   "letterman",  "tonight show", "snl",
    "rockpalast",
};

// Someone else's take on the video, or it again with subtitles: held
// against a video but from the artist's own channel (Weird Al's are
// parodies; a label upscales its own)
constexpr std::string_view kOthersTakes[] = {
    "parody",     "fan made",     "fanmade",    "fan video",  "fan edit",   "unofficial",
    "tribute",    "upscaled",     "up scaled",  "recut",      "re cut",     "ai",
    "ai generated", "legendado",  "legendada",  "subtitulado", "sub espanol", "traducida",
    "letra",
};

// a chart's text with its escaped quotes (\q) as quotes
std::string Unescaped(std::string_view text) {
    std::string out(text);
    for (size_t at = 0; (at = out.find("\\q", at)) != std::string::npos;) out.replace(at, 2, "\"");
    return out;
}

// The channel's name as the artist's own: the same once "official", "vevo",
// "music", "tv", "band" and "channel" are taken off either end (and "the"
// and "and" out of both), or the start or end of the artist's name, five
// letters or more (Huey Lewis and the News' "hueylewisofficial", Dixie
// Chicks' "The Chicks"). Not a fan's channel that only starts with it
// ("BlondieClips").
bool OwnChannel(std::string_view artist_name, std::string_view channel_name) {
    const auto core = [](std::string_view text) {
        std::string out;
        for (const std::string& w : Words(Normalized(text)))
            if (w != "the" && w != "and") out += w;
        return out;
    };
    const std::string artist = core(artist_name);
    std::string channel = core(channel_name);
    if (artist.empty() || channel.empty()) return false;
    for (bool trimmed = true; trimmed;) {
        trimmed = false;
        for (std::string_view affix : {"official", "vevo", "music", "tv", "band", "channel"}) {
            if (channel.size() > affix.size() && channel.ends_with(affix) && channel != artist) {
                channel.resize(channel.size() - affix.size());
                trimmed = true;
            }
            if (channel.size() > affix.size() && channel.starts_with(affix) && channel != artist) {
                channel.erase(0, affix.size());
                trimmed = true;
            }
        }
    }
    if (channel == artist) return true;
    return channel.size() >= 5 && (artist.starts_with(channel) || artist.ends_with(channel));
}

}

std::string Normalized(std::string_view text) {
    std::string out;
    bool space = true;  // nothing yet, or a space last
    const auto add = [&](std::string_view s) {
        out += s;
        space = false;
    };
    const auto gap = [&] {
        if (!space) out += ' ';
        space = true;
    };
    for (size_t at = 0; at < text.size();) {
        size_t length = 0;
        const char32_t c = Next(text, at, length);
        if (c < 0x80) {
            const char a = char(c);
            if (a >= 'A' && a <= 'Z') add(std::string(1, char(a - 'A' + 'a')));
            else if ((a >= 'a' && a <= 'z') || (a >= '0' && a <= '9')) add(std::string(1, a));
            // Ke$ha, A$AP: an s
            else if (a == '$') add("s");
            else if (a == '&') {
                gap();
                add("and");
                gap();
            } else if (a != '\'') gap();
        } else if (c == 0x2019 || c == 0x2018) {
            // a curly apostrophe: dropped as a straight one is
        } else if (const char* p = Plain(c)) {
            add(p);
        } else if ((c >= 0x2000 && c <= 0x206F) || (c >= 0xA0 && c <= 0xBF) || c == 0xD7 ||
                   c == 0xF7 || (c >= 0x3000 && c <= 0x303F)) {
            // punctuation and spaces
            gap();
        } else {
            // other scripts' letters, as they are
            add(text.substr(at - length, length));
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string ChartTitle(std::string_view title) {
    std::string out;
    size_t at = 0;
    while (at < title.size()) {
        const char open = title[at];
        const char close = open == '(' ? ')' : open == '[' ? ']' : 0;
        const size_t end = close ? title.find(close, at + 1) : std::string_view::npos;
        if (end == std::string_view::npos) {
            out += open;
            at++;
            continue;
        }
        const std::string inner = Normalized(title.substr(at + 1, end - at - 1));
        const bool take = std::any_of(std::begin(kTakeWords), std::end(kTakeWords),
                                      [&](std::string_view w) { return HasPhrase(inner, w); });
        const bool chart = std::any_of(std::begin(kChartWords), std::end(kChartWords),
                                       [&](std::string_view w) { return HasPhrase(inner, w); });
        if (!chart || take) out += title.substr(at, end - at + 1);
        at = end + 1;
    }
    // "Song feat. Someone" outside brackets
    for (std::string_view feat : {" feat. ", " ft. ", " featuring "}) {
        const size_t f = out.find(feat);
        if (f != std::string::npos) out.erase(f);
    }
    // the spaces left where brackets were
    std::string tidy;
    for (const char c : out)
        if (c != ' ' || (!tidy.empty() && tidy.back() != ' ')) tidy += c;
    while (!tidy.empty() && tidy.back() == ' ') tidy.pop_back();
    return tidy;
}

std::string PlainQuery(const SongInfo& song) {
    return Unescaped(song.artist) + " " + ChartTitle(Unescaped(song.title));
}

std::string SearchQuery(const SongInfo& song) { return PlainQuery(song) + " official music video"; }

ScoredCandidate Score(const SongInfo& chart_song, const YtCandidate& video) {
    SongInfo song = chart_song;
    song.title = Unescaped(song.title);
    song.artist = Unescaped(song.artist);
    ScoredCandidate s;
    s.video = video;
    const std::string title = Normalized(video.title);
    const std::string channel = Normalized(video.channel);
    std::set<std::string> in_title, in_title_or_channel;
    for (std::string& w : Words(title)) in_title.insert(std::move(w));
    in_title_or_channel = in_title;
    for (std::string& w : Words(channel)) in_title_or_channel.insert(std::move(w));
    const auto share = [](const std::vector<std::string>& want, const std::set<std::string>& have) {
        if (want.empty()) return 0.0;
        size_t n = 0;
        for (const std::string& w : want) n += have.count(w);
        return double(n) / double(want.size());
    };

    // the song's title, and its artist, in the video's
    // a subtitle in brackets ("Relax (Come Fighting)") needn't be in it
    const auto bare = [](std::string_view t) {
        std::string out;
        int depth = 0;
        for (const char c : t) {
            if (c == '(' || c == '[') depth++;
            else if ((c == ')' || c == ']') && depth > 0) depth--;
            else if (depth == 0) out += c;
        }
        return out;
    };
    const double title_share = std::max(share(KeyWords(ChartTitle(song.title)), in_title),
                                        share(KeyWords(bare(ChartTitle(song.title))), in_title));
    const double artist_share = share(KeyWords(song.artist), in_title_or_channel);
    s.score += 0.4 * title_share;
    s.score += 0.2 * artist_share;
    // the artist's own channel, or their VEVO; a verified one (a label's, a
    // broadcaster's) a little
    const bool artists = OwnChannel(song.artist, video.channel);
    // without the song's title, another of the artist's songs; without a word
    // of the artist (nor theirs the channel), someone else's song of its name
    if (title_share < 0.5) {
        s.score -= 0.3;
        s.note = "its title isn't the song's";
    } else if (artist_share < 0.5 && !artists) {
        s.score -= 0.2;
        s.note = "nothing says it's " + song.artist + "'s";
    }
    if (artists) s.score += 0.15;
    else if (video.verified) s.score += 0.05;
    // "official video" said by anyone is cheap: re-uploaders put it in every title
    if (HasPhrase(title, "official video") || HasPhrase(title, "official music video") ||
        HasPhrase(title, "music video"))
        s.score += artists || video.verified ? 0.1 : 0.03;
    // a music video is often another edit than the album's: shorter, or with
    // an intro or a skit of its own (Thriller's runs 7 minutes past it), which
    // syncing in parts follows; only far off is it likely another song
    if (song.length_ms > 0 && video.duration > 0) {
        const double d = video.duration - song.length_ms / 1000.0;
        if (d >= -90 && d <= 300) s.score += 0.05;
        else if (d < -90) s.score -= std::min(0.3, (-d - 90) / 60 * 0.3);
        else s.score -= std::min(0.2, (d - 300) / 300 * 0.2);
        // a radio edit, most often: a single offset can't follow its cuts
        if (d < -30) s.note = std::format("{:.0f} s shorter than the song: likely another edit", -d);
    }

    const std::string own = Normalized(song.title) + " " + Normalized(song.artist);
    for (std::string_view word : kOtherUploads) {
        if (!HasPhrase(title, word) || HasPhrase(own, word)) continue;
        s.penalized = true;
        s.score -= 0.3;
        s.note = "\"" + std::string(word) + "\" in its title";
        break;
    }
    if (!artists && !s.penalized) {
        for (std::string_view word : kOthersTakes) {
            if (!HasPhrase(title, word) || HasPhrase(own, word)) continue;
            s.penalized = true;
            s.score -= 0.3;
            s.note = "\"" + std::string(word) + "\" in its title";
            break;
        }
    }
    const std::string about = Normalized(video.description);
    if (channel.ends_with(" topic") || channel == "topic" ||
        about.find("provided to youtube by") != std::string::npos ||
        about.find("auto generated by youtube") != std::string::npos) {
        s.rejected = true;
        s.note = "an art track (a still picture)";
    }
    return s;
}

std::vector<ScoredCandidate> Rank(const SongInfo& song, const std::vector<YtCandidate>& videos) {
    std::vector<ScoredCandidate> out;
    for (const YtCandidate& v : videos) out.push_back(Score(song, v));
    // how often each is watched, against the most-watched of those that could
    // be it: the official video's mostly far ahead of re-uploads of it
    int64_t most = 0;
    for (const ScoredCandidate& c : out)
        if (!c.penalized && !c.rejected && c.score >= kPlausibleScore) most = std::max(most, c.video.views);
    if (most > 0) {
        for (ScoredCandidate& c : out) {
            if (c.video.views <= 0) continue;
            const double behind = std::log10(double(most) / double(c.video.views));
            c.score += kViewsWeight * std::clamp(1.0 - behind / kViewsSpan, 0.0, 1.0);
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const ScoredCandidate& a, const ScoredCandidate& b) { return a.score > b.score; });
    return out;
}

bool CanAutoAccept(const ScoredCandidate& c) {
    return c.score >= kAutoAcceptScore && !c.penalized && !c.rejected;
}

std::vector<size_t> NearTies(const std::vector<ScoredCandidate>& ranked) {
    std::vector<size_t> out;
    const auto first = std::find_if(ranked.begin(), ranked.end(), CanAutoAccept);
    if (first == ranked.end()) return out;
    const double floor = first->score - kSameScore;
    for (size_t i = size_t(first - ranked.begin()); i < ranked.size() && out.size() < kMaxCompared; i++) {
        if (ranked[i].score < floor) break;
        if (CanAutoAccept(ranked[i])) out.push_back(i);
    }
    int64_t most = -1;
    for (const size_t i : out) most = std::max(most, ranked[i].video.views);
    if (most > 0) {
        std::erase_if(out, [&](size_t i) {
            const int64_t views = ranked[i].video.views;
            return views >= 0 && double(views) < double(most) * kMinViewsShare;
        });
    }
    if (out.size() < 2) out.clear();
    return out;
}

void PreferSharper(std::vector<ScoredCandidate>& ranked, const std::vector<size_t>& places, int max_height) {
    std::vector<ScoredCandidate> group;
    for (const size_t i : places) group.push_back(ranked[i]);
    const auto counted = [&](const ScoredCandidate& c) {
        return c.video.max_height <= 0 ? -1 : std::min(c.video.max_height, std::max(max_height, 1));
    };
    std::stable_sort(group.begin(), group.end(),
                     [&](const ScoredCandidate& a, const ScoredCandidate& b) { return counted(a) > counted(b); });
    for (size_t k = 0; k < places.size(); k++) ranked[places[k]] = std::move(group[k]);
}

}
