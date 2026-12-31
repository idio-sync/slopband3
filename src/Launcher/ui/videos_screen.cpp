#include "videos_screen.h"
#include <SDL3/SDL_misc.h>
#include "src/sdk_compat/filesystem.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include "hub_model.h"
#include "keyboard_panel.h"
#include "src/Launcher/launcher_style.h"
#include "src/Video/video_fetch.h"
#include "src/Video/video_job_state.h"
#include "src/Video/video_jobs.h"
#include "src/settings.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace fs = std::filesystem;
using State = VideoLibrary::State;

namespace {

constexpr float kLeft = 40, kRight = 890, kTop = 140, kBottom = 652;
constexpr float kBandHeight = 34, kRowHeight = 40, kRowPitch = 41, kGap = 6;
constexpr float kBodyLeft = 932, kBodyWidth = 298;

constexpr const char* kFilterNames[] = {"All songs",  "No video",  "Has video",         "Not synced",
                                        "Not sure",   "Under 720p", "To review",        "No official video",
                                        "Flagged",    "Failed",    "Unmatched files"};
// a video under this many lines is offered a sharper copy
constexpr int kSharpLines = 720;
constexpr const char* kSortNames[] = {"Title", "Artist"};

// a music video's size, in MB, for a few minutes at each height: for the
// batch's estimate only
int MegabytesAt(int height) {
    return height <= 480 ? 20 : height <= 720 ? 45 : height <= 1080 ? 90 : height <= 1440 ? 180 : 350;
}

// a length as m:ss
std::string Length(double seconds) {
    const int total = int(std::lround(seconds));
    return std::format("{}:{:02}", total / 60, total % 60);
}

// a view count, rounded as YouTube shows it
std::string Views(int64_t views) {
    if (views >= 1'000'000'000) return std::format("{:.1f}B views", double(views) / 1e9);
    if (views >= 10'000'000) return std::format("{}M views", views / 1'000'000);
    if (views >= 1'000'000) return std::format("{:.1f}M views", double(views) / 1e6);
    if (views >= 1'000) return std::format("{}K views", views / 1'000);
    return std::format("{} views", views);
}

std::string Letter(std::string_view title) {
    for (const char c : title) {
        if (std::isalpha(static_cast<unsigned char>(c))) {
            return std::string(1, char(std::toupper(static_cast<unsigned char>(c))));
        }
        if (std::isdigit(static_cast<unsigned char>(c))) return "1 2 3";
        if (c != ' ' && c != '(' && c != '\'' && c != '"') break;
    }
    return "#";
}

const char* StateText(State state) {
    switch (state) {
    case State::kSynced: return "Synced";
    case State::kNotSure: return "Not sure";
    case State::kSetByHand: return "Manual";
    case State::kNotSynced: return "Not synced";
    case State::kFinding: return "Finding";
    case State::kWaiting: return "Waiting";
    case State::kToReview: return "To review";
    case State::kFailed: return "Failed";
    case State::kNoOfficial: return "No official video";
    case State::kNoneFound: return "None found";
    case State::kNoVideo: return "No video";
    }
    return "";
}

ImU32 StateColor(State state) {
    switch (state) {
    case State::kSynced: return color::kGood;
    case State::kNotSure:
    case State::kNotSynced:
    case State::kNoOfficial:
    case State::kToReview: return color::kWarn;
    case State::kSetByHand: return color::kSoft;
    case State::kFinding: return color::kInfo;
    case State::kFailed: return color::kBad;
    default: return IM_COL32(142, 147, 163, 255);
    }
}


void OpenFile(const fs::path& file) {
    SDL_OpenURL(("file:///" + rex::string::PathToUTF8(file.generic_wstring())).c_str());
}

}

VideosScreen::VideosScreen(Skin& skin, VideosHost host) : skin_(skin), host_(std::move(host)) {}

void VideosScreen::Show() {
    input_.Show();
    box_.reset();
    typing_link_.reset();
    // the cursor starts on the first row that can do something now
    selected_ = 0;
    int pick = 0;
    for (const Item& item : Items()) {
        if (!Pickable(item.kind)) continue;
        if (!item.blocked) {
            selected_ = pick;
            break;
        }
        pick++;
    }
}

std::vector<std::pair<const VideoLibrary::Song*, int>> VideosScreen::LowResSongs() const {
    std::vector<std::pair<const VideoLibrary::Song*, int>> out;
    for (const VideoLibrary::Song& s : library_.Songs()) {
        if (s.video < 0) continue;
        const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
        if (v.pinned) continue;
        const auto size = thumbs_.SizeOf(v.path, v.written);
        if (!size) continue;
        const int lines = std::min(size->width, size->height);
        if (lines < kSharpLines) out.emplace_back(&s, lines);
    }
    return out;
}

const VideoLibrary::Video* VideosScreen::Flagged(const VideoLibrary::Song& s) const {
    if (s.video < 0) return nullptr;
    const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
    return (v.official.not_official && !v.pinned) || v.wrong_sound ? &v : nullptr;
}

void VideosScreen::ShowBox(Box box) {
    box_ = std::move(box);
    box_frame_ = ImGui::GetFrameCount();
}

std::vector<VideosScreen::Item> VideosScreen::Items() const {
    std::vector<Item> out;
    const video::VideoJobsProgress p = video::VideoJobsNow();
    if (p.running || p.waiting > 0) {
        out.push_back({Item::kFindAll, std::format("Finding videos: {} of {}", p.done, p.total), -1,
                       p.paused ? "Resume" : "Pause"});
    } else {
        // what it waits on, before it can run
        const video::YtDlpState yt = video::YtDlpNow(false);
        const char* waits = library_.Songs().empty()           ? "Launch game once first"
                            : !yt.checking && yt.version.empty() ? "Needs yt-dlp"
                                                                 : "";
        out.push_back({Item::kFindAll, "Find missing videos", -1, *waits ? waits : "Start", *waits != 0});
    }
    // an import's own footage, for its songs without a video: only when chosen
    const auto collections = library_.SuggestedCollections();
    for (size_t c = 0; c < collections.size(); c++) {
        const size_t count = library_.SuggestedSongs(collections[c]).size();
        out.push_back({Item::kSuggested, "Get " + std::string(collections[c]), int(c),
                       count ? std::format("{} {}", Thousands(count), count == 1 ? "song" : "songs") : "All set",
                       count == 0});
    }
    // while there's no yt-dlp, a row to get it, not only Y on Find
    if (const video::YtDlpState yt = video::YtDlpNow(false); !yt.checking && yt.version.empty()) {
        out.push_back({Item::kGetYtDlp, "Get yt-dlp"});
    }
    out.push_back({Item::kSettings, "Video settings"});
    out.push_back({Item::kFolder, "Open videos folder"});
    out.push_back({Item::kFilter, "Show"});
    out.push_back({Item::kSort, "Sort by"});
    if (filter_ == Filter::kLowRes) {
        const size_t count = LowResSongs().size();
        out.push_back({Item::kSharper, "Find sharper copies", -1,
                       count ? std::format("{} {}", Thousands(count), count == 1 ? "video" : "videos")
                             : "None under 720p",
                       count == 0});
    }
    if (filter_ == Filter::kWith) out.push_back({Item::kRepick, "Re-check with updated ranking", -1, "Check"});
    if (filter_ == Filter::kWith || filter_ == Filter::kNotSynced) {
        if (const VideoLibrary::SyncAllProgress p = library_.SyncAllNow(); p.running) {
            out.push_back({Item::kSyncAll, std::format("Syncing videos: {} of {}", p.done, p.total), -1, "Stop"});
        } else {
            const size_t count = library_.UnsyncedVideos().size();
            out.push_back({Item::kSyncAll, "Sync unsynced videos", -1,
                           count ? std::format("{} {}", Thousands(count), count == 1 ? "video" : "videos")
                                 : "All synced",
                           count == 0});
        }
    }
    const auto& songs = library_.Songs();
    const auto& videos = library_.Videos();
    if (filter_ == Filter::kUnmatched) {
        out.push_back({Item::kLetter, "Unmatched files", -1,
                       std::to_string(library_.Unmatched().size())});
        for (const int i : library_.Unmatched()) {
            out.push_back({Item::kUnmatched, rex::string::PathToUTF8(videos[size_t(i)].path.filename()), i});
        }
        if (library_.Unmatched().empty()) out.push_back({Item::kEmpty, "All video files match a song in your library."});
        return out;
    }
    std::string letter;
    // the letter band being counted: none before the first song
    size_t band = SIZE_MAX;
    int band_songs = 0, band_videos = 0;
    const auto close_band = [&] {
        if (band < out.size()) {
            out[band].right = std::format("{} {} - {} {}", band_songs, band_songs == 1 ? "song" : "songs",
                                          band_videos, band_videos == 1 ? "video" : "videos");
        }
    };
    // the library's are by title; by artist, each artist's by title
    std::vector<int> order(songs.size());
    for (int i = 0; i < int(order.size()); i++) order[size_t(i)] = i;
    if (sort_ == Sort::kArtist) {
        const auto lower = [](std::string_view text) {
            std::string out(text);
            for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
            return out;
        };
        std::vector<std::string> keys;
        keys.reserve(songs.size());
        for (const VideoLibrary::Song& s : songs) keys.push_back(lower(s.artist));
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return keys[size_t(a)] < keys[size_t(b)]; });
    }
    for (const int i : order) {
        const VideoLibrary::Song& s = songs[size_t(i)];
        const State state = library_.StateOf(s);
        const auto low_res = [&] {
            if (s.video < 0) return false;
            const VideoLibrary::Video& v = videos[size_t(s.video)];
            const auto size = thumbs_.SizeOf(v.path, v.written);
            return size && std::min(size->width, size->height) < kSharpLines;
        };
        const bool shown = filter_ == Filter::kAll || (filter_ == Filter::kWithout && s.video < 0) ||
                           (filter_ == Filter::kWith && s.video >= 0) ||
                           (filter_ == Filter::kNotSynced && state == State::kNotSynced) ||
                           (filter_ == Filter::kNotSure && state == State::kNotSure) ||
                           (filter_ == Filter::kLowRes && low_res()) ||
                           (filter_ == Filter::kToReview && state == State::kToReview) ||
                           (filter_ == Filter::kNoOfficial && state == State::kNoOfficial) ||
                           (filter_ == Filter::kFlagged && Flagged(s)) ||
                           (filter_ == Filter::kFailed && state == State::kFailed);
        if (!shown) continue;
        const std::string l = Letter(sort_ == Sort::kArtist ? s.artist : s.title);
        if (l != letter) {
            close_band();
            letter = l;
            band = out.size();
            band_songs = band_videos = 0;
            out.push_back({Item::kLetter, l});
        }
        band_songs++;
        band_videos += s.video >= 0;
        out.push_back({Item::kSong, s.title, i});
    }
    close_band();
    if (songs.empty()) {
        out.push_back({Item::kEmpty, "No songs yet. Launch the game once so band3 can list your library."});
    } else if (letter.empty()) {
        out.push_back({Item::kEmpty, "No matching songs"});
    }
    return out;
}

