#include "report_screen.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <thread>
#include <utility>
#include <rex/logging/logger.h>
#include "keyboard_panel.h"
#include "src/Launcher/launcher_style.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace {

// as much as a link to the form holds of it
constexpr size_t kMaxWhat = 1000;
// and as band3's server takes (band3-rooms' internal/reports/report.go)
constexpr size_t kMaxSentWhat = 4000, kMaxContact = 200;
constexpr float kKeysLeft = 290, kKeysTop = 56, kKeysWidth = 700;
constexpr float kPanelLeft = 820, kPanelRight = 1240;

enum class CardId { kWhat, kContact, kRun, kSettings, kDump, kSend, kLook, kForm };

constexpr std::pair<CardId, const char*> kCardIds[] = {
    {CardId::kWhat, "what"}, {CardId::kContact, "contact"}, {CardId::kRun, "run"},   {CardId::kSettings, "settings"},
    {CardId::kDump, "dump"}, {CardId::kSend, "send"},       {CardId::kLook, "look"}, {CardId::kForm, "form"},
};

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
std::string Start(const std::string& text, size_t shown) {
    if (text.size() <= shown) return text;
    size_t end = shown;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) end--;
    return text.substr(0, end) + "\xE2\x80\xA6";
}

}

ReportScreen::ReportScreen(Skin& skin, ReportHost host) : skin_(skin), host_(std::move(host)) {}

void ReportScreen::Show(std::string crash_id) {
    input_.Show();
    typing_ = nullptr;
    crash_id_ = std::move(crash_id);
    board_.Reset();
    // one being made or sent keeps its box
    if (making_.valid() || sending_.valid()) return;
    send_to_ = host_.send_to ? host_.send_to() : std::string();
    box_.Close();
    runs_.clear();
    PickRun(-1);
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

void ReportScreen::PickRun(int run) {
    run_ = run;
    has_dump_ = run >= 0 && !bug_report::DumpOf(runs_[size_t(run)]).empty();
    // asked for again for another run's
    dump_ = false;
}

void ReportScreen::StartTyping(std::string* text) {
    keyboard_.Open(*text, text == &contact_ ? kMaxContact : send_to_.empty() ? kMaxWhat : kMaxSentWhat);
    typing_ = text;
    input_.Show();
    ShowSteamKeyboard();
}

void ReportScreen::Typed(OnScreenKeyboard::Result result) {
    if (result == OnScreenKeyboard::Result::kNone) return;
    if (result == OnScreenKeyboard::Result::kDone) {
        *typing_ = keyboard_.Text();
        // on to what's next
        if (typing_ == &contact_) {
            board_.Reset("send");
        } else if (!what_.empty()) {
            board_.Reset(send_to_.empty() ? "send" : "contact");
        }
    }
    typing_ = nullptr;
    input_.Show();
}

void ReportScreen::Activate(int card) {
    if (making_.valid() || sending_.valid()) return;
    const std::vector<Card> cards = Cards();
    if (card < 0 || size_t(card) >= cards.size()) return;
    const auto id = std::ranges::find(kCardIds, cards[size_t(card)].id, [](const auto& c) { return std::string(c.second); });
    if (id == std::end(kCardIds)) return;
    switch (id->first) {
    case CardId::kWhat: StartTyping(&what_); break;
    case CardId::kContact: StartTyping(&contact_); break;
    case CardId::kRun:
        if (!runs_.empty()) PickRun((run_ + 1) % int(runs_.size()));
        break;
    case CardId::kSettings: settings_ = !settings_; break;
    case CardId::kDump: dump_ = !dump_; break;
    case CardId::kSend:
        if (!Said()) break;
        if (send_to_.empty()) {
            Make(true);
        } else {
            Send();
        }
        break;
    case CardId::kLook: Make(false); break;
    case CardId::kForm:
        if (Said()) Make(true);
        break;
    }
}

bool ReportScreen::Said() {
    if (what_.find_first_not_of(" \n\t") != std::string::npos) return true;
    box_.Show(Box{.title = "What happened?",
                  .lines = {"Say what went wrong first. A sentence is enough."},
                  .options = {"Write it", "Cancel"},
                  .cancel = 1,
                  .chosen = [this](int choice) {
                      if (choice == 0) StartTyping(&what_);
                  }});
    return false;
}

void ReportScreen::Prepare() {
    // its log is still being looked for
    if (reading_.valid()) {
        runs_ = reading_.get();
        PickRun(bug_report::DefaultRun(runs_, host_.from, crash_id_));
    }
    request_ = {};
    request_.what = what_;
    if (run_ >= 0) request_.run = runs_[size_t(run_)];
    if (host_.prepare) host_.prepare(request_, settings_);
}

void ReportScreen::Make(bool for_form) {
    Prepare();
    for_form_ = for_form;
    // what there is to look at is what would be sent
    const bool preview = !for_form && !send_to_.empty();
    if (preview) {
        request_.contact = contact_;
        request_.dump = dump_;
    }
    box_.Show(Box{.title = "Making the report\xE2\x80\xA6"});
    making_ = std::async(std::launch::async,
                         [make = preview ? host_.preview : host_.make, request = request_] { return make(request); });
}

void ReportScreen::Send(std::string zip) {
    if (zip.empty()) {
        Prepare();
        request_.contact = contact_;
        request_.dump = dump_;
    }
    std::promise<Sending> promise;
    sending_ = promise.get_future();
    std::thread([promise = std::move(promise), pack = host_.pack, send = host_.send, request = request_, url = send_to_,
                 zip = std::move(zip), left_out = outcome_.left_out]() mutable {
        Sending out{.zip = std::move(zip), .left_out = std::move(left_out)};
        if (out.zip.empty()) {
            bug_report::Packed packed = pack(request);
            out.zip = std::move(packed.zip);
            out.left_out = std::move(packed.left_out);
            out.sent.error = std::move(packed.error);
        }
        if (out.sent.error.empty()) out.sent = send(url, out.zip);
        promise.set_value(std::move(out));
    }).detach();
    box_.Show(Box{.title = "Sending the report\xE2\x80\xA6", .options = {"Cancel"}, .cancel = 0, .chosen = [this](int) {
                      // it may have got there already; its answer isn't waited for
                      sending_ = {};
                  }});
}

void ReportScreen::Poll() {
    if (Ready(reading_)) {
        runs_ = reading_.get();
        PickRun(bug_report::DefaultRun(runs_, host_.from, crash_id_));
    }
    if (Ready(sending_)) {
        outcome_ = sending_.get();
        ShowSent();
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
                                        Finished();
                                    }});
                  }});
}

