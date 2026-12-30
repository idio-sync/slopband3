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
#include "src/Net/report_sender.h"
#include "src/bug_report_files.h"

// Report a Bug, from the menu, the pause menu and the crash notice: what
// happened, in the player's words, and which run it happened in. It makes a zip
// with that run's log, cleaned of the player's details. With a server to send to
// (report_url) band3 sends it there, and it stays private; without one, or when
// the player would rather, it opens GitHub's public form for them to drag it onto.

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
    // where reports are sent; empty for nowhere
    std::function<std::string()> send_to;
    // these three aren't on the screen's thread either: the report for the
    // server, the same as a file to look through, and sending it
    std::function<bug_report::Packed(const bug_report::Request&)> pack;
    std::function<bug_report::Made(const bug_report::Request&)> preview;
    std::function<report_sender::Sent(const std::string& url, const std::string& zip)> send;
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
    void StartTyping(std::string* text);
    // "Say what went wrong first", when nothing has been
    bool Said();
    void PickRun(int run);
    // the request, from what's on the screen
    void Prepare();
    // makes the zip, for the form or only to look at
    void Make(bool for_form);
    // sends the report, or once more the one that didn't get there
    void Send(std::string zip = {});
    void Poll();
    void ShowMade();
    void ShowSent();
    void Finished();
    std::vector<Card> Cards() const;

    Skin& skin_;
    ReportHost host_;
    ScreenInput input_;
    BoxLayer box_;
    Board board_;
    OnScreenKeyboard keyboard_;
    // what's being typed: what_ or contact_; null for neither
    std::string* typing_ = nullptr;

    // where to send to, as the screen opened
    std::string send_to_;
    std::string what_;
    std::string contact_;
    std::string crash_id_;
    bool settings_ = true;
    // the runs there are, once they're read, and the one picked
    std::future<std::vector<bug_report::Run>> reading_;
    std::vector<bug_report::Run> runs_;
    int run_ = -1;
    // the crash dump: whether the run left one, and whether it goes too
    bool has_dump_ = false;
    bool dump_ = false;

    std::future<bug_report::Made> making_;
    bug_report::Request request_;
    bug_report::Made made_;
    bool for_form_ = false;

    struct Sending {
        report_sender::Sent sent;
        std::string zip, left_out;
    };
    // from a thread that's left to itself when the player cancels
    std::future<Sending> sending_;
    Sending outcome_;
};

}