bool VideosScreen::NeedsYtDlp() {
    const video::YtDlpState yt = video::YtDlpNow(false);
    if (yt.checking || !yt.version.empty()) return false;
    ShowBox(Box{.title = "yt-dlp required",
                .lines = {yt.problem.empty() ? "yt-dlp wasn't found on this PC." : yt.problem + ".",
                          "Install yt-dlp, then point to it in Settings > Music Videos or add it to PATH."},
                .options = {"Get yt-dlp", "Check again", "Cancel"},
                .cancel = 2,
                .chosen = [](int choice) {
                    if (choice == 0) SDL_OpenURL("https://github.com/yt-dlp/yt-dlp#installation");
                    if (choice == 1) video::YtDlpNow(true);
                }});
    return true;
}

// a search the player asked for: it asks YouTube Music again
static video::VideoJob SearchedByHand() {
    video::VideoJob job;
    job.fresh_lookup = true;
    return job;
}

void VideosScreen::FindFor(int song, video::VideoJob job) {
    if (NeedsYtDlp()) return;
    const VideoLibrary::Song& s = library_.Songs()[size_t(song)];
    if (s.video < 0) {
        library_.Find(s, std::move(job));
        return;
    }
    // a song with a video asks first: the old one stays until the new one's in
    const std::string file = rex::string::PathToUTF8(library_.Videos()[size_t(s.video)].path.filename());
    ShowBox(Box{.title = "Replace video?",
                .lines = {file + " will be kept until the new video is ready."},
                .options = {"Replace", "Keep current"},
                .cancel = 1,
                .chosen = [this, song, job = std::move(job)](int choice) mutable {
                    if (choice == 0) library_.Find(library_.Songs()[size_t(song)], std::move(job));
                }});
}

void VideosScreen::Options(int song) {
    const VideoLibrary::Song& s = library_.Songs()[size_t(song)];
    const auto status = video::SongVideoStatusOf(s.shortname);
    const bool results = status && !status->candidates.empty();
    std::vector<std::string> options;
    std::vector<std::function<void()>> actions;
    const auto add = [&](std::string label, std::function<void()> action) {
        options.push_back(std::move(label));
        actions.push_back(std::move(action));
    };
    if (s.video >= 0) {
        const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
        const fs::path path = v.path;
        // not its official music video, or its sound not the song's: what the panel offers, first
        if (Flagged(s)) {
            add("Find official video", [this, song] {
                if (NeedsYtDlp()) return;
                library_.FindOfficial(library_.Songs()[size_t(song)]);
            });
            add("Keep current", [this, song] {
                const auto& sg = library_.Songs()[size_t(song)];
                if (sg.video >= 0) library_.KeepVideo(library_.Videos()[size_t(sg.video)]);
            });
        }
        add("Play video", [path] { OpenFile(path); });
        add("Sync again", [this, song] {
            const auto& sg = library_.Songs()[size_t(song)];
            if (sg.video >= 0) library_.Sync(library_.Videos()[size_t(sg.video)]);
        });
        if (v.result && v.result->found && !v.result->confident) {
            add("Accept guess", [this, song] {
                const auto& sg = library_.Songs()[size_t(song)];
                if (sg.video >= 0) {
                    library_.UseGuess(const_cast<VideoLibrary::Video&>(library_.Videos()[size_t(sg.video)]));
                }
            });
        }
        if (!v.segments.empty()) {
            add("Merge into one offset", [this, song] {
                const auto& sg = library_.Songs()[size_t(song)];
                if (sg.video >= 0) {
                    library_.MergeParts(const_cast<VideoLibrary::Video&>(library_.Videos()[size_t(sg.video)]));
                }
            });
        }
        add("Search again", [this, song] { FindFor(song, SearchedByHand()); });
    } else {
        const bool no_official = status && status->end == video::FetchEnd::kNoOfficial;
        // the candidates first: they're what the panel shows
        if (no_official && results) add("Choose from results", [this, song] { ChooseResult(song); });
        add(no_official ? "Search again" : "Find video",
            [this, song] { FindFor(song, SearchedByHand()); });
    }
    if (results && !(s.video < 0 && status->end == video::FetchEnd::kNoOfficial)) {
        add("Choose from results", [this, song] { ChooseResult(song); });
    }
    // its game's footage, unless it's the video it has; that one at another
    // offset than the one measured, put back to it
    if (s.suggested && s.video >= 0 && library_.Videos()[size_t(s.video)].source == s.suggested->url) {
        const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
        if (s.suggested->offset && (!v.offset || std::abs(*v.offset - *s.suggested->offset) > 0.005)) {
            add("Use measured offset", [this, song] {
                const auto& sg = library_.Songs()[size_t(song)];
                if (sg.video >= 0 && sg.suggested && sg.suggested->offset) {
                    library_.SetOffset(const_cast<VideoLibrary::Video&>(library_.Videos()[size_t(sg.video)]),
                                       int(std::lround(*sg.suggested->offset * 1000.0)));
                }
            });
        }
    } else if (s.suggested) {
        add("Use " + std::string(s.suggested->collection) + (s.suggested->whole ? "" : " (medley)"),
            [this, song] {
                video::VideoJob job;
                job.kind = video::VideoJob::Kind::kLink;
                job.link = library_.Songs()[size_t(song)].suggested->url;
                job.offset = library_.Songs()[size_t(song)].suggested->offset;
                FindFor(song, std::move(job));
            });
    }
    add("Paste URL", [this, song] {
        typing_link_ = song;
        keyboard_.Open("");
        ShowSteamKeyboard();
    });
    add("Choose file", [this, song] { library_.PickFile(library_.Songs()[size_t(song)]); });
    if (s.video >= 0) {
        const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
        if (!v.source.empty()) {
            const std::string url = v.source;
            add("Open video page", [url] { SDL_OpenURL(url.c_str()); });
        }
        add("Delete video", [this, song] {
            const auto& sg = library_.Songs()[size_t(song)];
            if (sg.video < 0) return;
            const std::string file = rex::string::PathToUTF8(library_.Videos()[size_t(sg.video)].path.filename());
            ShowBox(Box{.title = "Delete video?",
                        .lines = {file + " and its offset will be removed.",
                                  "Choosing \"Delete & skip in batch\" keeps batch searches from re-downloading it."},
                        .options = {"Delete", "Delete & skip in batch", "Keep"},
                        .selected = 2,
                        .cancel = 2,
                        .chosen = [this, song](int choice) {
                            const auto& sg2 = library_.Songs()[size_t(song)];
                            if (choice <= 1 && sg2.video >= 0) {
                                library_.Delete(library_.Videos()[size_t(sg2.video)], sg2.shortname,
                                                choice == 1);
                            }
                        }});
        });
    }
    options.push_back("Cancel");
    const int cancel = int(options.size()) - 1;
    Box box{.title = s.title,
            .options = std::move(options),
            .cancel = cancel,
            .chosen = [actions = std::move(actions)](int choice) {
                if (choice < int(actions.size())) actions[size_t(choice)]();
            }};
    // its video's picture, whichever choice is picked
    if (s.video >= 0) {
        const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
        box.picture = [this, path = v.path, written = v.written](int) {
            return AsPicture(thumbs_.OfFile(path, written));
        };
    }
    ShowBox(std::move(box));
}