void ReportScreen::ShowSent() {
    if (!outcome_.sent.error.empty()) {
        REXLOG_WARN("Report a Bug: not sent: {}", outcome_.sent.error);
        const bool packed = !outcome_.zip.empty();
        Box box{.title = "Couldn't send the report",
                .lines = {outcome_.sent.error, "You can attach it to a public report on GitHub instead."},
                .options = {"Try again", "Use GitHub instead", "Cancel"},
                .cancel = 2,
                .chosen = [this, packed](int choice) {
                    if (choice == 0) Send(packed ? outcome_.zip : std::string());
                    if (choice == 1) Make(true);
                }};
        box_.Show(std::move(box));
        return;
    }
    REXLOG_INFO("Report a Bug: sent, number {}", outcome_.sent.number);
    Box box{.title = "Report sent", .lines = {"Its number is " + outcome_.sent.number + "."}, .options = {"Done"}, .cancel = 0};
    if (!outcome_.left_out.empty()) box.lines.push_back(outcome_.left_out);
    box.lines.push_back(contact_.empty() ? "Thank you!" : "Thank you! You may hear back about it.");
    box.chosen = [this](int) { Finished(); };
    box_.Show(std::move(box));
}

void ReportScreen::Finished() {
    what_.clear();
    outcome_ = {};
    if (host_.back) host_.back();
}

