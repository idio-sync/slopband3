#include "hub_screen.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include "src/sdk_compat/filesystem.h"
#include "src/Content/ark_archive.h"
#include "src/Content/game_song_list.h"
#include "src/Content/game_version.h"
#include "src/Content/package_songs.h"
#include "src/Launcher/launcher_style.h"
#include "src/Net/update_release.h"
#include "src/build_tag.h"
#include "setup_model.h"
#include "skin_images.h"
#include "widgets.h"

namespace band3::launcher::ui {

struct HubScreen::Facts {
    std::mutex mutex;
    bool done = false;
    std::optional<content::DeluxeBuild> deluxe;
    int songs = 0;
    std::optional<Played> last;
};

namespace {

// the score history's last few lines
std::string HistoryTail(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const std::streamoff size = in.tellg();
    const std::streamoff start = std::max<std::streamoff>(0, size - 16384);
    in.seekg(start);
    std::string tail(size_t(size - start), '\0');
    in.read(tail.data(), std::streamsize(tail.size()));
    return tail;
}


// the card's facts, read off the disk
void ReadFacts(const std::shared_ptr<HubScreen::Facts>& facts, std::filesystem::path root,
               std::filesystem::path user_data) {
    std::optional<content::DeluxeBuild> deluxe;
    if (const auto dtb = GameFiles(root).Read("dx/locale/gen/dx_version.dtb")) {
        const auto bytes = std::span(reinterpret_cast<const uint8_t*>(dtb->data()), dtb->size());
        deluxe = content::DeluxeBuildOf(content::DecryptDtb(bytes));
    }
    // the songs the game listed when it last ran, and band3's packages', once each
    std::set<std::string> shortnames;
    auto add = [&](std::string name) {
        for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
        shortnames.insert(std::move(name));
    };
    for (const content::ListedSong& s : content::LastGameSongs()) add(s.shortname);
    for (const content::PackageSongs& p : content::PackageSongsNow(std::chrono::milliseconds(0))) {
        for (const content::DtaSong& s : p.songs) add(s.shortname);
    }
    const auto last = LastPlayed(HistoryTail(user_data / "score_history.jsonl"));
    std::lock_guard lock(facts->mutex);
    facts->deluxe = deluxe;
    facts->songs = int(shortnames.size());
    facts->last = last;
    facts->done = true;
}


}

HubScreen::HubScreen(Skin& skin, HubHost host) : skin_(skin), host_(std::move(host)) {}

HubScreen::~HubScreen() = default;

void HubScreen::Show() {
    selected_ = 0;
    box_.reset();
    input_.Show();
}

void HubScreen::ShowBox(Box box) {
    box_ = std::move(box);
    box_frame_ = ImGui::GetFrameCount();
}

std::string HubScreen::DeluxeCommit() const {
    if (!facts_) return "";
    std::lock_guard lock(facts_->mutex);
    return facts_->deluxe ? facts_->deluxe->commit : "";
}

void HubScreen::Handle(Action action) {
    if (box_) {
        if (const auto picked = StepBox(*box_, action)) {
            const auto chosen = std::move(box_->chosen);
            box_.reset();
            if (chosen) chosen(*picked);
        }
        return;
    }
    const int count = int(menu_.size());
    switch (action) {
    case Action::kUp:
    case Action::kDown: selected_ = MoveSelection(selected_, action == Action::kUp ? -1 : 1, count, true); break;
    case Action::kSelect: Pick(selected_); break;
    // B goes to Quit, as RB3's main menu does; it doesn't quit
    case Action::kBack: selected_ = count - 1; break;
    case Action::kPlay:
        if (host_.pick) host_.pick(HubItem::kPlay);
        break;
    default: break;
    }
}

void HubScreen::Pick(int index) {
    if (index < 0 || index >= int(menu_.size()) || !host_.pick) return;
    host_.pick(menu_[size_t(index)].item);
}

void HubScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads) {
    const bool found = host_.game_found ? host_.game_found() : true;
    update_ = host_.update ? host_.update() : std::nullopt;
    menu_ = HubMenu(found, update_ ? update_->offer : UpdateOffer::kNone, host_.play_ok ? host_.play_ok() : true);
    selected_ = std::clamp(selected_, 0, int(menu_.size()) - 1);

    // the card's facts, again when the game or its version changes
    const std::filesystem::path root = host_.game_data_root ? host_.game_data_root() : std::filesystem::path();
    const uint64_t versions = content::VersionRevision();
    if (!facts_started_ || root != facts_root_ || versions != facts_versions_) {
        facts_versions_ = versions;
        facts_started_ = true;
        facts_root_ = root;
        facts_ = std::make_shared<Facts>();
        std::thread(ReadFacts, facts_, root,
                    host_.user_data_root ? host_.user_data_root() : std::filesystem::path())
            .detach();
    }

    for (const Action a : input_.Read(pads)) Handle(a);

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##hub", io, skin_);
    DrawTitle(dl, page.At(70, 18), "band3", text::kHubTitle);
    DrawStrip(dl, page.At(0, 132), page.At(770, 166), skin_);
    PaintText(dl, page.At(96, 138), kCaps(text::kStrip), color::kStripText, "Rock Band 3 for PC");

    // the menu, its items closer together when there are too many to fit
    // above the help bar (Set Up Rock Band 3 and an update's two)
    const TextStyle item_style = kCaps(text::kHubMenu);
    const float top = found ? 212 : 200;
    const float step = std::min(54.0f, (656.0f - top) / float(std::max<size_t>(menu_.size(), 1)));
    const auto item_rect = [&](int i) {
        const float y = top + step * i;
        const float w = TextWidth(item_style, HubItemName(menu_[size_t(i)].item)) / page.scale;
        return ToRect(page.At(62, y), page.At(76 + w + 14, y + step - 2));
    };
    Rect bar;
    if (box_ || menu_.empty()) {
        glide_.Reset();
    } else {
        bar = glide_.Follow(item_rect(selected_), ImGui::GetTime());
        DrawHighlight(dl, RectMin(bar), RectMax(bar), skin_, Px(4));
    }
    for (int i = 0; i < int(menu_.size()); i++) {
        const HubEntry& e = menu_[size_t(i)];
        const std::string_view name = HubItemName(e.item);
        const float y = top + step * i;
        const Rect r = item_rect(i);
        const ImVec2 min = RectMin(r), max = RectMax(r);
        const ImU32 col = e.enabled ? color::kText : IM_COL32(242, 242, 242, 130);
        SplitByBar(dl, min, max, bar, [&](bool lit) {
            PaintText(dl, page.At(76, y + 1), item_style, lit ? color::kOnYellow : col, name);
        });
        if (!box_ && ImGui::IsMouseHoveringRect(min, max)) {
            if (input_.MouseMoved()) selected_ = i;
            if (input_.Clicked()) Pick(i);
        }
    }

    // why Get update only opens the page, under the menu, where it fits above
    // the help bar (with Set Up Rock Band 3 too it doesn't; the log says why)
    if (update_ && update_->offer == UpdateOffer::kPage && !update_->why_not.empty()) {
        float ty = top + step * float(menu_.size()) + 10;
        const auto lines = WrapText(kPlain(text::kBody), update_->why_not, Px(600));
        if (ty + text::kBodyLine * float(lines.size()) <= 660) {
            for (const std::string& line : lines) {
                PaintText(dl, page.At(76, ty), kPlain(text::kBody), IM_COL32(195, 199, 210, 255), line);
                ty += text::kBodyLine;
            }
        }
    }

    // a tip under the menu, where the update's items would run into it
    if (found && !update_) {
        const float y = top + step * float(menu_.size()) + 23;
        dl->AddRectFilled(page.At(76, y + 5), page.At(98, y + 13), IM_COL32(185, 184, 29, 255));
        PaintText(dl, page.At(108, y), kCaps(22), color::kText, "Tip");
        float ty = y + 28;
        for (const std::string& line :
             WrapText(kPlain(text::kBody),
                      "In game, press Escape or hold both stick clicks for a second for the pause "
                      "menu and these settings.",
                      Px(600))) {
            PaintText(dl, page.At(108, ty), kPlain(text::kBody), IM_COL32(195, 199, 210, 255), line);
            ty += text::kBodyLine;
        }
    }

    DrawCard(dl, page, found);

    const HelpItem help[] = {{HelpButton::kA, "Select"}, {HelpButton::kB, box_ ? "Cancel" : "Go to Quit"}};
    const ImVec2 bar_min(0, page.At(0, 664).y);
    const int hovered = DrawHelpBar(dl, bar_min, io.DisplaySize, help, input_.Keyboard(), false, skin_);
    if (found && !box_) {
        const char* hint = input_.Keyboard() ? "F5 plays from any screen" : "Start plays from any screen";
        const TextStyle style = kCaps(20);
        const float w = TextWidth(style, hint);
        PaintText(dl, ImVec2(io.DisplaySize.x - Px(28) - w, (bar_min.y + io.DisplaySize.y) * 0.5f - Px(19) * 0.5f),
                  style, IM_COL32(195, 199, 210, 255), hint);
    }
    if (box_) {
        const int option = DrawBox(dl, ImVec2(0, 0), io.DisplaySize, *box_, skin_);
        if (option >= 0 && input_.MouseMoved()) box_->selected = option;
        if (option >= 0 && input_.Clicked() && ImGui::GetFrameCount() != box_frame_) {
            box_->selected = option;
            Handle(Action::kSelect);
        } else if (option < 0 && hovered >= 0 && input_.Clicked() && ImGui::GetFrameCount() != box_frame_) {
            Handle(hovered == 0 ? Action::kSelect : Action::kBack);
        }
    } else if (hovered >= 0 && input_.Clicked()) {
        Handle(hovered == 0 ? Action::kSelect : Action::kBack);
    }
    EndScreen();
}