void VideosScreen::ChooseResult(int song) {
    const VideoLibrary::Song& s = library_.Songs()[size_t(song)];
    const auto status = video::SongVideoStatusOf(s.shortname);
    if (!status || status->candidates.empty()) return;
    std::vector<std::string> options;
    std::vector<std::string> details;
    std::vector<std::string> urls;
    std::vector<video::YtCandidate> shown;
    for (const video::TriedCandidate& t : status->candidates) {
        if (options.size() >= 6) break;
        const video::YtCandidate& c = t.candidate.video;
        options.push_back(c.title);
        // what tells the results apart besides their titles
        std::vector<std::string> parts;
        if (!c.channel.empty()) parts.push_back(c.verified ? c.channel + " (verified)" : c.channel);
        if (c.duration > 0) {
            // how far it runs from the song: an intro or an outro of its own
            const double off = s.length_ms > 0 ? c.duration - s.length_ms / 1000.0 : 0.0;
            parts.push_back(std::abs(off) >= 2 ? std::format("{} ({:+.0f} s)", Length(c.duration), off)
                                               : Length(c.duration));
        }
        if (c.max_height > 0) parts.push_back(std::to_string(c.max_height) + "p");
        if (c.views >= 0) parts.push_back(Views(c.views));
        if (!t.candidate.note.empty()) parts.push_back(t.candidate.note);
        // why it isn't the song's official music video, and which are
        if (!t.not_official.empty() && t.not_official != t.candidate.note) parts.push_back(t.not_official);
        if (t.official) parts.push_back("official upload");
        std::string line;
        for (const std::string& part : parts) line += (line.empty() ? "" : "  \xC2\xB7  ") + part;
        details.push_back(std::move(line));
        urls.push_back(c.url);
        shown.push_back(c);
    }
    options.push_back("Cancel");
    const int cancel = int(options.size()) - 1;
    std::string lead = status->end == video::FetchEnd::kNoOfficial
                           ? "No official music video found. Your pick will be checked against the song, "
                             "downloaded, synced, and kept."
                           : "Top search results. Your pick will be downloaded and synced.";
    if (s.length_ms > 0) lead = std::format("{} by {} ({}). ", s.title, s.artist, Length(s.length_ms / 1000.0)) + lead;
    ShowBox(Box{.title = "Choose a video",
                .lines = {std::move(lead)},
                .options = std::move(options),
                .details = std::move(details),
                .cancel = cancel,
                .chosen = [this, song, urls](int choice) {
                    if (choice >= int(urls.size())) return;
                    video::VideoJob job;
                    job.kind = video::VideoJob::Kind::kLink;
                    job.link = urls[size_t(choice)];
                    FindFor(song, std::move(job));
                },
                // the result picked's picture; none for Cancel
                .picture = [this, shown](int selected) -> std::optional<BoxPicture> {
                    if (selected < 0 || selected >= int(shown.size())) return std::nullopt;
                    const Thumbnail t = thumbs_.OfResult(shown[size_t(selected)]);
                    if (t.state == Thumbnail::State::kNone) return BoxPicture{.note = "No thumbnail"};
                    return AsPicture(t);
                },
                // a look at it first, in the browser
                .secondary_label = "Open in browser",
                .secondary = [urls](int selected) {
                    if (selected >= 0 && selected < int(urls.size())) SDL_OpenURL(urls[size_t(selected)].c_str());
                }});
}

void VideosScreen::Jump(int direction) {
    // to the next (or this, then the previous) letter band's first song
    const std::vector<Item> items = Items();
    std::vector<int> pickable;
    for (int i = 0; i < int(items.size()); i++) {
        if (Pickable(items[size_t(i)].kind)) pickable.push_back(i);
    }
    if (pickable.empty()) return;
    const int at = pickable[size_t(std::clamp(selected_, 0, int(pickable.size()) - 1))];
    int band = -1;
    if (direction > 0) {
        for (int i = at + 1; i < int(items.size()); i++) {
            if (items[size_t(i)].kind == Item::kLetter) {
                band = i;
                break;
            }
        }
    } else {
        int seen = 0;
        for (int i = at; i >= 0; i--) {
            if (items[size_t(i)].kind != Item::kLetter) continue;
            // the band this song is under first, unless it's its first song
            if (++seen == 2 || (seen == 1 && i + 1 != at)) {
                band = i;
                break;
            }
        }
    }
    if (band < 0) return;
    for (int k = 0; k < int(pickable.size()); k++) {
        if (pickable[size_t(k)] > band) {
            selected_ = k;
            reveal_ = true;
            return;
        }
    }
}

