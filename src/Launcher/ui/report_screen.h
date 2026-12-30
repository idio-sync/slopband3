#pragma once
#include <functional>
#include <future>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <imgui.h>
#include "board.h"
#include "box_layer.h"
#include "onscreen_keyboard.h"
#include "screen_kit.h"
#include "skin.h"
#include "src/bug_report_files.h"

// Report a Bug, from the menu, the pause menu and the crash notice: what
// happened, in the player's words, and which run it happened in. It makes a zip
// with that run's log, cleaned of the player's details, then opens the GitHub
// form for them to drag it onto. band3 sends nothing itself.

namespace band3::launcher::ui {

struct ReportHost {
    bug_report::Opened from = bug_report::Opened::kLauncher;
    // these two read and write files, on a thread of their own
    std::function<std::vector<bug_report::Run>()> runs;
    std::function<bug_report::Made(const bug_report::Request&)> make;
    // fills in the request's folder, setup, settings and known details
    std::function<void(bug_report::Request&, bool settings)> prepare;
    // the GitHub form in the browser, and the zip in its folder beside it
    std::function<void(const bug_report::Request&, const bug_report::Made&)> open_form;
    std::function<void(const bug_report::Made&)> open_zip;
    std::function<void()> back;
    std::function<std::string()> back_label;
};

class ReportScreen {
public:
    ReportScreen(Skin& skin, ReportHost host);

    // shown, on the run that crashed for the crash notice's (`crash_id`). What
    // was typed before is kept until a report's made of it.
    void Show(std::string crash_id = {});
    // `over_game`: over the dimmed game, from the pause menu
    void Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game);
    // B or the pause bind
    void Back();

private:
    void Handle(Action action);
    void Activate(int card);
    void Typed(OnScreenKeyboard::Result result);
    void StartTyping();
    // makes the zip, for the form or only to look at
    void Make(bool for_form);
    void Poll();
    void ShowMade();
    std::vector<Card> Cards() const;

    Skin& skin_;
    ReportHost host_;
    ScreenInput input_;
    BoxLayer box_;
    Board board_;
    OnScreenKeyboard keyboard_;
    bool typing_ = false;

    std::string what_;
    std::string crash_id_;
    bool settings_ = true;
    // the runs there are, once they're read, and the one picked
    std::future<std::vector<bug_report::Run>> reading_;
    std::vector<bug_report::Run> runs_;
    int run_ = -1;

    std::future<bug_report::Made> making_;
    bug_report::Request request_;
    bug_report::Made made_;
    bool for_form_ = false;
};

}
