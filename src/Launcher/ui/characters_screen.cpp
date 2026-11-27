#include "characters_screen.h"
#include <algorithm>
#include <cctype>
#include <format>
#include "keyboard_panel.h"
#include "skin_images.h"
#include "src/Launcher/launcher_style.h"
#include "src/config.h"
#include "src/game_writes.h"
#include "widgets.h"

namespace band3::launcher::ui {

namespace fs = std::filesystem;

namespace {

constexpr float kLeft = 40, kRight = 890, kTop = 140, kBottom = 652;
constexpr float kBandHeight = 34, kRowHeight = 40, kRowPitch = 41, kGap = 6;
constexpr float kBodyLeft = 932, kBodyWidth = 298;
// the portrait's room in the panel, in layout pixels
constexpr float kPortraitHeight = 300;

constexpr const char* kFilterNames[] = {"Every character", "Shown", "Hidden", "Favorites"};

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool Matches(const content::ListedCharacter& character, const std::string& search) {
    return search.empty() || Lower(character.title).find(search) != std::string::npos ||
           Lower(character.name).find(search) != std::string::npos;
}

const char* SourceName(std::string_view source) {
    return source == content::kSourceCustom  ? "Custom characters"
           : source == content::kSourceStock ? "Rock Band 3"
                                             : "Rock Band 3 Deluxe";
}

bool Contains(const std::vector<std::string>& names, const std::string& name) {
    return std::ranges::find(names, name) != names.end();
}

const char* Characters(size_t count) { return count == 1 ? "character" : "characters"; }

}

CharactersScreen::CharactersScreen(Skin& skin, CharactersHost host) : skin_(skin), host_(std::move(host)) {}

CharactersScreen::~CharactersScreen() {
    {
        std::lock_guard lock(portrait_mutex_);
        portrait_stop_ = true;
    }
    portrait_wake_.notify_all();
    if (portrait_thread_.joinable()) portrait_thread_.join();
}

void CharactersScreen::Show() {
    input_.Show();
    box_.reset();
    typing_ = false;
    selected_ = 0;
    scroll_ = 0;
    characters_ = content::LastCharacters();
    // by name: the sections keep this order
    std::ranges::sort(characters_, [](const content::ListedCharacter& a, const content::ListedCharacter& b) {
        return Lower(a.title) < Lower(b.title);
    });
    rules_ = content::LoadSectionRules();
}

void CharactersScreen::ShowBox(Box box) {
    box_ = std::move(box);
    box_frame_ = ImGui::GetFrameCount();
}

bool CharactersScreen::IsHidden(const std::string& name) const {
    return Contains(content::SplitHiddenCharacters(host_.hidden ? host_.hidden() : ""), name);
}

bool CharactersScreen::IsFavorite(const std::string& name) const {
    return Contains(content::SplitFavoriteCharacters(host_.favorites ? host_.favorites() : ""), name);
}

std::vector<int> CharactersScreen::Listed() const {
    const std::vector<std::string> hidden = content::SplitHiddenCharacters(host_.hidden ? host_.hidden() : "");
    const std::vector<std::string> favorites =
        content::SplitFavoriteCharacters(host_.favorites ? host_.favorites() : "");
    const std::string search = Lower(search_);
    std::vector<int> out;
    for (int i = 0; i < int(characters_.size()); i++) {
        const content::ListedCharacter& c = characters_[size_t(i)];
        if (!Matches(c, search)) continue;
        const bool is_hidden = Contains(hidden, c.name);
        if (filter_ == Filter::kShown && is_hidden) continue;
        if (filter_ == Filter::kHidden && !is_hidden) continue;
        if (filter_ == Filter::kFavorites && !Contains(favorites, c.name)) continue;
        out.push_back(i);
    }
    return out;
}

std::string CharactersScreen::SectionOf(int index) const {
    std::vector<content::SectionedCharacter> all;
    for (const content::ListedCharacter& c : characters_) all.push_back({c.name, c.title});
    for (const content::Section& s : content::Sections(all, rules_)) {
        if (std::ranges::find(s.members, size_t(index)) != s.members.end()) return s.title;
    }
    return {};
}

std::vector<CharactersScreen::Item> CharactersScreen::Items() const {
    std::vector<Item> out;
    out.push_back({Item::kSearch, "Search"});
    out.push_back({Item::kFilter, "Show"});
    const std::vector<int> listed = Listed();
    out.push_back({Item::kHideListed, "Hide every character listed"});
    out.push_back({Item::kShowListed, "Show every character listed"});
    // a band for each section of the overshell's list
    std::vector<content::SectionedCharacter> sectioned;
    for (const int i : listed) sectioned.push_back({characters_[size_t(i)].name, characters_[size_t(i)].title});
    for (const content::Section& s : content::Sections(sectioned, rules_)) {
        Item band{Item::kBand, s.title};
        band.right = std::to_string(s.members.size());
        for (const size_t m : s.members) band.members.push_back(listed[m]);
        const std::vector<int> members = band.members;
        out.push_back(std::move(band));
        for (const int i : members) out.push_back({Item::kCharacter, characters_[size_t(i)].title, i});
    }
    if (characters_.empty()) {
        out.push_back({Item::kEmpty, "None yet: start the game once, and band3 lists them"});
    } else if (listed.empty()) {
        out.push_back({Item::kEmpty, "No character matches"});
    }
    return out;
}

void CharactersScreen::SetListed(bool hide) { SetHidden(Listed(), hide); }

void CharactersScreen::SetHidden(const std::vector<int>& which, bool hide) {
    std::vector<std::string> hidden = content::SplitHiddenCharacters(host_.hidden ? host_.hidden() : "");
    for (const int i : which) {
        const std::string& name = characters_[size_t(i)].name;
        const auto found = std::ranges::find(hidden, name);
        // the game's own can't be hidden (JoinHiddenCharacters' list drops them too)
        if (hide && found == hidden.end() && !content::IsStockCharacter(name)) hidden.push_back(name);
        if (!hide && found != hidden.end()) hidden.erase(found);
    }
    if (host_.set_hidden) host_.set_hidden(content::JoinHiddenCharacters(std::move(hidden)));
}

void CharactersScreen::SetFavorite(const std::vector<int>& which, bool favorite) {
    std::vector<std::string> favorites = content::SplitFavoriteCharacters(host_.favorites ? host_.favorites() : "");
    for (const int i : which) {
        const std::string& name = characters_[size_t(i)].name;
        const auto found = std::ranges::find(favorites, name);
        if (favorite && found == favorites.end()) favorites.push_back(name);
        if (!favorite && found != favorites.end()) favorites.erase(found);
    }
    if (host_.set_favorites) host_.set_favorites(content::JoinFavoriteCharacters(std::move(favorites)));
}

void CharactersScreen::Activate(const Item& item) {
    switch (item.kind) {
    case Item::kSearch:
        keyboard_.Open(search_, 40);
        typing_ = true;
        break;
    case Item::kFilter: Step(item, 1); break;
    case Item::kHideListed:
    case Item::kShowListed: {
        const bool hide = item.kind == Item::kHideListed;
        const size_t count = Listed().size();
        if (count == 0) break;
        ShowBox(Box{.title = std::format("{} {} {}?", hide ? "Hide" : "Show", count, Characters(count)),
                    .lines = {hide ? "They stop appearing in the game, and saved slots with one get a stand-in."
                                   : "They appear in the game again."},
                    .options = {hide ? "Hide them" : "Show them", "Cancel"},
                    .selected = 1,
                    .cancel = 1,
                    .chosen = [this, hide](int choice) {
                        if (choice == 0) SetListed(hide);
                    }});
        break;
    }
    case Item::kCharacter:
        if (host_.set_hidden && characters_[size_t(item.index)].source != content::kSourceStock) {
            host_.set_hidden(content::ToggleHiddenCharacter(host_.hidden ? host_.hidden() : "",
                                                            characters_[size_t(item.index)].name));
        }
        break;
    case Item::kBand: {
        const std::vector<int> members = item.members;
        const size_t count = members.size();
        if (count == 0) break;
        ShowBox(Box{.title = std::format("{}: {} {}", item.label, count, Characters(count)),
                    .lines = {"Hidden characters stop appearing in the game. Favorites are listed at the top of "
                              "the overshell's character list too."},
                    .options = {"Hide them", "Show them", "Make them favorites", "Take them out of favorites",
                                "Cancel"},
                    .selected = 4,
                    .cancel = 4,
                    .chosen = [this, members](int choice) {
                        if (choice == 0 || choice == 1) SetHidden(members, choice == 0);
                        if (choice == 2 || choice == 3) SetFavorite(members, choice == 2);
                    }});
        break;
    }
    case Item::kEmpty: break;
    }
}

void CharactersScreen::Step(const Item& item, int delta) {
    if (item.kind != Item::kFilter) return;
    const int count = int(std::size(kFilterNames));
    filter_ = Filter(((int(filter_) + delta) % count + count) % count);
}

void CharactersScreen::Handle(Action action) {
    if (box_) {
        if (const auto picked = StepBox(*box_, action)) {
            const auto chosen = std::move(box_->chosen);
            box_.reset();
            if (chosen) chosen(*picked);
        }
        return;
    }
    if (typing_) {
        const OnScreenKeyboard::Result r = keyboard_.Handle(action);
        if (r == OnScreenKeyboard::Result::kCancelled) typing_ = false;
        if (r == OnScreenKeyboard::Result::kDone) {
            typing_ = false;
            search_ = keyboard_.Text();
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
        if (item && item->kind == Item::kCharacter && host_.set_favorites) {
            host_.set_favorites(content::ToggleFavoriteCharacter(host_.favorites ? host_.favorites() : "",
                                                                 characters_[size_t(item->index)].name));
        }
        break;
    case Action::kBack:
        if (host_.back) host_.back();
        break;
    case Action::kPlay:
        if (host_.play) host_.play();
        break;
    default: break;
    }
}

void CharactersScreen::PortraitThread() {
    const GameFiles game(portrait_root_);
    // the custom folder's, in the user data's game folder, then managed import
    // layers (rb2 -> rb1 -> gh3 -> gh2) and legacy assets\imports, then game data
    const fs::path user_data = UserDataRoot();
    const GameFiles writes(GameWritesFolder(user_data));
    std::vector<GameFiles> import_layers;
    for (const auto& layer : GameImportLayers(user_data)) {
        import_layers.emplace_back(layer);
    }
    for (;;) {
        PortraitJob job;
        {
            std::unique_lock lock(portrait_mutex_);
            portrait_wake_.wait(lock, [this] { return portrait_stop_ || portrait_wanted_.has_value(); });
            if (portrait_stop_) return;
            job = std::move(*portrait_wanted_);
            portrait_wanted_.reset();
        }
        const std::string path = job.custom ? "char/main/custom/characters/gen/" + job.name + ".bmp_xbox"
                                            : "char/prefab/images/gen/" + job.name + "_keep.bmp_xbox";
        std::optional<std::string> file = writes.Read(path);
        for (const auto& layer : import_layers) {
            if (file) break;
            file = layer.Read(path);
        }
        if (!file) file = game.Read(path);
        std::optional<http::Image> image = file ? http::DecodeXboxBitmap(*file) : std::nullopt;
        std::lock_guard lock(portrait_mutex_);
        portraits_read_.emplace_back(std::move(job.name), std::move(image));
    }
}

void CharactersScreen::PollPortraits() {
    std::vector<std::pair<std::string, std::optional<http::Image>>> read;
    {
        std::lock_guard lock(portrait_mutex_);
        read.swap(portraits_read_);
    }
    for (auto& [name, image] : read) {
        portraits_[name] = image && image->width > 0 ? skin_.MakeTexture(*image) : nullptr;
    }
}

const rex::ui::ImmediateTexture* CharactersScreen::Portrait(const content::ListedCharacter& character) {
    const auto found = portraits_.find(character.name);
    if (found != portraits_.end()) return found->second.get();
    {
        std::lock_guard lock(portrait_mutex_);
        portrait_wanted_ = PortraitJob{character.name, character.source == content::kSourceCustom};
    }
    if (!portrait_thread_.joinable()) {
        portrait_root_ = host_.game_data_root ? host_.game_data_root() : fs::path();
        portrait_thread_ = std::thread([this] { PortraitThread(); });
    }
    portrait_wake_.notify_all();
    return nullptr;
}

void CharactersScreen::Draw(ImGuiIO& io, std::span<const NavPad> pads, bool over_game) {
    over_game_ = over_game;
    PollPortraits();
    if (typing_) {
        bool edited = false;
        const OnScreenKeyboard::Result r = TypeIntoKeyboard(keyboard_, io, edited);
        if (r == OnScreenKeyboard::Result::kDone) {
            typing_ = false;
            search_ = keyboard_.Text();
        }
        if (r == OnScreenKeyboard::Result::kCancelled) typing_ = false;
        // the keys type: only the pads act
        for (const Action a : input_.Read(pads)) {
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
    const bool free = !box_ && !typing_;
    const std::vector<std::string> hidden = content::SplitHiddenCharacters(host_.hidden ? host_.hidden() : "");
    const std::vector<std::string> favorites =
        content::SplitFavoriteCharacters(host_.favorites ? host_.favorites() : "");

    const Page page = PageFor(io);
    ImDrawList* dl = BeginScreen("band3##characters", io, skin_, over_game);
    DrawTitle(dl, page.At(70, 14), "Characters");
    ui::DrawStrip(dl, page.At(0, 96), page.At(890, 132), skin_);
    PaintText(dl, page.At(40, 100), kCaps(text::kStrip), color::kStripText,
              std::format("{} {} - {} hidden - {} {}", characters_.size(), Characters(characters_.size()),
                          hidden.size(), favorites.size(), favorites.size() == 1 ? "favorite" : "favorites"));

    // the list: what's in sight of it
    std::vector<float> ys;
    float y = 0;
    for (const Item& item : items) {
        if (item.kind == Item::kBand) {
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
        if (at > 0 && items[at - 1].kind == Item::kBand) top = ys[at - 1];
        if (top < scroll_) scroll_ = top;
        if (ys[at] + kRowHeight > scroll_ + area) scroll_ = ys[at] + kRowHeight - area;
        reveal_ = false;
    }
    const ImVec2 amin = page.At(kLeft, kTop), amax = page.At(kRight, kBottom);
    if (free && ImGui::IsMouseHoveringRect(amin, amax) && io.MouseWheel != 0) {
        scroll_ -= io.MouseWheel * kRowPitch * 3;
    }
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, y - area));
    Rect bar;
    if (current && free) {
        const float sy = ys[size_t(pickable[size_t(selected_)])];
        const float h = current->kind == Item::kBand ? kBandHeight : kRowHeight;
        bar = glide_.Follow(ToRect(page.At(kLeft, kTop + sy), page.At(kRight, kTop + sy + h)), ImGui::GetTime(),
                            page.At(0, -scroll_).y - page.At(0, 0).y);
    } else {
        glide_.Reset();
    }
    dl->PushClipRect(amin, amax, true);
    int pick = -1;
    const size_t listed = size_t(std::ranges::count(items, Item::kCharacter, &Item::kind));
    for (size_t i = 0; i < items.size(); i++) {
        const Item& item = items[i];
        if (Pickable(item.kind)) pick++;
        const float top = kTop + ys[i] - scroll_;
        if (top > kBottom || top + kBandHeight + 8 < kTop) continue;
        const bool selected = Pickable(item.kind) && pick == selected_ && free;
        if (item.kind == Item::kBand) {
            const ImVec2 min = page.At(kLeft, top), max = page.At(kRight, top + kBandHeight);
            DrawBand(dl, min, max, item.label, BandKind::kSection, skin_, selected, item.right);
            if (free && ImGui::IsMouseHoveringRect(min, max) && ImGui::IsMouseHoveringRect(amin, amax)) {
                if (input_.MouseMoved()) selected_ = pick;
                if (input_.Clicked()) {
                    selected_ = pick;
                    Activate(item);
                }
            }
            continue;
        }
        if (item.kind == Item::kEmpty) {
            PaintText(dl, page.At(kLeft + 20, top + 9), kPlain(text::kBody), color::kMuted, item.label);
            continue;
        }
        const ImVec2 min = page.At(kLeft, top), max = page.At(kRight, top + kRowHeight);
        RowLook look;
        look.label = item.label;
        look.selected = selected;
        look.bar = &bar;
        std::string value;
        switch (item.kind) {
        case Item::kSearch:
            value = typing_ ? keyboard_.Text() : search_.empty() ? "Type a name" : search_;
            look.value = value;
            break;
        case Item::kFilter:
            look.value = kFilterNames[int(filter_)];
            look.arrows = selected;
            break;
        case Item::kHideListed:
        case Item::kShowListed:
            value = std::format("{} {}", listed, Characters(listed));
            look.value = value;
            look.value_caps = true;
            look.action = true;
            look.dim = listed == 0;
            break;
        default: {
            const std::string& name = characters_[size_t(item.index)].name;
            const bool is_hidden = Contains(hidden, name);
            look.value = is_hidden ? "Hidden" : Contains(favorites, name) ? "Favorite" : "Shown";
            look.value_caps = true;
            look.on = !is_hidden;
            look.dim = is_hidden;
            break;
        }
        }
        DrawRow(dl, min, max, look, skin_);
        if (free && ImGui::IsMouseHoveringRect(min, max) && ImGui::IsMouseHoveringRect(amin, amax)) {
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
        const float h = std::max(area * area / y, 30.0f);
        const float t = kTop + (area - h) * (scroll_ / (y - area));
        dl->AddRectFilled(page.At(893, t), page.At(897, t + h), IM_COL32(255, 255, 255, 120), Px(2));
    }

    DrawPanel(dl, page, current);

    std::vector<HelpItem> help;
    const std::string back = host_.back_label ? host_.back_label() : std::string("Back");
    if (typing_) {
        help = {{HelpButton::kA, "Type"}, {HelpButton::kB, "Cancel"}, {HelpButton::kX, "Delete"},
                {HelpButton::kY, "Space"}};
    } else if (box_) {
        help = {{HelpButton::kA, "Select"}, {HelpButton::kB, "Back"}};
    } else if (current && current->kind == Item::kCharacter) {
        const content::ListedCharacter& c = characters_[size_t(current->index)];
        const bool favorite = Contains(favorites, c.name);
        if (c.source != content::kSourceStock) {
            help.push_back({HelpButton::kA, Contains(hidden, c.name) ? "Show" : "Hide"});
        }
        help.push_back({HelpButton::kX, favorite ? "Unfavorite" : "Favorite"});
        help.push_back({HelpButton::kB, back});
    } else if (current && current->kind == Item::kBand) {
        help = {{HelpButton::kA, "Whole section"}, {HelpButton::kB, back}};
    } else {
        const char* a = current && current->kind == Item::kSearch   ? "Type"
                        : current && current->kind == Item::kFilter ? "Change"
                                                                    : "Select";
        help = {{HelpButton::kA, a}, {HelpButton::kB, back}};
    }
    const bool play = bool(host_.play) && !typing_ && !box_;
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

void CharactersScreen::DrawPanel(ImDrawList* dl, const Page& page, const Item* item) {
    // over the game, nothing of it shows through the panel's text
    if (over_game_) dl->AddRectFilled(page.At(906, 30), page.At(1256, 650), IM_COL32(3, 6, 20, 235));
    ui::DrawPanel(dl, page.At(906, 30), page.At(1256, 650), skin_);
    const float x = kBodyLeft, width = kBodyWidth;
    float y = 56;
    if (typing_) {
        const OnScreenKeyboard::Result r = DrawKeyboardPanel(
            dl, page, keyboard_,
            KeyboardPanel{.heading = "Search",
                          .hint = "Part of a character's name. A keyboard plugged in types too.",
                          .x = x,
                          .y = y,
                          .width = width},
            skin_, input_.Clicked());
        if (r == OnScreenKeyboard::Result::kDone) {
            typing_ = false;
            search_ = keyboard_.Text();
        }
        return;
    }
    const auto heading = [&](std::string_view text) {
        const auto lines = WrapText(kPlain(text::kPanelHeading), text, Px(width));
        for (size_t i = 0; i < lines.size() && i < 3; i++) {
            PaintText(dl, page.At(x, y), kPlain(text::kPanelHeading), color::kText, lines[i], Px(width));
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
    if (!item) return;
    switch (item->kind) {
    case Item::kSearch:
        heading("Search");
        rule();
        para("Lists only the characters with this in their name. Clear it to list them all.", color::kBody);
        break;
    case Item::kFilter:
        heading("Show");
        rule();
        para("Which characters the list shows. Left and right change it.", color::kBody);
        break;
    case Item::kHideListed:
        heading("Hide every character listed");
        rule();
        para("Hides everyone the search and Show leave in the list: search a name, then hide that group. The game's "
             "own 19 characters can't be hidden.",
             color::kBody);
        break;
    case Item::kShowListed:
        heading("Show every character listed");
        rule();
        para("Brings back everyone the search and Show leave in the list.", color::kBody);
        break;
    case Item::kCharacter: {
        const content::ListedCharacter& c = characters_[size_t(item->index)];
        heading(c.title);
        rule();
        if (const rex::ui::ImmediateTexture* texture = Portrait(c)) {
            // whole, in the room there is: the portraits are taller than wide
            const float h = kPortraitHeight, w = std::min(width, h);
            const float left = x + (width - w) * 0.5f;
            dl->AddImage(Skin::Ref(const_cast<rex::ui::ImmediateTexture*>(texture)), page.At(left, y),
                         page.At(left + w, y + h));
            y += h + 10;
        }
        const bool is_hidden = IsHidden(c.name);
        const bool stock = c.source == content::kSourceStock;
        kv("In the game", is_hidden ? "Hidden" : "Shown", is_hidden ? color::kWarn : color::kGood);
        kv("Favorite", IsFavorite(c.name) ? "Yes" : "No", color::kText);
        kv("Section", SectionOf(item->index), color::kText);
        kv("From", SourceName(c.source), color::kText);
        y += 10;
        para(is_hidden ? "Not in the character lists, and not picked at random. A slot saved with this character shows "
                         "a stand-in, and comes back when you show it again."
                 : stock ? "One of the game's own: it can't be hidden. X lists it under Favorites at the top of the "
                           "overshell's character list."
                         : "Hide it to keep it out of the game; nothing is deleted. X lists it under Favorites at the "
                           "top of the overshell's character list.",
             color::kMuted);
        break;
    }
    case Item::kBand:
        heading(item->label);
        rule();
        para("A section of the overshell's character list, where Left and Right jump between sections. A hides, "
             "shows or makes favorites of everyone listed in it.",
             color::kBody);
        break;
    case Item::kEmpty: break;
    }
}

}