void VideosScreen::Activate(const Item& item) {
    switch (item.kind) {
    case Item::kFindAll: {
        const video::VideoJobsProgress p = video::VideoJobsNow();
        if (p.running || p.waiting > 0) {
            video::PauseVideoJobs(!p.paused);
            return;
        }
        if (library_.Songs().empty()) {
            ShowBox(Box{.title = "No songs yet",
                        .lines = {"Launch the game once so band3 can list your library, then come back here."},
                        .options = {"OK"},
                        .cancel = 0});
            return;
        }
        if (NeedsYtDlp()) return;
        const size_t count = library_.BatchSongs().size();
        if (count == 0) {
            ShowBox(Box{.title = "All songs covered",
                        .lines = {"Every song already has a video, wasn't found, has no official video, or is waiting for review."},
                        .options = {"OK"},
                        .cancel = 0});
            return;
        }
        const int height = REXCVAR_GET(music_video_max_height);
        const double gb = double(count) * MegabytesAt(height) / 1000.0;
        std::vector<std::string> lines = {
            std::format("Estimated size at {}p: ~{:.1f} GB (one song at a time, continues in the background while you play).", height, gb)};
        const auto folders = host_.folders ? host_.folders() : std::vector<fs::path>{};
        if (!folders.empty()) {
            std::error_code ec;
            const fs::space_info space = fs::space(folders.front().root_path(), ec);
            if (!ec) lines.push_back(std::format("{:.0f} GB free on the target drive.", double(space.available) / 1e9));
        }
        ShowBox(Box{.title = std::format("Find videos for {} songs?", Thousands(count)),
                    .lines = std::move(lines),
                    .options = {"Start", "Cancel"},
                    .cancel = 1,
                    .chosen = [this](int choice) {
                        if (choice == 0) library_.FindBatch();
                    }});
        return;
    }
    case Item::kSuggested: {
        const auto collections = library_.SuggestedCollections();
        if (item.index < 0 || item.index >= int(collections.size())) return;
        const std::string collection(collections[size_t(item.index)]);
        const size_t count = library_.SuggestedSongs(collection).size();
        if (count == 0) {
            ShowBox(Box{.title = "All songs have videos",
                        .lines = {"Existing videos aren't replaced automatically. You can switch individual songs from their options."},
                        .options = {"OK"},
                        .cancel = 0});
            return;
        }
        if (NeedsYtDlp()) return;
        const int height = REXCVAR_GET(music_video_max_height);
        ShowBox(Box{.title = std::format("Get {} for {} {}?", collection, Thousands(count), count == 1 ? "song" : "songs"),
                    .lines = {"Downloads and syncs each song's venue video one at a time. Existing videos are kept.",
                              std::format("Estimated size at {}p: ~{:.1f} GB.", height,
                                          double(count) * MegabytesAt(height) / 1000.0)},
                    .options = {"Download", "Cancel"},
                    .cancel = 1,
                    .chosen = [this, collection](int choice) {
                        if (choice == 0) library_.FetchSuggested(collection);
                    }});
        return;
    }
    case Item::kSyncAll: {
        if (library_.SyncAllNow().running) {
            library_.StopSyncAll();
            return;
        }
        const size_t count = library_.UnsyncedVideos().size();
        if (count == 0) {
            ShowBox(Box{.title = "All videos synced",
                        .lines = {"Manual offsets and \"Not sure\" videos are left as they are."},
                        .options = {"OK"},
                        .cancel = 0});
            return;
        }
        if (library_.Syncing()) {
            ShowBox(Box{.title = "Sync in progress",
                        .lines = {"Wait for the current video to finish syncing first."},
                        .options = {"OK"},
                        .cancel = 0});
            return;
        }
        ShowBox(Box{.title = std::format("Sync {} {}?", Thousands(count), count == 1 ? "video" : "videos"),
                    .lines = {"Matches each video's audio to its song one at a time (no downloads). Confident matches "
                              "are saved; uncertain ones are marked \"Not sure\" for review.",
                              "Make sure the drive holding your song packages is connected."},
                    .options = {"Sync", "Cancel"},
                    .cancel = 1,
                    .chosen = [this](int choice) {
                        if (choice == 0) library_.SyncAll();
                    }});
        return;
    }
    case Item::kRepick: {
        std::vector<VideoLibrary::Repick> picks = library_.PicksToChange();
        if (picks.empty()) {
            ShowBox(Box{.title = "All picks up to date",
                        .lines = {"Every song's cached search results still pick its current video under the updated ranking."},
                        .options = {"OK"},
                        .cancel = 0});
            return;
        }
        if (NeedsYtDlp()) return;
        std::vector<std::string> lines = {
            "Under the updated ranking (preferring official artist uploads and higher view counts), these songs have a "
            "better cached match. Each replacement is downloaded and only replaces the old file if its audio matches."};
        for (size_t i = 0; i < picks.size() && i < 4; i++) {
            const VideoLibrary::Repick& p = picks[i];
            lines.push_back(std::format("{}: \"{}\" ({})", p.song->title, p.now.title, p.now.channel));
        }
        if (picks.size() > 4) lines.push_back(std::format("...and {} more.", picks.size() - 4));
        ShowBox(Box{.title = std::format("Replace {} {}?", Thousands(picks.size()),
                                         picks.size() == 1 ? "video" : "videos"),
                    .lines = std::move(lines),
                    .options = {"Replace", "Cancel"},
                    .cancel = 1,
                    .chosen = [this](int choice) {
                        // read again: the list may have changed while the box was up
                        if (choice == 0) library_.ChangePicks(library_.PicksToChange());
                    }});
        return;
    }
    case Item::kSharper: {
        const auto songs = LowResSongs();
        if (songs.empty()) {
            ShowBox(Box{.title = "No videos under 720p",
                        .lines = {"Manually chosen videos and unread files are skipped."},
                        .options = {"OK"},
                        .cancel = 0});
            return;
        }
        if (NeedsYtDlp()) return;
        const int height = REXCVAR_GET(music_video_max_height);
        ShowBox(Box{.title = std::format("Find sharper copies for {} {}?", Thousands(songs.size()),
                                         songs.size() == 1 ? "video" : "videos"),
                    .lines = {std::format("Searches for higher-resolution copies (up to {}p). Replacements only swap "
                                          "in if their audio matches and syncs. Manually chosen videos are skipped.",
                                          height),
                              std::format("Estimated max size: ~{:.1f} GB (one song at a time, continues while you play).",
                                          double(songs.size()) * MegabytesAt(height) / 1000.0)},
                    .options = {"Start", "Cancel"},
                    .cancel = 1,
                    .chosen = [this](int choice) {
                        if (choice == 0) library_.FindSharper(LowResSongs());
                    }});
        return;
    }
    case Item::kGetYtDlp: NeedsYtDlp(); return;
    case Item::kSettings:
        if (host_.settings) host_.settings();
        return;
    case Item::kFolder: {
        const auto folders = host_.folders ? host_.folders() : std::vector<fs::path>{};
        if (!folders.empty()) {
            std::error_code ec;
            fs::create_directories(folders.front(), ec);
            OpenFile(folders.front());
        }
        return;
    }
    case Item::kFilter: Step(item, 1); return;
    case Item::kSort: Step(item, 1); return;
    case Item::kSong: Options(item.index); return;
    case Item::kUnmatched: OpenFile(library_.Videos()[size_t(item.index)].path); return;
    default: return;
    }
}

void VideosScreen::Step(const Item& item, int delta) {
    if (item.kind == Item::kFilter) {
        const int count = int(std::size(kFilterNames));
        filter_ = Filter(((int(filter_) + delta) % count + count) % count);
        return;
    }
    if (item.kind == Item::kSort) {
        sort_ = sort_ == Sort::kTitle ? Sort::kArtist : Sort::kTitle;
        return;
    }
    if (item.kind == Item::kFindAll) {
        const video::VideoJobsProgress p = video::VideoJobsNow();
        // left stops the batch
        if (delta < 0 && (p.running || p.waiting > 0)) video::StopVideoJobs();
        return;
    }
    if (item.kind == Item::kSyncAll) {
        if (delta < 0) library_.StopSyncAll();
        return;
    }
    // a song's offset, 10 ms a step
    if (item.kind != Item::kSong) return;
    const VideoLibrary::Song& s = library_.Songs()[size_t(item.index)];
    if (s.video < 0) return;
    auto& v = const_cast<VideoLibrary::Video&>(library_.Videos()[size_t(s.video)]);
    const int ms = int(std::lround(v.offset.value_or(0.0) * 1000.0)) + delta * 10;
    library_.SetOffset(v, ms);
}

void VideosScreen::Handle(Action action) {
    if (box_) {
        if (action == Action::kReset && box_->secondary) {
            box_->secondary(box_->selected);
            return;
        }
        if (const auto picked = StepBox(*box_, action)) {
            const auto chosen = std::move(box_->chosen);
            box_.reset();
            if (chosen) chosen(*picked);
        }
        return;
    }
    if (typing_link_) {
        const OnScreenKeyboard::Result r = keyboard_.Handle(action);
        if (r == OnScreenKeyboard::Result::kCancelled) typing_link_.reset();
        if (r == OnScreenKeyboard::Result::kDone) {
            const int song = *typing_link_;
            typing_link_.reset();
            if (!keyboard_.Text().empty()) {
                video::VideoJob job;
                job.kind = video::VideoJob::Kind::kLink;
                job.link = keyboard_.Text();
                FindFor(song, std::move(job));
            }
        }
        return;
    }
    const std::vector<Item> items = Items();
    std::vector<const Item*> pickable;
    for (const Item& i : items) {
        if (Pickable(i.kind)) pickable.push_back(&i);
    }
    const int count = int(pickable.size());
    const Item* item = selected_ < count ? pickable[size_t(selected_)] : nullptr;
    switch (action) {
    case Action::kUp:
    case Action::kDown:
        selected_ = MoveSelection(selected_, action == Action::kUp ? -1 : 1, count, false);
        reveal_ = true;
        break;
    case Action::kLeft:
    case Action::kRight:
        if (item) {
            NudgeArrow(action == Action::kLeft ? -1 : 1, ImGui::GetTime());
            Step(*item, action == Action::kLeft ? -1 : 1);
        }
        break;
    case Action::kSelect:
        if (item) Activate(*item);
        break;
    case Action::kSecondary:
        if (item && item->kind == Item::kSong) FindFor(item->index, SearchedByHand());
        break;
    case Action::kReset:
        // yt-dlp updated: YouTube changes often, and an old one stops finding videos
        if (item && item->kind == Item::kFindAll && !NeedsYtDlp()) video::UpdateYtDlp();
        if (item && item->kind == Item::kSong) {
            const auto& s = library_.Songs()[size_t(item->index)];
            if (s.video >= 0) library_.Sync(library_.Videos()[size_t(s.video)]);
        }
        break;
    case Action::kPreviousCategory: Jump(-1); break;
    case Action::kNextCategory: Jump(1); break;
    case Action::kBack:
        if (host_.back) host_.back();
        break;
    case Action::kPlay:
        if (host_.play) host_.play();
        break;
    }
}

void VideosScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game) {
    over_game_ = over_game;
    library_.Refresh(host_.folders ? host_.folders() : std::vector<fs::path>{});
    // in the launcher (it plays), not in game: old downloads checked for
    // being official music videos, behind anything asked for
    if (host_.play && !over_game) library_.CheckOfficial();
    thumbs_.Poll();
    {
        const video::VideoJobsProgress p = video::VideoJobsNow();
        if (p.checking) {
            checks_seen_ = true;
        } else if (checks_seen_) {
            checks_seen_ = false;
            if (p.checks_done > 0) {
                note_ = p.not_official == 1 ? std::string("1 video isn't an official music video")
                        : p.not_official > 1
                            ? std::format("{} videos aren't official music videos", Thousands(p.not_official))
                            : std::string("Every video checked is an official music video");
                if (p.unchecked > 0) note_ += std::format(" ({} couldn't be checked)", Thousands(p.unchecked));
                note_color_ = p.not_official > 0 ? color::kWarn : color::kGood;
                note_until_ = NowSeconds() + 8;
            }
        }
    }
    if (const auto message = library_.TakeSyncMessage()) {
        note_ = *message;
        note_color_ = message->starts_with("Synced") ? color::kGood : color::kWarn;
        note_until_ = NowSeconds() + 5;
    }
    if (const auto message = library_.TakeSyncAllMessage()) {
        note_ = *message;
        note_color_ = message->find("failed") == std::string::npos && !message->starts_with("Stopped")
                          ? color::kGood
                          : color::kWarn;
        note_until_ = NowSeconds() + 8;
    }
    if (typing_link_) {
        bool edited = false;
        const OnScreenKeyboard::Result r = TypeIntoKeyboard(keyboard_, io, edited);
        if (r == OnScreenKeyboard::Result::kDone) Handle(Action::kPlay);
        if (r == OnScreenKeyboard::Result::kCancelled) typing_link_.reset();
        // the keys type: only the pads act
        std::vector<Action> actions = input_.Read(pads);
        for (const Action a : actions) {
            const bool key_typed = a == Action::kSecondary || a == Action::kReset || a == Action::kSelect ||
                                   a == Action::kBack;
            if (key_typed && input_.Keyboard()) continue;
            Handle(a);
        }
    } else {
        for (const Action a : input_.Read(pads)) Handle(a);
    }

    const std::vector<Item> items = Items();
    std::vector<int> pickable;
    for (int i = 0; i < int(items.size()); i++) {
        if (Pickable(items[size_t(i)].kind)) pickable.push_back(i);
    }
    selected_ = std::clamp(selected_, 0, std::max(0, int(pickable.size()) - 1));
    const Item* current = pickable.empty() ? nullptr : &items[size_t(pickable[size_t(selected_)])];
    const bool free = !box_ && !typing_link_;

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##videos", io, skin_, over_game);
    DrawTitle(dl, page.At(70, 14), "Music Videos");
    ui::DrawStrip(dl, page.At(0, 96), page.At(890, 132), skin_);
    const size_t songs = library_.Songs().size();
    PaintText(dl, page.At(40, 100), kCaps(text::kStrip), color::kStripText,
              std::format("{} songs - {} with videos", Thousands(songs), Thousands(size_t(library_.WithVideos()))));
    {
        std::string right;
        ImU32 right_color = color::kInfo;
        const video::VideoJobsProgress p = video::VideoJobsNow();
        if (!note_.empty() && NowSeconds() < note_until_) {
            right = note_;
            right_color = note_color_;
        } else if (p.running && !p.paused) {
            right = std::format("Finding {}: {}", p.song, video::FetchStageText(p.stage));
        } else if (p.paused && p.waiting > 0) {
            right = p.paused_why.empty() ? "Finding paused" : "Paused: " + p.paused_why;
            right_color = color::kWarn;
        } else if (p.waiting_for_song) {
            right = "Waiting for song to finish";
        } else if (const VideoLibrary::SyncAllProgress s = library_.SyncAllNow(); s.running) {
            right = std::format("Syncing videos: {} of {}", s.done, s.total);
        } else if (p.checking) {
            right = std::format("Checking official status: {} of {}", p.checks_done, p.checks_total);
        }
        if (!right.empty()) {
            const float w = std::min(TextWidth(kCaps(text::kHelp), right), Px(420));
            PaintText(dl, ImVec2(page.At(880, 0).x - w, page.At(0, 103).y), kCaps(text::kHelp), right_color, right,
                      Px(420));
        }
    }

    // the list: what's in sight of it
    std::vector<float> ys;
    float y = 0;
    for (size_t i = 0; i < items.size(); i++) {
        const Item::Kind kind = items[i].kind;
        if (kind == Item::kLetter) {
            y += kGap;
            ys.push_back(y);
            y += kBandHeight;
        } else {
            ys.push_back(y);
            y += kRowPitch;
        }
    }
    const float area = kBottom - kTop;
    if (reveal_ && current) {
        const size_t at = size_t(pickable[size_t(selected_)]);
        float top = ys[at];
        if (at > 0 && items[at - 1].kind == Item::kLetter) top = ys[at - 1];
        if (top < scroll_) scroll_ = top;
        if (ys[at] + kRowHeight > scroll_ + area) scroll_ = ys[at] + kRowHeight - area;
        reveal_ = false;
    }
    const ImVec2 amin = page.At(kLeft, kTop), amax = page.At(kRight, kBottom);
    if (free && ImGui::IsMouseHoveringRect(amin, amax) && io.MouseWheel != 0) {
        scroll_ -= io.MouseWheel * kRowPitch * 3;
    }
    // the scroll bar, dragged: by its thumb where it was held, or from where
    // the track was clicked, the thumb centred there
    const ImVec2 tmin = page.At(kRight + 1, kTop), tmax = page.At(kRight + 16, kBottom);
    const float thumb_h = y > area ? std::max(area * area / y, 30.0f) : area;
    bool bar_hot = false;
    if (y > area) {
        const float mouse_y = (io.MousePos.y - page.origin.y) / page.scale;
        const float thumb_top = kTop + (area - thumb_h) * (std::clamp(scroll_, 0.0f, y - area) / (y - area));
        bar_hot = free && ImGui::IsMouseHoveringRect(tmin, tmax);
        if (bar_hot && input_.Clicked()) {
            dragging_bar_ = true;
            const bool on_thumb = mouse_y >= thumb_top && mouse_y <= thumb_top + thumb_h;
            drag_grab_ = on_thumb ? mouse_y - thumb_top : thumb_h * 0.5f;
        }
        if (dragging_bar_ && free && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            scroll_ = (mouse_y - drag_grab_ - kTop) / (area - thumb_h) * (y - area);
        } else {
            dragging_bar_ = false;
        }
    } else {
        dragging_bar_ = false;
    }
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, y - area));
    Rect bar;
    if (current && free) {
        const float sy = ys[size_t(pickable[size_t(selected_)])];
        bar = glide_.Follow(ToRect(page.At(kLeft, kTop + sy), page.At(kRight, kTop + sy + kRowHeight)), ImGui::GetTime(),
                            page.At(0, -scroll_).y - page.At(0, 0).y);
    } else {
        glide_.Reset();
    }
    dl->PushClipRect(amin, amax, true);
    int pick = -1;
    for (size_t i = 0; i < items.size(); i++) {
        const Item& item = items[i];
        if (Pickable(item.kind)) pick++;
        const float top = kTop + ys[i] - scroll_;
        if (top > kBottom || top + kBandHeight + 8 < kTop) continue;
        const bool selected = Pickable(item.kind) && pick == selected_ && free;
        if (item.kind == Item::kLetter) {
            DrawBand(dl, page.At(kLeft, top), page.At(kRight, top + kBandHeight), item.label, BandKind::kSection, skin_,
                     false, item.right);
            continue;
        }
        ImVec2 min = page.At(kLeft, top), max = page.At(kRight, top + kRowHeight);
        if (item.kind == Item::kFindAll || item.kind == Item::kSuggested || item.kind == Item::kGetYtDlp ||
            item.kind == Item::kSettings || item.kind == Item::kFolder || item.kind == Item::kSyncAll ||
            item.kind == Item::kSharper || item.kind == Item::kRepick) {
            // what the screen does: rows with a button, as in Settings
            RowLook look;
            look.label = item.label;
            look.selected = selected;
            look.bar = &bar;
            look.value_caps = true;
            if (item.blocked) {
                // Find videos, waiting: why, and dimmed
                look.value = item.right;
                look.value_color = item.kind == Item::kSuggested || item.kind == Item::kSyncAll ||
                                           item.kind == Item::kSharper
                                       ? color::kMuted
                                       : color::kWarn;
                look.locked = true;
            } else {
                look.value = item.kind == Item::kFindAll || item.kind == Item::kSuggested ||
                                     item.kind == Item::kSyncAll || item.kind == Item::kSharper ||
                                     item.kind == Item::kRepick
                                 ? std::string_view(item.right)
                                 : std::string_view("Open");
                look.action = true;
            }
            DrawRow(dl, min, max, look, skin_);
        } else if (item.kind == Item::kFilter || item.kind == Item::kSort) {
            RowLook look;
            look.label = item.label;
            look.value = item.kind == Item::kFilter ? kFilterNames[int(filter_)] : kSortNames[int(sort_)];
            look.selected = selected;
            look.bar = &bar;
            look.arrows = selected;
            DrawRow(dl, min, max, look, skin_);
        } else if (item.kind == Item::kEmpty) {
            PaintText(dl, page.At(kLeft + 20, top + 9), kPlain(text::kBody), color::kMuted, item.label);
        } else if (item.kind == Item::kUnmatched) {
            RowLook look;
            look.label = item.label;
            look.value = "Open";
            look.value_caps = true;
            look.action = true;
            look.selected = selected;
            look.bar = &bar;
            DrawRow(dl, min, max, look, skin_);
        } else {
            const VideoLibrary::Song& s = library_.Songs()[size_t(item.index)];
            const State state = library_.StateOf(s);
            std::string status = StateText(state);
            if (const auto share = library_.FindingShare(s); share && *share > 0) {
                status += std::format(" {:.0f}%", *share * 100);
            }
            RowLook look;
            look.label = "";
            look.value = status;
            look.value_caps = true;
            look.selected = selected;
            look.bar = &bar;
            look.arrows = selected && s.video >= 0;
            look.value_color = StateColor(state);
            DrawRow(dl, min, max, look, skin_);
            // the title and the artist, left of the video's size and the status
            const float vw = TextWidth(kCaps(text::kValue), status);
            const float right = max.x - Px(look.arrows ? 40 : 22);
            std::string size;
            if (s.video >= 0) {
                const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
                if (const auto known = thumbs_.SizeOf(v.path, v.written)) size = SizeLabel(*known);
            }
            const float sw = size.empty() ? 0 : TextWidth(kPlain(20), size);
            const float size_x = right - vw - Px(18) - sw;
            const float room = (size.empty() ? right - vw - Px(24) : size_x - Px(18)) - (min.x + Px(20));
            // by artist, the artist first, as it's what the list is sorted by
            const bool by_artist = sort_ == Sort::kArtist;
            const std::string& first = by_artist ? s.artist : s.title;
            const std::string& second = by_artist ? s.title : s.artist;
            // its video isn't the song's official music video, or hasn't its sound: a mark before the title
            const bool flagged = Flagged(s) != nullptr;
            SplitByBar(dl, min, max, bar, [&](bool lit) {
                if (flagged) {
                    dl->AddCircleFilled(ImVec2(min.x + Px(10), (min.y + max.y) * 0.5f), Px(4),
                                        lit ? IM_COL32(61, 58, 7, 255) : color::kWarn);
                }
                const float tw = PaintText(dl, ImVec2(min.x + Px(20), min.y + Px(7)), kPlain(text::kRow),
                                           lit ? color::kOnYellow : color::kText, first, room * 0.7f);
                PaintText(dl, ImVec2(min.x + Px(20) + tw + Px(12), min.y + Px(10)), kPlain(20),
                          lit ? IM_COL32(61, 58, 7, 255) : IM_COL32(198, 201, 212, 255), second,
                          room - tw - Px(12));
                if (!size.empty()) {
                    PaintText(dl, ImVec2(size_x, min.y + Px(10)), kPlain(20),
                              lit ? IM_COL32(61, 58, 7, 255) : color::kMuted, size);
                }
            });
        }
        if (free && !dragging_bar_ && Pickable(item.kind) && ImGui::IsMouseHoveringRect(min, max) &&
            ImGui::IsMouseHoveringRect(amin, amax)) {
            if (input_.MouseMoved()) selected_ = pick;
            if (input_.Clicked()) {
                selected_ = pick;
                Activate(item);
            }
        }
    }
    dl->PopClipRect();
    if (y > area) {
        dl->AddRectFilled(page.At(893, kTop), page.At(897, kBottom), IM_COL32(255, 255, 255, 20));
        const float t = kTop + (area - thumb_h) * (scroll_ / (y - area));
        // wider and brighter under the mouse, to say it can be dragged
        const bool lit = bar_hot || dragging_bar_;
        dl->AddRectFilled(page.At(lit ? 892 : 893, t), page.At(lit ? 898 : 897, t + thumb_h),
                          IM_COL32(255, 255, 255, lit ? 200 : 120), Px(lit ? 3 : 2));
    }

    DrawPanel(dl, page, current);

    std::vector<HelpItem> help;
    const std::string back = host_.back_label ? host_.back_label() : std::string("Back");
    if (typing_link_) {
        help = {{HelpButton::kA, "Type"}, {HelpButton::kB, "Cancel"}, {HelpButton::kX, "Delete"},
                {HelpButton::kY, "Space"}};
    } else if (box_) {
        help = {{HelpButton::kA, "Select"}, {HelpButton::kB, "Back"}};
        if (box_->secondary && !box_->secondary_label.empty()) help.push_back({HelpButton::kY, box_->secondary_label});
    } else if (current && current->kind == Item::kSong) {
        help = {{HelpButton::kA, "Options"}, {HelpButton::kB, back}, {HelpButton::kX, "Find video"},
                {HelpButton::kY, "Sync again"}};
    } else if (current && current->kind == Item::kFindAll) {
        const video::YtDlpState yt = video::YtDlpNow(false);
        // A: Start, Pause or Resume, as the row says; why it waits while it does
        help = {{HelpButton::kA, current->blocked ? std::string("Details") : current->right}, {HelpButton::kB, back},
                {HelpButton::kY, !yt.checking && yt.version.empty() ? "Get yt-dlp" : "Update yt-dlp"}};
    } else {
        // A says what the row does
        const char* a = "Select";
        if (current && (current->kind == Item::kGetYtDlp || current->kind == Item::kSettings ||
                        current->kind == Item::kFolder || current->kind == Item::kUnmatched)) {
            a = "Open";
        } else if (current && (current->kind == Item::kFilter || current->kind == Item::kSort)) {
            a = "Change";
        } else if (current && current->kind == Item::kSuggested && !current->blocked) {
            a = "Download";
        } else if (current && current->kind == Item::kSyncAll && !current->blocked) {
            a = library_.SyncAllNow().running ? "Stop" : "Sync";
        } else if (current && current->kind == Item::kSharper && !current->blocked) {
            a = "Start";
        } else if (current && current->kind == Item::kRepick) {
            a = "Check";
        }
        help = {{HelpButton::kA, a}, {HelpButton::kB, back}};
        // jumping by letter, once there are songs to jump through
        if (!library_.Songs().empty()) help.push_back({HelpButton::kBumpers, "Letter"});
    }
    const bool play = bool(host_.play) && !typing_link_ && !box_;
    const int hovered = DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), play,
                                    skin_);
    if (box_) {
        const int option = DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin_);
        if (option >= 0 && input_.MouseMoved()) box_->selected = option;
        if (option >= 0 && input_.Clicked() && ImGui::GetFrameCount() != box_frame_) {
            box_->selected = option;
            Handle(Action::kSelect);
        }
    } else if (hovered >= 0 && input_.Clicked()) {
        if (hovered == kHelpPlay) {
            Handle(Action::kPlay);
        } else {
            switch (help[size_t(hovered)].button) {
            case HelpButton::kA: Handle(Action::kSelect); break;
            case HelpButton::kB:
    case HelpButton::kBack: Handle(Action::kBack); break;
            case HelpButton::kX: Handle(Action::kSecondary); break;
            case HelpButton::kY: Handle(Action::kReset); break;
            case HelpButton::kBumpers: Handle(Action::kNextCategory); break;
            case HelpButton::kStart: Handle(Action::kPlay); break;
            }
        }
    }
    EndScreen();
}