void HubScreen::DrawCard(ImDrawList* dl, const Page& page, bool found) {
    // the panel's as tall as what's in it: drawn under it once that's known
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    const float x = 826, width = 368;
    float y = 176;
    DrawCardFacts(dl, page, found, x, width, y);
    dl->ChannelsSetCurrent(0);
    DrawPanel(dl, page.At(800, 150), page.At(1220, std::max(y + 24, 330.0f)), skin_);
    dl->ChannelsMerge();
}

void HubScreen::DrawCardFacts(ImDrawList* dl, const Page& page, bool found, float x, float width, float& y) {
    const TextStyle heading = kCaps(text::kBoxTitle);
    const TextStyle key = kCaps(21);
    const auto at = [&](float px, float py) { return page.At(px, py); };
    // a line: a caps name on the left, its value on the right
    const auto line = [&](std::string_view name, std::string_view value, ImU32 value_color, float height = 36) {
        PaintText(dl, at(x, y + (height - 21) * 0.5f), key, color::kText, name);
        const float vw = TextWidth(key, value);
        PaintText(dl, ImVec2(at(x + width, 0).x - vw, at(0, y + (height - 21) * 0.5f).y), key, value_color, value);
        dl->AddLine(at(x, y + height), at(x + width, y + height), color::kHairline);
        y += height;
    };
    const std::string full_root = rex::string::PathToUTF8(facts_root_.empty() ? std::filesystem::path("(not set)")
                                                                          : facts_root_);
    const auto fit_root = [&](const TextStyle& style) {
        return ShortPath(full_root, Px(width), [&](std::string_view s) { return TextWidth(style, s); });
    };
    if (!found) {
        const GameDataProblem problem = host_.game_problem ? host_.game_problem() : GameDataProblem::kNone;
        const bool wrong_xex = problem == GameDataProblem::kXexNotRockBand3;
        // the copy is fine; it's its version that's to be added
        const bool version =
            problem == GameDataProblem::kXexWrongVersion || problem == GameDataProblem::kVersionMissing;
        // nothing chosen or nothing there: what band3 needs, not what's wrong
        const bool nothing = problem == GameDataProblem::kNone || problem == GameDataProblem::kFolderMissing;
        PaintText(dl, at(x, y), heading, color::kText, ProblemTitle(problem), Px(width));
        y += 36;
        DrawRule(dl, at(x, y + 2), at(x + width, y + 6), skin_);
        y += 18;
        for (const std::string& l :
             WrapText(kPlain(text::kBody),
                      nothing ? "band3 plays your own copy of Rock Band 3: a disc image (.iso) or a Games on "
                                "Demand copy. Set Up Rock Band 3 looks for it, then lets you browse."
                              : DescribeProblem(problem),
                      Px(width))) {
            PaintText(dl, at(x, y), kPlain(text::kBody), color::kBody, l);
            y += text::kBodyLine;
        }
        y += 12;
        PaintText(dl, at(x, y + 7), key, color::kText, version ? "Your copy" : "Looked in");
        const char* none = version ? "Needs a version" : wrong_xex ? "Can't run it" : "No game here";
        const float vw = TextWidth(key, none);
        PaintText(dl, ImVec2(at(x + width, 0).x - vw, at(0, y + 7).y), key, color::kBad, none);
        dl->AddCircleFilled(ImVec2(at(x + width, 0).x - vw - Px(12), at(0, y + 18).y), Px(5), color::kBad);
        y += 40;
        PaintText(dl, at(x, y), kPlain(20), color::kMuted, fit_root(kPlain(20)));
        y += 24;
        return;
    }

    PaintText(dl, at(x, y), heading, color::kText, "Ready to play");
    y += 36;
    DrawRule(dl, at(x, y + 2), at(x + width, y + 6), skin_);
    y += 18;
    // Rock Band 3, found, and where
    PaintText(dl, at(x, y + 7), key, color::kText, "Rock Band 3");
    {
        const char* found_text = "Found";
        const float vw = TextWidth(key, found_text);
        PaintText(dl, ImVec2(at(x + width, 0).x - vw, at(0, y + 7).y), key, color::kText, found_text);
        dl->AddCircleFilled(ImVec2(at(x + width, 0).x - vw - Px(12), at(0, y + 18).y), Px(5), color::kGood);
        y += 34;
        PaintText(dl, at(x, y), kPlain(20), color::kMuted, fit_root(kPlain(20)));
        y += 26;
        dl->AddLine(at(x, y), at(x + width, y), color::kHairline);
    }

    std::optional<content::DeluxeBuild> deluxe;
    int songs = 0;
    std::optional<Played> last;
    bool done = false;
    if (facts_) {
        std::lock_guard lock(facts_->mutex);
        done = facts_->done;
        deluxe = facts_->deluxe;
        songs = facts_->songs;
        last = facts_->last;
    }
    if (done) {
        const auto news = deluxe && host_.newer_deluxe ? host_.newer_deluxe(deluxe->commit) : std::nullopt;
        const std::string version = deluxe ? "Deluxe " + deluxe->version : std::string("Title Update 5");
        if (!news) {
            line("Version", version, color::kText);
        } else {
            // how old it is under it, as the game's folder is under Found
            PaintText(dl, at(x, y + 7), key, color::kText, "Version");
            PaintText(dl, ImVec2(at(x + width, 0).x - TextWidth(key, version), at(0, y + 7).y), key, color::kText,
                      version);
            y += 34;
            PaintText(dl, at(x, y), kPlain(20), news->Days() >= kDeluxeOldDays ? color::kWarn : color::kMuted,
                      DeluxeCardText(*news));
            y += 26;
            dl->AddLine(at(x, y), at(x + width, y), color::kHairline);
        }
        // the songs the game listed when it last ran: none before its first
        if (songs > 0) line("Songs", Thousands(size_t(songs)), color::kText);
    }
    line("band3", update::ShownVersion(BuildTag()), color::kText);
    if (update_) line("Newer nightly", update_->date, color::kGood);

    // the controllers plugged in: how many, and RB3's icons for them
    std::vector<IconCell> icons;
    if (host_.controllers) {
        for (const HubController& c : host_.controllers()) {
            if (c.midi_drums) icons.push_back({2, 0});
            else if (c.midi_keys) icons.push_back({3, 0});
            else if (c.sub_type) {
                if (const auto icon = IconFor(*c.sub_type)) icons.push_back(*icon);
                else icons.push_back({-1, -1});
            }
        }
    }
    PaintText(dl, at(x, y + 12), key, color::kText,
              icons.empty()      ? std::string("Controllers")
              : icons.size() == 1 ? std::string("1 controller")
                                  : std::to_string(icons.size()) + " controllers");
    float ix = x + width - 30;
    if (icons.empty()) {
        const char* none = "None yet";
        const float vw = TextWidth(key, none);
        PaintText(dl, ImVec2(at(x + width, 0).x - vw, at(0, y + 12).y), key, color::kMuted, none);
    }
    for (auto it = icons.rbegin(); it != icons.rend() && ix > x + 170; ++it) {
        if (it->column < 0) {
            // a gamepad: no icon of its own in RB3's sheet, so a PAD pill
            const float pw = TextWidth(kCaps(18), "Pad") / page.scale + 16;
            const ImVec2 pmin = at(ix + 30 - pw, y + 9), pmax = at(ix + 30, y + 35);
            dl->AddRect(pmin, pmax, color::kSoft, Px(13), 0, Px(2));
            PaintText(dl, ImVec2((pmin.x + pmax.x - TextWidth(kCaps(18), "Pad")) * 0.5f, at(0, y + 13).y), kCaps(18),
                      color::kSoft, "Pad");
            ix -= pw + 6;
            continue;
        } else {
            DrawIcon(dl, at(ix, y + 7), at(ix + 30, y + 37), skin_, it->column, it->row);
        }
        ix -= 36;
    }
    y += 44;
    dl->AddLine(at(x, y), at(x + width, y), color::kHairline);

    if (last) {
        y += 12;
        PaintText(dl, at(x, y), kCaps(20), color::kMuted, "Last played");
        y += 26;
        const float tw = PaintText(dl, at(x, y), kPlain(22), color::kText, last->title, Px(width * 0.7f));
        PaintText(dl, ImVec2(at(x, 0).x + tw + Px(10), at(0, y + 1).y), kPlain(20), IM_COL32(191, 195, 207, 255),
                  last->artist, Px(width) - tw - Px(10));
    }
}

}
