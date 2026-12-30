#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "src/Net/update_install.h"

// band3 in the player's Steam library: whether it's there, and putting it
// there. Steam reads its list of added games (shortcuts.h) only as it starts
// and writes it as it closes, so it's closed while the list is changed, then
// started again.

namespace band3::steam {

// the entry's name in the library
inline constexpr std::string_view kEntryName = "Rock Band 3";

// an account that has signed in to Steam on this PC
struct Login {
    // its folder's name in userdata
    uint32_t id = 0;
    std::string name{};
    // when it last signed in, in seconds since 1970
    int64_t time = 0;
    bool most_recent = false;
};
// Steam's config/loginusers.vdf, which is text; whatever of it can be read
std::vector<Login> ParseLogins(std::string_view text);
// The account to add band3 to: the one signed in now (`active`; 0 for none),
// otherwise the last to have signed in. Only one with a folder in userdata.
std::optional<Login> PickLogin(const std::vector<Login>& logins, uint32_t active,
                               const std::function<bool(uint32_t)>& has_folder);

// an account's library, and the band3 it's about
struct Library {
    // the account's userdata/<id>/config
    std::filesystem::path config;
    std::string account;  // its name; "" when it isn't known
    // the running band3
    std::filesystem::path executable;

    std::filesystem::path List() const { return config / "shortcuts.vdf"; }
    std::filesystem::path Grid() const { return config / "grid"; }
};
// the library of PickLogin's account in the Steam at `root`; nullopt without one
std::optional<Library> OpenLibrary(const std::filesystem::path& root, uint32_t active,
                                   const std::filesystem::path& executable);

enum class Shelf {
    kUnreadable,  // the list isn't as Steam writes it, so band3 leaves it alone
    kNotAdded,
    kAdded,
    // an entry starts a band3 that's gone from where it was
    kMoved,
};
struct Standing {
    Shelf shelf = Shelf::kNotAdded;
    // kUnreadable's why
    std::string problem;
    // where kMoved's entry looks for band3
    std::string old_path;
    // some of the entry's artwork isn't there
    bool art_missing = true;
};
Standing LookAt(const Library& library);

// Writes the list: the one there is kept beside it as shortcuts.vdf.band3-backup,
// and the new one is whole on the disk, and read back, before it takes its
// place. "" or why not, with the list as it was.
std::string SaveList(const std::filesystem::path& list, const std::string& bytes);

// Adds band3 (or points its entry at where it is now) and its artwork, on a
// thread of its own.
class AddJob {
public:
    enum class Stage {
        kDownloading,  // the artwork; can be cancelled
        kClosing,      // waiting for Steam to close
        kWriting,
    };
    // the system's side of it, for the tests to stand in for
    struct System {
        // update::DownloadFile
        std::function<std::string(const update::Asset& asset, const std::filesystem::path& file,
                                  const std::function<bool(int64_t received, int64_t total)>& progress,
                                  const std::atomic<bool>* cancel)>
            download;
        std::function<bool()> steam_running;
        std::function<bool()> close_steam;
        std::function<bool()> start_steam;
        // how long Steam gets to close
        std::chrono::milliseconds patience{30000};
    };
    struct Result {
        // "" when band3 is in the library; otherwise why not, with nothing
        // changed there
        std::string error;
        bool cancelled = false;
        // Steam was closed and didn't start again
        bool start_steam_by_hand = false;
        // some artwork couldn't be downloaded or put there
        bool art_missing = false;
    };

    // `scratch`: a folder for the downloads, made and removed
    AddJob(Library library, System system, std::filesystem::path scratch);
    // cancels it, and waits for it: Steam is started again first
    ~AddJob();

    void Cancel() { cancel_ = true; }
    Stage At() const { return stage_; }
    int64_t Bytes() const { return bytes_; }
    int64_t Total() const { return total_; }
    bool Done() const { return done_.load(std::memory_order_acquire); }
    // once it's done
    const Result& Outcome() const { return result_; }

private:
    void Run();
    void Download();
    bool WaitForSteamToClose();
    std::string Write();

    const Library library_;
    const System system_;
    const std::filesystem::path scratch_;
    std::atomic<bool> cancel_{false}, done_{false};
    std::atomic<Stage> stage_{Stage::kDownloading};
    std::atomic<int64_t> bytes_{0}, total_{0};
    Result result_;
    std::thread thread_;
};

}