void VideosScreen::DrawPanel(ImDrawList* dl, const Page& page, const Item* item) {
    // over the game, nothing of it shows through the panel's text
    if (over_game_) dl->AddRectFilled(page.At(906, 30), page.At(1256, 650), IM_COL32(3, 6, 20, 235));
    ui::DrawPanel(dl, page.At(906, 30), page.At(1256, 650), skin_);
    const float x = kBodyLeft, width = kBodyWidth;
    float y = 56;
    if (typing_link_) {
        const OnScreenKeyboard::Result r = DrawKeyboardPanel(
            dl, page, keyboard_,
            KeyboardPanel{.heading = "Paste URL",
                          .hint = "Paste or type a video URL; band3 downloads and syncs it automatically. "
                                  "Ctrl+V pastes from your clipboard.",
                          .x = x,
                          .y = y,
                          .width = width},
            skin_, input_.Clicked());
        if (r == OnScreenKeyboard::Result::kDone) Handle(Action::kPlay);
        if (ImGui::IsKeyDown(ImGuiKey_LeftCtrl) && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            if (const char* clip = ImGui::GetClipboardText()) keyboard_.Type(clip);
        }
        return;
    }
    const ImU32 body = color::kBody;
    const auto heading = [&](std::string_view text, bool caps = true) {
        const TextStyle style = caps ? kCaps(text::kPanelHeading) : kPlain(text::kPanelHeading);
        const auto lines = WrapText(style, text, Px(width));
        for (size_t i = 0; i < lines.size() && i < 3; i++) {
            PaintText(dl, page.At(x, y), style, color::kText, lines[i], Px(width));
            y += text::kPanelHeading + 4;
        }
    };
    const auto rule = [&] {
        DrawRule(dl, page.At(x, y + 6), page.At(x + width, y + 10), skin_);
        y += 22;
    };
    const auto para = [&](std::string_view text, ImU32 color) {
        for (const std::string& line : WrapText(kPlain(text::kBody), text, Px(width))) {
            PaintText(dl, page.At(x, y), kPlain(text::kBody), color, line);
            y += text::kBodyLine;
        }
    };
    const auto kv = [&](std::string_view key, std::string_view value, ImU32 value_color) {
        PaintText(dl, page.At(x, y + 5), kCaps(20), color::kMuted, key);
        const float vw = std::min(TextWidth(kPlain(20), value), Px(width * 0.62f));
        PaintText(dl, ImVec2(page.At(x + width, 0).x - vw, page.At(0, y + 5).y), kPlain(20), value_color, value,
                  Px(width * 0.62f));
        dl->AddLine(page.At(x, y + 30), page.At(x + width, y + 30), color::kHairline);
        y += 30;
    };
    // a thumbnail across the panel, 16:9: while it loads, its room, dark
    const auto thumbnail = [&](const Thumbnail& t, std::string_view caption) {
        if (t.state == Thumbnail::State::kNone) return;
        const float h = std::round(width * 9.0f / 16.0f);
        const ImVec2 pmin = page.At(x, y), pmax = page.At(x + width, y + h);
        dl->AddRectFilled(pmin, pmax, IM_COL32(0, 0, 0, 160), Px(3));
        if (t.texture) {
            const float aspect = std::max(t.aspect, 0.1f);
            float iw = width, ih = width / aspect;
            if (ih > h) {
                ih = h;
                iw = h * aspect;
            }
            const float left = x + (width - iw) * 0.5f, top = y + (h - ih) * 0.5f;
            dl->AddImage(Skin::Ref(const_cast<rex::ui::ImmediateTexture*>(t.texture)), page.At(left, top),
                         page.At(left + iw, top + ih));
        } else {
            const std::string_view loading = "Loading...";
            const float tw = TextWidth(kPlain(text::kBody), loading);
            PaintText(dl, ImVec2(page.At(x + width * 0.5f, 0).x - tw * 0.5f, page.At(0, y + h * 0.5f - 12).y),
                      kPlain(text::kBody), color::kMuted, loading);
        }
        dl->AddRect(pmin, pmax, IM_COL32(255, 255, 255, 40), Px(3));
        y += h + 6;
        if (!caption.empty()) {
            PaintText(dl, page.At(x, y), kPlain(text::kChip), color::kMuted, caption, Px(width));
            y += text::kChip + 6;
        }
        y += 6;
    };
    if (!item) return;
    switch (item->kind) {
    case Item::kFindAll: {
        heading("Find missing videos");
        rule();
        const video::VideoJobsProgress p = video::VideoJobsNow();
        if (p.running || p.waiting > 0) {
            para(std::format("{} of {} songs done. Select to pause or resume; Left cancels.", p.done, p.total), body);
            y += 8;
            if (p.total > 0) {
                dl->AddRectFilled(page.At(x, y), page.At(x + width, y + 6), IM_COL32(255, 255, 255, 31), Px(3));
                dl->AddRectFilled(page.At(x, y), page.At(x + width * float(p.done) / float(p.total), y + 6),
                                  color::kYellow, Px(3));
                y += 18;
            }
            kv("Found", std::to_string(p.synced), color::kGood);
            kv("To check", std::to_string(p.guessed), color::kText);
            kv("To review", std::to_string(p.review), color::kWarn);
            kv("No official video", std::to_string(p.no_official), color::kWarn);
            kv("None found", std::to_string(p.none), color::kText);
            kv("Failed", std::to_string(p.failed), color::kBad);
        } else if (item->blocked) {
            // what it needs first, as steps
            const video::YtDlpState yt = video::YtDlpNow(false);
            const size_t songs = library_.Songs().size();
            const auto step = [&](int number, std::string_view title, bool done, std::string_view detail) {
                const ImVec2 c = page.At(x + 13, y + 13);
                if (done) {
                    dl->AddCircleFilled(c, Px(13), color::kGood);
                } else {
                    dl->AddCircle(c, Px(12), color::kSoft, 0, Px(2));
                }
                const std::string n = std::to_string(number);
                PaintText(dl, ImVec2(c.x - TextWidth(kCaps(20), n) * 0.5f, c.y - Px(10)), kCaps(20),
                          done ? color::kOnYellow : color::kText, n);
                PaintText(dl, page.At(x + 38, y + 3), kCaps(20), done ? color::kMuted : color::kText, title,
                          Px(width - 38));
                y += 30;
                for (const std::string& line : WrapText(kPlain(text::kBody), detail, Px(width - 38))) {
                    PaintText(dl, page.At(x + 38, y), kPlain(text::kBody), done ? color::kMuted : body, line);
                    y += text::kBodyLine;
                }
                y += 12;
            };
            para("Two things needed first:", body);
            y += 10;
            step(1, "Launch the game once", songs > 0,
                 songs > 0 ? Thousands(songs) + " songs found."
                           : "band3 indexes your songs once the game loads them.");
            step(2, "Install yt-dlp", !yt.version.empty(),
                 !yt.version.empty() ? "Found: " + yt.version
                                     : "Downloads music videos. Select \"Get yt-dlp\" for install instructions.");
        } else {
            const size_t count = library_.BatchSongs().size();
            para(std::format("Finds, downloads, and syncs a music video for each of the {} songs without one. "
                             "Continues in the background while you play.",
                             Thousands(count)),
                 body);
            y += 10;
            const int height = REXCVAR_GET(music_video_max_height);
            kv("Estimated size", std::format("~{:.0f} GB", double(count) * MegabytesAt(height) / 1000.0),
               color::kText);
        }
        const video::YtDlpState yt = video::YtDlpNow(false);
        // the steps above already say whether it's there
        if (!item->blocked) {
            kv("yt-dlp", yt.checking ? "Checking..." : yt.updating ? "Updating..." : yt.version.empty() ? "Not found" : yt.version,
               yt.version.empty() && !yt.checking ? color::kBad : color::kText);
        }
        if (!yt.checking && !yt.version.empty() && !yt.js_runtime) {
            y += 8;
            para("yt-dlp needs a JavaScript runtime for YouTube. Install Deno or Node.js, then restart band3.",
                 color::kWarn);
        }
        break;
    }
    case Item::kSuggested: {
        const auto collections = library_.SuggestedCollections();
        if (item->index < 0 || item->index >= int(collections.size())) break;
        const std::string_view collection = collections[size_t(item->index)];
        heading(item->label);
        rule();
        const size_t count = library_.SuggestedSongs(collection).size();
        para("Downloads and syncs original venue footage for these songs and pins them so batch searches leave "
             "them alone.",
             body);
        y += 10;
        para("Only songs without a video are downloaded. You can replace an existing video from the song's "
             "options. Medley songs use the medley video starting at each part.",
             body);
        y += 10;
        kv("Missing videos", Thousands(count), color::kText);
        if (count > 0) {
            const int height = REXCVAR_GET(music_video_max_height);
            kv("Estimated size", std::format("~{:.1f} GB", double(count) * MegabytesAt(height) / 1000.0),
               color::kText);
        }
        break;
    }
    case Item::kRepick: {
        heading("Re-check with updated ranking");
        rule();
        para("Re-ranks each song's cached search results (preferring official artist uploads and higher view "
             "counts) without running new searches.",
             body);
        y += 10;
        para("If a better match ranks first, it downloads and replaces the old video only if its audio matches. "
             "Manually chosen videos are skipped.",
             color::kMuted);
        break;
    }
    case Item::kSharper: {
        heading("Find sharper copies");
        rule();
        para("Searches for higher-resolution copies of videos under 720p (often HD re-uploads). Downloads only if "
             "sharper, and swaps in only once the audio matches and syncs.",
             body);
        y += 10;
        para("Manually chosen videos are skipped. Keep the drive with your song packages connected.",
             color::kMuted);
        y += 10;
        kv("Under 720p", Thousands(LowResSongs().size()), color::kText);
        kv("Max resolution", std::format("{}p", REXCVAR_GET(music_video_max_height)), color::kText);
        break;
    }
    case Item::kSyncAll: {
        heading("Sync unsynced videos");
        rule();
        const VideoLibrary::SyncAllProgress p = library_.SyncAllNow();
        if (p.running || p.done > 0) {
            if (p.running) {
                para(std::format("{} of {} videos done. Select or press Left to stop after this one.", p.done, p.total),
                     body);
            } else {
                para(std::format("{} of {} videos done.", p.done, p.total), body);
            }
            y += 8;
            if (p.total > 0) {
                dl->AddRectFilled(page.At(x, y), page.At(x + width, y + 6), IM_COL32(255, 255, 255, 31), Px(3));
                dl->AddRectFilled(page.At(x, y), page.At(x + width * float(p.done) / float(p.total), y + 6),
                                  color::kYellow, Px(3));
                y += 18;
            }
            if (p.running) kv("Current", rex::string::PathToUTF8(p.current.stem()), color::kInfo);
            kv("Synced", std::to_string(p.synced), color::kGood);
            kv("Not sure", std::to_string(p.not_sure), color::kWarn);
            kv("Failed", std::to_string(p.failed), color::kBad);
            if (!p.stopped_why.empty()) {
                y += 8;
                para("Stopped: " + p.stopped_why, color::kWarn);
            }
            if (!p.last_error.empty()) {
                y += 8;
                std::string why = "Last error: " + p.last_error;
                if (why.size() > 200) why = why.substr(0, 197) + "...";
                para(why, color::kBad);
            }
        } else {
            para("Matches each video's audio to its song one at a time (no downloads). Confident matches are saved; "
                 "uncertain ones are marked \"Not sure\" for review.",
                 body);
            y += 10;
            para("Manual offsets and \"Not sure\" videos are skipped. Keep the drive with your song packages "
                 "connected.",
                 color::kMuted);
            y += 10;
            kv("Not synced", Thousands(library_.UnsyncedVideos().size()), color::kText);
        }
        break;
    }
    case Item::kGetYtDlp:
        heading("Get yt-dlp");
        rule();
        para("yt-dlp finds and downloads music videos. Select to open the install guide, then set its path in "
             "Video settings or add it to PATH.",
             body);
        break;
    case Item::kSettings:
        heading("Video settings");
        rule();
        para("Configure video folders, scaling, and max download resolution. Opens Settings > Music Videos.",
             body);
        break;
    case Item::kFolder:
        heading("Open videos folder");
        rule();
        para("Opens your music videos folder. Files are named by song shortname, with offsets stored in a matching .ini file.",
             body);
        break;
    case Item::kFilter:
        heading("Show");
        rule();
        para("Filter which songs appear below (use Left/Right to change). \"Under 720p\" populates as video "
             "resolutions are scanned.",
             body);
        break;
    case Item::kSort:
        heading("Sort by");
        rule();
        para("Sort by song title or artist (use Left/Right to change).", body);
        break;
    case Item::kEmpty: break;
    case Item::kLetter: break;
    case Item::kUnmatched: {
        const VideoLibrary::Video& v = library_.Videos()[size_t(item->index)];
        heading(rex::string::PathToUTF8(v.path.filename()), false);
        rule();
        para("No song in your library has the shortname \"" + v.stem +
                 "\". Rename the file to match a song's shortname (logged when a song starts) so band3 plays it.",
             body);
        break;
    }
    case Item::kSong: {
        const VideoLibrary::Song& s = library_.Songs()[size_t(item->index)];
        heading(s.title, false);
        if (!s.artist.empty()) {
            PaintText(dl, page.At(x, y), kPlain(22), IM_COL32(191, 195, 207, 255), s.artist, Px(width));
            y += 28;
        }
        rule();
        const State state = library_.StateOf(s);
        if (s.video >= 0) {
            const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
            thumbnail(thumbs_.OfFile(v.path, v.written), {});
        } else if (const auto found = video::SongVideoStatusOf(s.shortname); found && !found->candidates.empty()) {
            // a search's likeliest, left to choose from
            thumbnail(thumbs_.OfResult(found->candidates.front().candidate.video), "Top search result");
        }
        if (s.video >= 0) {
            const VideoLibrary::Video& v = library_.Videos()[size_t(s.video)];
            kv("Video", rex::string::PathToUTF8(v.path.filename()), color::kText);
            if (const auto known = thumbs_.SizeOf(v.path, v.written)) {
                kv("Size", std::format("{} x {} ({})", known->width, known->height, SizeLabel(*known)), color::kText);
            }
            kv("Offset", v.offset ? std::format("{:+.0f} ms", *v.offset * 1000) : std::string("None yet"),
               color::kText);
            kv("Sync", library_.SyncingThis(v) ? "Syncing..." : StateText(state),
               library_.SyncingThis(v) ? color::kInfo : StateColor(state));
            if (!v.segments.empty()) kv("Parts", std::to_string(v.segments.size() + 1), color::kText);
            if (v.pinned) kv("Chosen", "Manual", color::kText);
            if (Flagged(s)) {
                y += 10;
                if (v.official.not_official) {
                    std::string line = "Not an official music video";
                    if (!v.official.why.empty() && v.official.why != "not an official upload")
                        line += " (" + v.official.why + ")";
                    para(line, color::kWarn);
                    if (!v.official.by.empty()) para("Uploaded by " + v.official.by, color::kMuted);
                }
                if (v.wrong_sound) {
                    para("Audio doesn't clearly match the song -- it may be a different or live recording.",
                         color::kWarn);
                }
                para("Open Options to find the official video or keep this one.", color::kMuted);
            }
            y += 10;
            para(input_.Keyboard() ? "Left/Right adjusts offset by 10 ms; R syncs again."
                                   : "Left/Right adjusts offset by 10 ms; Y syncs again.",
                 color::kMuted);
        } else {
            kv("Video", StateText(state), StateColor(state));
            y += 10;
            para(input_.Keyboard() ? "Press / to search: top results are audio-matched to the song and the best "
                                     "confident match is saved."
                                   : "Press X to search: top results are audio-matched to the song and the best "
                                     "confident match is saved.",
                 body);
        }
        if (const auto status = video::SongVideoStatusOf(s.shortname)) {
            // what a search came to, unless the video's been put there since
            const bool stale = s.video >= 0 && library_.Videos()[size_t(s.video)].written > status->when + 5;
            if (!stale) {
                y += 10;
                const ImU32 c = status->end == video::FetchEnd::kFailed ? color::kBad
                                : status->end == video::FetchEnd::kReview || status->end == video::FetchEnd::kGuessed
                                    ? color::kWarn
                                    : color::kMuted;
                if (status->end == video::FetchEnd::kNoOfficial) {
                    para("No official music video found for this song.", color::kWarn);
                    if (status->lookup_failed) para("Couldn't reach YouTube Music.", color::kMuted);
                    // the first few, each with why it isn't the official one
                    size_t shown = 0;
                    for (const video::TriedCandidate& t : status->candidates) {
                        if (++shown > 4) {
                            y += 6;
                            para(std::format("and {} more", status->candidates.size() - 4), color::kMuted);
                            break;
                        }
                        y += 6;
                        std::string title = t.candidate.video.title;
                        if (title.size() > 80) title = title.substr(0, 77) + "...";
                        para(title, body);
                        std::string detail = t.candidate.video.channel;
                        if (!t.not_official.empty()) detail += (detail.empty() ? "" : "  \xC2\xB7  ") + t.not_official;
                        if (!detail.empty()) para(detail, color::kMuted);
                    }
                    y += 6;
                    para(status->candidates.empty() ? "Open Options to search again, paste a URL, or choose a file."
                                                    : "Open Options to pick one of these or search again.",
                         color::kMuted);
                } else {
                    std::string what = std::string(video::FetchEndText(status->end));
                    if (!status->message.empty()) what += ": " + status->message;
                    if (what.size() > 200) what = what.substr(0, 197) + "...";
                    para(what, c);
                }
                if (status->end != video::FetchEnd::kNoOfficial && !status->candidates.empty()) {
                    y += 6;
                    para(std::format("{} results available in Options.", status->candidates.size()),
                         color::kMuted);
                }
            }
        }
        if (!s.in_package) {
            y += 10;
            para("Disc song: audio is read from the game archive when available; otherwise the video syncs the "
                 "first time you play the song.",
                 color::kMuted);
        }
        break;
    }
    }
}

std::optional<BoxPicture> VideosScreen::AsPicture(const Thumbnail& thumb) {
    switch (thumb.state) {
    case Thumbnail::State::kReady:
        return BoxPicture{.texture = thumb.texture, .aspect = thumb.aspect};
    case Thumbnail::State::kLoading: return BoxPicture{.note = "Loading..."};
    case Thumbnail::State::kNone: break;
    }
    return std::nullopt;
}

}