std::vector<Card> ReportScreen::Cards() const {
    // the server's form has a card more, so each is shorter
    const bool send = !send_to_.empty();
    std::vector<Card> out;
    out.push_back({.id = "what",
                   .at = send ? Rect{40, 156, 790, 260} : Rect{40, 156, 790, 306},
                   .title = "What happened?",
                   .text = what_.empty() ? "What went wrong, and what you were doing: the song, the instruments, the menu."
                                         : Start(what_, send ? 80 : 170),
                   .action = what_.empty() ? "Write it" : "Change it"});
    if (send) {
        out.push_back({.id = "contact",
                       .at = {40, 270, 790, 374},
                       .title = "How to reach you",
                       .text = contact_.empty() ? "In case there's a question: a Discord name or an email address."
                                                : Start(contact_, 80),
                       .action = contact_.empty() ? "Write it" : "Change it",
                       .mark = contact_.empty() ? "Optional" : "",
                       .mark_off = true});
    }
    std::string run = "Looking for its log\xE2\x80\xA6";
    if (!reading_.valid()) {
        run = run_ >= 0 ? bug_report::DescribeRun(runs_[size_t(run_)], Today())
                        : std::string("There's no log yet. The report goes without one.");
    }
    out.push_back({.id = "run",
                   .at = send ? Rect{40, 384, 790, 488} : Rect{40, 320, 790, 440},
                   .title = "Which time you played?",
                   .text = std::move(run),
                   .action = runs_.size() > 1 ? "Pick another" : ""});
    const bool dump = send && has_dump_;
    out.push_back({.id = "settings",
                   .at = send ? Rect{40, 498, dump ? 410.0f : 790.0f, 630} : Rect{40, 454, 790, 574},
                   .title = dump ? "Changed settings" : "Settings you've changed",
                   .text = "Passwords, keys and account names are never included.",
                   .action = settings_ ? "Leave them out" : "Include them",
                   .mark = settings_ ? "Included" : "Left out",
                   .mark_off = !settings_});
    if (dump) {
        out.push_back({.id = "dump",
                       .at = {420, 498, 790, 630},
                       .title = "Crash dump",
                       .text = "Part of band3's memory. It helps, but private details can't be taken out.",
                       .action = dump_ ? "Leave it out" : "Include it",
                       .mark = dump_ ? "Included" : "Left out",
                       .mark_off = !dump_});
    }
    const float x0 = kPanelLeft + 20, x1 = kPanelRight - 20;
    out.push_back({.id = "send",
                   .look = Card::Look::kButton,
                   .at = send ? Rect{x0, 484, x1, 536} : Rect{x0, 456, x1, 508},
                   .title = send ? "Send the report" : "Make the report"});
    out.push_back({.id = "look",
                   .look = Card::Look::kLink,
                   .at = send ? Rect{x0 - 8, 542, x1, 574} : Rect{x0 - 8, 514, x1, 550},
                   .title = "See what's in it"});
    if (send) {
        out.push_back({.id = "form",
                       .look = Card::Look::kLink,
                       .at = {x0 - 8, 576, x1, 608},
                       .title = "Use GitHub's public form instead"});
    }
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
        const bool contact = typing_ == &contact_;
        const KeyboardPanel look{.heading = contact ? "How to reach you" : "What happened?",
                                 .hint = contact ? "A Discord name or an email address. Only band3's developer sees it."
                                         : send_to_.empty()
                                             ? "A plugged-in keyboard types here too. Leave out anything private."
                                             : "A plugged-in keyboard types here too.",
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

    const bool send = !send_to_.empty();
    DrawSetupHeader(dl, page, skin_, "Report a Bug", std::nullopt,
                    send ? "Nothing is sent until you press Send" : "Nothing is sent until you submit it on GitHub");
    const std::vector<Card> cards = Cards();
    DrawPanel(dl, page.At(kPanelLeft, 156), page.At(kPanelRight, send ? 630.0f : 574.0f), skin_);
    const float x = kPanelLeft + 20, width = kPanelRight - kPanelLeft - 40;
    PaintText(dl, page.At(x, 172), kCaps(text::kPanelHeading), color::kText, "What's in the report");
    float y = 216;
    for (const std::string_view line :
         {std::string_view("Your words, band3's log from the time you picked, and its crash report if it crashed."),
          std::string_view("Your words go as you typed them. From the rest, band3 takes out profile names, Xbox IDs, "
                           "network addresses, passwords and your computer account's name."),
          send ? std::string_view("It goes through band3's server to a private GitHub repository only band3's "
                                  "developer can see. Its files are deleted after 90 days.")
               : std::string_view("It's a public report on GitHub: look through the file first if you're not sure.")}) {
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
