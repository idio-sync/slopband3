#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <imgui.h>
#include "board.h"
#include "box_layer.h"
#include "find_game_screen.h"
#include "screen_kit.h"
#include "setup_model.h"
#include "skin.h"
#include "src/Content/version_install.h"
#include "src/Launcher/version_job.h"

// Setup's second step, and Settings' Game version: which version plays over
// the player's copy. Title Update 5 can be downloaded; either can be added
// from a .zip or a folder the player has. Every way to Deluxe shows that this
// project isn't MiloHax's first.

namespace band3::launcher::ui {

struct GameVersionHost {
    std::function<std::filesystem::path()> game_data_root;
    // the game_version setting becomes `value`, saved: "" when the game can
    // be played with it, or why not
    std::function<std::string(const std::string& value)> choose;
    std::function<void()> back;
    std::function<std::string()> back_label;
    // the Deluxe newer than one of this commit; nullopt for none, or not known
    std::function<std::optional<update::DeluxeNews>(std::string_view commit)> newer_deluxe;
    // setup's steps, while it's setup showing the screen
    std::function<std::optional<SetupSteps>()> steps;
};

class GameVersionScreen {
public:
    GameVersionScreen(Skin& skin, GameVersionHost host);

    void Show();
    void Draw(ImGuiIO& io, std::span<const NavPad> pads);

private:
    void Handle(Action action);
    void Activate(VersionAction action);
    // what it does, its notice accepted
    void Run(VersionAction action);
    void PickFiles(content::GameVersion version);
    // the player's copy, for an update that goes on its default.xex
    content::UpdateBase Base() const;
    // files the player picked: "" once they're being asked about or added
    std::string UseFiles(const std::filesystem::path& picked);
    // asks what there is to ask about them, then adds them
    void Consider(const content::VersionCandidate& candidate);
    void WarnUnknown(const content::VersionCandidate& candidate);
    void Start(std::unique_ptr<VersionJob> job, bool download);
    void PollJob();
    void Choose(const std::string& value);
    void RefreshFacts();

    Skin& skin_;
    GameVersionHost host_;
    ScreenInput input_;
    BoxLayer box_;
    Board board_;
    // picking a version's files, over this screen
    FindGameScreen files_;
    bool picking_ = false;
    // the version whose row the files are being picked for
    content::GameVersion asked_ = content::GameVersion::kTu5;

    std::unique_ptr<VersionJob> job_;
    bool downloading_ = false;

    VersionFacts facts_;
    std::filesystem::path facts_root_;
    uint64_t facts_revision_ = 0;
    bool facts_read_ = false;
};

}
