#include "report_screen.h"
#include <chrono>
#include <ctime>
#include <utility>
#include <rex/logging/logger.h>
#include "keyboard_panel.h"
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// as much as a link to the form holds of it
constexpr size_t kMaxWhat = 1000;
constexpr float kKeysLeft = 290, kKeysTop = 56, kKeysWidth = 700;
constexpr float kPanelLeft = 820, kPanelRight = 1240;

enum CardIndex { kWhat, kRun, kSettings, kMake, kLook };

std::string Today() {
    const std::time_t now = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    char text[16];
    std::strftime(text, sizeof(text), "%Y-%m-%d", &t);
    return text;
}

template <typename T>
bool Ready(std::future<T>& future) {
    return future.valid() && future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

// the start of what was typed, for its card
std::string Start(const std::string& text) {
    constexpr size_t kShown = 170;
    if (text.size() <= kShown) return text;
    size_t end = kShown;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) end--;
    return text.substr(0, end) + "\xE2\x80\xA6";
}

}

ReportScreen::ReportScreen(Skin& skin, ReportHost host) : skin_(skin), host_(std::move(host)) {}

void ReportScreen::Show(std::string crash_id) {
    input_.Show();
    typing_ = false;
    crash_id_ = std::move(crash_id);
    board_.Reset();
    // one being made keeps its box
    if (making_.valid()) return;
    box_.Close();
    runs_.clear();
    run_ = -1;
    if (host_.runs) reading_ = std::async(std::launch::async, host_.runs);
}

void ReportScreen::Back() {
    if (box_.Up()) {
        box_.Handle(Action::kBack);
    } else if (typing_) {
        Typed(OnScreenKeyboard::Result::kCancelled);
    } else if (host_.back) {
        host_.back();
    }
}

void ReportScreen::StartTyping() {
    keyboard_.Open(what_, kMaxWhat);
    typing_ = true;
    input_.Show();
    ShowSteamKeyboard();
}

void ReportScreen::Typed(OnScreenKeyboard::Result result) {
    if (result == OnScreenKeyboard::Result::kNone) return;
    if (result == OnScreenKeyboard::Result::kDone) {
        what_ = keyboard_.Text();
        if (!what_.empty()) board_.Reset("make");
    }
    typing_ = false;
    input_.Show();
}

void ReportScreen::Activate(int card) {
    if (making_.valid()) return;
    switch (card) {
    case kWhat: StartTyping(); break;
    case kRun:
        if (!runs_.empty()) run_ = (run_ + 1) % int(runs_.size());
        break;
    case kSettings: settings_ = !settings_; break;
    case kMake:
        if (what_.empty()) {
            box_.Show(Box{.title = "What happened?",
                          .lines = {"Say what went wrong first. A sentence is enough."},
                          .options = {"Write it", "Cancel"},
                          .cancel = 1,
                          .chosen = [this](int choice) {
                              if (choice == 0) StartTyping();
                          }});
        } else {
            Make(true);
        }
        break;
    case kLook: Make(false); break;
    default: break;
    }
}

void ReportScreen::Make(bool for_form) {
    // its log is still being looked for
    if (reading_.valid()) {
        runs_ = reading_.get();
        run_ = bug_report::DefaultRun(runs_, host_.from, crash_id_);
    }
    for_form_ = for_form;
    request_ = {};
    request_.what = what_;
    if (run_ >= 0) request_.run = runs_[size_t(run_)];
    if (host_.prepare) host_.prepare(request_, settings_);
    box_.Show(Box{.title = "Making the report\xE2\x80\xA6"});
    making_ = std::async(std::launch::async, [make = host_.make, request = request_] { return make(request); });
}

void ReportScreen::Poll() {
    if (Ready(reading_)) {
        runs_ = reading_.get();
        run_ = bug_report::DefaultRun(runs_, host_.from, crash_id_);
    }
    if (!Ready(making_)) return;
    made_ = making_.get();
    box_.Close();
    if (!made_.error.empty()) {
        REXLOG_WARN("Report a Bug: {}", made_.error);
        box_.Show(Box{.title = "Couldn't make the report", .lines = {made_.error}, .options = {"OK"}, .cancel = 0});
        return;
    }
    REXLOG_INFO("Report a Bug: made {}", made_.zip.filename().string());
    if (for_form_) {
        ShowMade();
    } else if (host_.open_zip) {
        host_.open_zip(made_);
    }
}

void ReportScreen::ShowMade() {
    box_.Show(Box{.title = "One more step",
                  .lines = {"GitHub's form opens in your browser. Drag " + made_.zip.filename().string() +
                                " from its folder into the form's Log box, then press Create.",
                            "You'll need a GitHub account, and anyone can see the report and the file."},
                  .options = {"Open GitHub", "Not now"},
                  .cancel = 1,
                  .chosen = [this](int choice) {
                      if (choice != 0) return;
                      if (host_.open_form) host_.open_form(request_, made_);
                      box_.Show(Box{.title = "Finish it in your browser",
                                    .lines = {"Drag " + made_.zip.filename().string() +
                                              " into the form's Log box, then press Create."},
                                    .options = {"Done", "Open them again"},
                                    .cancel = 0,
                                    .chosen = [this](int again) {
                                        if (again == 1) {
                                            ShowMade();
                                            return;
                                        }
                                        what_.clear();
                                        if (host_.back) host_.back();
                                    }});
                  }});
}

