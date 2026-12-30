#pragma once
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include "box.h"
#include "src/Steam/steam_client.h"
#include "src/Steam/steam_library.h"

// Settings' Add to Steam row and Ready to play's (src/Steam/steam_library.h):
// what they show, the boxes picking them opens, and the work behind them.

namespace band3::launcher::ui {

struct SteamFlowHost {
    // the running band3, and a folder it may make for the downloads
    std::filesystem::path executable;
    std::filesystem::path scratch;
    // the box on the screen the row was picked on
    std::function<void(Box)> show_box;
    std::function<Box*()> current_box;
    std::function<void()> close_box;
    // band3's place in the library may have changed
    std::function<void()> changed;
};

class SteamFlow {
public:
    explicit SteamFlow(SteamFlowHost host);

    // looks at the library again, as a screen with the row is shown
    void Refresh();
    // the row's value: "Add", "In your library"...; "" when it isn't offered
    // (no Steam, or its Game Mode, where it can't be closed)
    std::string Value() const;
    // band3 isn't in the library yet, or its entry starts one that's gone
    bool Wanted() const;
    // A on the row
    void Pick();
    // each frame: the work's progress into its box, and what came of it
    void Poll();
    // Steam is closed, or its list being written: band3 stays open until it's done
    bool MustFinish() const;

private:
    void Begin();
    void ShowResult(const steam::AddJob::Result& result);
    // a box whose first choice is Steam's own Add a Non-Steam Game window
    void ShowByHand(std::string title, std::vector<std::string> lines);

    SteamFlowHost host_;
    std::optional<steam::Client> client_;
    std::optional<steam::Library> library_;
    steam::Standing standing_;
    std::unique_ptr<steam::AddJob> job_;
    std::optional<steam::AddJob::Stage> shown_;
    // Steam was running as the work began
    bool was_running_ = false;
};

}
