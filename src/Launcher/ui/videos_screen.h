#pragma once
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "box.h"
#include "onscreen_keyboard.h"
#include "motion.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/Launcher/launcher_settings.h"
#include "src/Launcher/video_library.h"
#include "video_thumbnails.h"

// The Music Videos screen, laid out as Rock Band 3's Music Library: every
// song under letter bands with how its video stands (synced, not synced, no
// video, finding), action bands at the top to find videos for every song and
// to open the videos' settings, and the song picked in the panel: its video,
// its offset and how well it's synced. A song's options (play it, sync it
// again, search, choose a result, paste a link, choose a file, delete) open
// in a box; left and right move its offset; LB and RB jump by letter. The
// list is sorted by title or by artist, and its scroll bar can be dragged.

namespace band3::launcher::ui {

struct VideosHost {
    // the videos folders, as set now
    std::function<std::vector<std::filesystem::path>()> folders;
    std::function<void()> settings;
    std::function<void()> back;
    // B's name in the help bar ("Back" without one)
    std::function<std::string()> back_label;
    // Start: the launcher plays; none in game
    std::function<void()> play;
};

class VideosScreen {
public:
    VideosScreen(Skin& skin, VideosHost host);

    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game);
    // B or Escape, from elsewhere (the pause menu's bind when it isn't Escape)
    void Back() { Handle(Action::kBack); }

private:
    enum class Filter { kAll, kWithout, kWith, kNotSynced, kNotSure, kLowRes, kToReview, kNoOfficial, kNotOfficial, kFailed, kUnmatched };
    enum class Sort { kTitle, kArtist };
    struct Item {
        enum Kind {
            kFindAll,
            kSuggested,
            kGetYtDlp,
            kSettings,
            kFolder,
            kFilter,
            kSort,
            // with a video, or not synced, shown: sync every one not synced yet
            kSyncAll,
            // under 720p shown: search again for sharper copies
            kSharper,
            // with a video shown: the searches' results ranked again
            kRepick,
            kLetter,
            kSong,
            kUnmatched,
            kEmpty
        } kind;
        std::string label;
        // into the library's songs or videos; kSuggested's, into SuggestedCollections()
        int index = -1;
        // a letter band's counts; Find videos' value (Start, Pause, why it waits)
        std::string right;
        // Find videos, while it can't run yet, and a collection every song has
        // a video of: dimmed, and the cursor starts past it
        bool blocked = false;
    };
    // what the cursor stops on: not the letter bands or a line of text
    static bool Pickable(Item::Kind kind) { return kind != Item::kLetter && kind != Item::kEmpty; }
    std::vector<Item> Items() const;
    void Handle(Action action);
    void Activate(const Item& item);
    void Step(const Item& item, int delta);
    // the song's options, in a box
    void Options(int song);
    void ChooseResult(int song);
    void FindFor(int song, video::VideoJob job);
    // the songs whose videos are under kSharpLines tall, with their lines;
    // not those chosen by hand, which searches leave alone
    std::vector<std::pair<const VideoLibrary::Song*, int>> LowResSongs() const;
    // the song's video, if it's flagged as not its official music video
    const VideoLibrary::Video* Flagged(const VideoLibrary::Song& s) const;
    // a box saying yt-dlp can't be run; false when it can
    bool NeedsYtDlp();
    void ShowBox(Box box);
    void Jump(int direction);

    void DrawPanel(ImDrawList* dl, const Page& page, const Item* item);
    // a thumbnail as a box's picture: still loading says so
    static std::optional<BoxPicture> AsPicture(const Thumbnail& thumb);

    Skin& skin_;
    VideosHost host_;
    VideoLibrary library_;
    // mutable: the list (Items) asks the videos' sizes
    mutable VideoThumbnails thumbs_{skin_};
    ScreenInput input_;
    Filter filter_ = Filter::kAll;
    Sort sort_ = Sort::kTitle;
    // among the items that can be picked (not the letter bands)
    int selected_ = 0;
    // the selection bar, gliding to the row picked
    Glide glide_;
    float scroll_ = 0;
    // the scroll bar's thumb, held with the mouse: where on it, in page units
    bool dragging_bar_ = false;
    float drag_grab_ = 0;
    bool reveal_ = false;
    std::optional<Box> box_;
    int box_frame_ = -1;
    // a link being typed for this song
    std::optional<int> typing_link_;
    OnScreenKeyboard keyboard_;
    // what the last sync, or anything else just done, came to: the strip says
    std::string note_;
    ImU32 note_color_ = 0;
    double note_until_ = 0;
    bool over_game_ = false;
    // the check of old downloads for official music videos was seen running:
    // its count is said once it ends
    bool checks_seen_ = false;
};

}