std::vector<Card> ReportScreen::Cards() const {
    std::vector<Card> out(5);
    out[kWhat] = {.id = "what",
                  .at = {40, 156, 790, 306},
                  .title = "What happened?",
                  .text = what_.empty() ? "What went wrong, and what you were doing: the song, the instruments, the menu."
                                        : Start(what_),
                  .action = what_.empty() ? "Write it" : "Change it"};
    std::string run = "Looking for its log\xE2\x80\xA6";
    if (!reading_.valid()) {
        run = run_ >= 0 ? bug_report::DescribeRun(runs_[size_t(run_)], Today())
                        : std::string("There's no log yet. The report goes without one.");
    }
    out[kRun] = {.id = "run",
                 .at = {40, 320, 790, 440},
                 .title = "Which time you played?",
                 .text = std::move(run),
                 .action = runs_.size() > 1 ? "Pick another" : ""};
    out[kSettings] = {.id = "settings",
                      .at = {40, 454, 790, 574},
                      .title = "Settings you've changed",
                      .text = "Passwords, keys and account names are never included.",
                      .action = settings_ ? "Leave them out" : "Include them",
                      .mark = settings_ ? "Included" : "Left out",
                      .mark_off = !settings_};
    out[kMake] = {.id = "make",
                  .look = Card::Look::kButton,
                  .at = {kPanelLeft + 20, 456, kPanelRight - 20, 508},
                  .title = "Make the report"};
    out[kLook] = {.id = "look",
                  .look = Card::Look::kLink,
                  .at = {kPanelLeft + 12, 514, kPanelRight - 20, 550},
                  .title = "See what's in it"};
    return out;
}

void ReportScreen::Handle(Action action) {
    if (box_.Up()) {
        box_.Handle(action);
        return;
    }
    if (typing_) {
        // Start is Done, as the keyboard says; B gives up
        Typed(keyboard_.Handle(action));
        return;
    }
    const std::vector<Card> cards = Cards();
    switch (action) {
    case Action::kUp:
    case Action::kDown:
    case Action::kLeft:
    case Action::kRight: board_.Move(cards, action); break;
    case Action::kSelect: Activate(board_.Selected(cards)); break;
    case Action::kBack: Back(); break;
    default: break;
    }
}

void ReportScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game) {
    Poll();
    if (typing_) {
        // a plugged-in keyboard types: of its keys only the arrows move over the
        // ones on screen
        bool edited = false;
        Typed(TypeIntoKeyboard(keyboard_, io, edited));
        if (typing_) {
            for (const Action a : input_.Read(pads)) {
                const bool typed = a == Action::kSecondary || a == Action::kReset || a == Action::kSelect ||
                                   a == Action::kBack;
                if (typing_ && !(typed && input_.Keyboard())) Handle(a);
            }
        }
    } else {
        for (const Action a : input_.Read(pads)) Handle(a);
    }

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##report", io, skin_, over_game);
    if (typing_) {
        // sentences: room for a few lines, over keys wider than they're tall
        const KeyboardPanel look{.heading = "What happened?",
                                 .hint = "A plugged-in keyboard types here too. Leave out anything private.",
                                 .x = kKeysLeft + 30,
                                 .y = kKeysTop + 30,
                                 .width = kKeysWidth - 60,
                                 .lines = 4,
                                 .key_height = 36};
        const float height = 30 + KeyboardPanelHeight(keyboard_, look, 1) + 26;
        DrawPanel(dl, page.At(kKeysLeft, kKeysTop), page.At(kKeysLeft + kKeysWidth, kKeysTop + height), skin_);
        Typed(DrawKeyboardPanel(dl, page, keyboard_, look, skin_, input_.Clicked()));
        const HelpItem help[] = {{HelpButton::kA, input_.Keyboard() ? "Done" : "Type"}, {HelpButton::kB, "Cancel"}};
        const int hovered =
            DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false, skin_);
        if (typing_ && hovered >= 0 && input_.Clicked()) {
            Typed(hovered == 1         ? OnScreenKeyboard::Result::kCancelled
                  : input_.Keyboard() ? OnScreenKeyboard::Result::kDone
                                       : keyboard_.Handle(Action::kSelect));
        }
        EndScreen();
        return;
    }

    DrawSetupHeader(dl, page, skin_, "Report a Bug", std::nullopt, "Nothing is sent until you submit it on GitHub");
    const std::vector<Card> cards = Cards();
    DrawPanel(dl, page.At(kPanelLeft, 156), page.At(kPanelRight, 574), skin_);
    const float x = kPanelLeft + 20, width = kPanelRight - kPanelLeft - 40;
    PaintText(dl, page.At(x, 172), kCaps(text::kPanelHeading), color::kText, "What's in the report");
    float y = 216;
    for (const std::string_view line :
         {std::string_view("Your words, band3's log from the time you picked, and its crash report if it crashed."),
          std::string_view("Your words go as you typed them. From the rest, band3 takes out profile names, Xbox IDs, "
                           "network addresses, passwords and your computer account's name."),
          std::string_view("It's a public report on GitHub: look through the file first if you're not sure.")}) {
        y += DrawPageText(dl, page, x, y, width, line, color::kBody) + 10;
    }
    const int clicked = board_.Draw(dl, page, io, input_, skin_, cards, !box_.Up());

    const HelpItem help[] = {{HelpButton::kA, "Select"},
                             {HelpButton::kB, box_.Up()          ? std::string("Cancel")
                                              : host_.back_label ? host_.back_label()
                                                                 : std::string("Back")}};
    const int hovered =
        DrawHelpBar(dl, ImVec2(0, page.At(0, 664).y), io.DisplaySize, help, input_.Keyboard(), false, skin_);
    if (box_.Up()) {
        box_.Draw(dl, io, skin_, input_, hovered);
    } else if (clicked >= 0) {
        Activate(clicked);
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

}
