#include "party_board.h"
#include <algorithm>
#include <cmath>
#include <string>
#include "src/Launcher/launcher_style.h"
#include "theme.h"

namespace band3::launcher::ui {

namespace {

using party_queue::ScreenInfo;
using party_queue::ScreenSong;
using party_queue::ScreenSpot;

// at 1280x720
constexpr float kMargin = 56;
constexpr float kCodeSide = 330;
constexpr float kColumnGap = 48;
constexpr float kCornerCode[] = {104, 132, 168};
// the game's row of player panels at the foot of its screen: where it starts,
// and each panel's column
constexpr float kPanelRow = 634;
constexpr float kPanelLeft = 58, kPanelWidth = 295, kPanelStep = 290;
// the menus' scene shows through a little
constexpr ImU32 kOverScene = IM_COL32(8, 13, 40, 222);

ImVec2 At(float x, float y) { return ImVec2(std::round(x), std::round(y)); }

// the code's side in whole pixels a module, at most `side`
float CodeSide(const song_pick_qr::Modules& code, float side) {
    return float(std::max(1, int(side / float(code.size))) * code.size);
}

void DrawCode(ImDrawList* dl, ImVec2 at, const song_pick_qr::Modules& code, float side) {
    const float module = side / float(code.size);
    dl->AddRectFilled(at, ImVec2(at.x + side, at.y + side), IM_COL32_WHITE);
    for (int y = 0; y < code.size; y++) {
        for (int x = 0; x < code.size;) {
            const int start = x;
            while (x < code.size && code.Dark(x, y)) x++;
            if (x > start) {
                dl->AddRectFilled(ImVec2(at.x + float(start) * module, at.y + float(y) * module),
                                  ImVec2(at.x + float(x) * module, at.y + float(y + 1) * module), IM_COL32_BLACK);
            } else {
                x++;
            }
        }
    }
}

// "GUITAR · HARD Ann   DRUMS Bo", on as many lines as it takes; returns their height
float Players(ImDrawList* dl, float x, float y, float width, const ScreenSong& song, float size, float bottom) {
    const TextStyle part = kCaps(size * 0.72f), name = kPlain(size);
    const float top = y;
    float at = x;
    for (const auto& p : song.players) {
        const std::string what = p.difficulty.empty() ? p.part : p.part + " \xC2\xB7 " + p.difficulty;
        const float part_w = TextWidth(part, what) + Px(size * 0.35f);
        const float name_w = std::min(TextWidth(name, p.name), width - part_w);
        if (at > x && at + part_w + name_w > x + width) {
            at = x;
            y += Px(size * 1.15f);
        }
        if (y + Px(size) > bottom) break;
        PaintText(dl, At(at, y + Px(size * 0.2f)), part, color::kMuted, what);
        PaintText(dl, At(at + part_w, y), name, color::kText, p.name, name_w + 1);
        at += part_w + name_w + Px(size);
    }
    return song.players.empty() ? 0 : y + Px(size * 1.15f) - top;
}

std::string Address(const std::string& url) {
    std::string out = url.starts_with("http://") ? url.substr(7) : url.starts_with("https://") ? url.substr(8) : url;
    if (out.ends_with('/')) out.pop_back();
    return out;
}

// "0:14"
std::string Clock(int seconds) {
    const std::string s = std::to_string(seconds % 60);
    return std::to_string(seconds / 60) + (s.size() < 2 ? ":0" : ":") + s;
}

std::string About(int seconds) {
    const int minutes = std::max(1, (seconds + 30) / 60);
    if (minutes < 60) return "about " + std::to_string(minutes) + " min";
    return "about " + std::to_string(minutes / 60) + " h" +
           (minutes % 60 ? " " + std::to_string(minutes % 60) + " min" : "");
}

void Centred(ImDrawList* dl, float centre, float y, const TextStyle& style, ImU32 tint, const std::string& text,
             float width) {
    const float w = std::min(TextWidth(style, text), width);
    PaintText(dl, At(centre - w / 2, y), style, tint, text, width);
}

void DrawBoard(ImDrawList* dl, ImVec2 window, const song_pick_qr::Rect& frame, const ScreenInfo& info,
               const song_pick_qr::Modules* code) {
    // all the window's width, so nothing of the menu under it shows at its sides
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(window.x, frame.y + Px(kPanelRow)),
                      info.over_scene ? kOverScene : color::kFlatPage);
    const float bottom = frame.y + Px(kPanelRow - 12);
    const float left = frame.x + Px(kMargin);
    float right = frame.x + frame.w - Px(kMargin);

    if (code) {
        const float side = CodeSide(*code, Px(kCodeSide));
        const float x = right - side, centre = x + side / 2;
        float y = frame.y + Px(info.wifi.empty() ? 128 : 84);
        Centred(dl, centre, y, kCaps(32), color::kText, "Scan to pick a song", side + Px(40));
        y += Px(46);
        if (!info.wifi.empty()) {
            Centred(dl, centre, y, kPlain(21), color::kSoft, "Join Wi-Fi " + info.wifi, side + Px(40));
            y += Px(27);
            Centred(dl, centre, y, kPlain(21), color::kSoft, "Password " + info.password, side + Px(40));
            y += Px(36);
        }
        DrawCode(dl, At(x, y), *code, side);
        Centred(dl, centre, y + side + Px(12), kPlain(22), color::kSoft, Address(info.url), side + Px(40));
        if (info.can_join) {
            Centred(dl, centre, y + side + Px(50), kPlain(18), color::kMuted, "Press Start to join the band",
                    side + Px(40));
        }
        right = x - Px(kColumnGap);
    }

    const float width = right - left;
    float y = frame.y + Px(48);
    // nobody's playing while the board's up, so the first song's players are on
    const bool on = !info.next.empty() && !info.next[0].players.empty();
    PaintText(dl, At(left, y), kCaps(34), color::kYellow, on ? "You're up" : "Up next");
    if (info.starts_s) {
        const std::string when = !info.waiting_for.empty() ? "Waiting for " + info.waiting_for
                                 : *info.starts_s > 0      ? "Starts in " + Clock(*info.starts_s)
                                                           : "Starting now";
        PaintText(dl, At(right - TextWidth(kCaps(34), when), y), kCaps(34), color::kText, when);
    } else if (info.held) {
        const std::string when = "Waiting for the host";
        PaintText(dl, At(right - TextWidth(kCaps(34), when), y), kCaps(34), color::kText, when);
    }
    y += Px(54);
    if (info.next.empty()) {
        PaintText(dl, At(left, y), kCaps(44), color::kText, "The queue is empty", width);
        PaintText(dl, At(left, y + Px(56)), kPlain(26), color::kSoft, "Pick the first song from your phone", width);
        return;
    }
    int shown = 0;
    for (size_t i = 0; i < info.next.size(); i++) {
        const ScreenSong& song = info.next[i];
        const bool first = i == 0;
        const float title = first ? 46.0f : 29.0f, sub = first ? 25.0f : 20.0f, who = first ? 36.0f : 23.0f;
        const bool anyone = !song.players.empty();
        // whole or not at all, with a line left for how many more there are
        const float needs = Px(title * 1.12f + sub * 1.2f + (anyone ? who * 1.15f : 0.0f));
        const float heading = i == 1 && on ? Px(34) : 0;
        if (!first && y + heading + needs > bottom - Px(24)) break;
        if (heading > 0) {
            PaintText(dl, At(left, y), kCaps(20), color::kYellow, "After that");
            y += heading;
        }
        PaintText(dl, At(left, y), kCaps(title), color::kText, song.title, width);
        y += Px(title * 1.12f);
        std::string line = first ? "" : About(song.wait_s);
        if (!song.artist.empty()) line += (line.empty() ? "" : "   ") + song.artist;
        if (!song.free.empty()) line += (line.empty() ? "Free: " : "   Free: ") + song.free;
        PaintText(dl, At(left, y), kPlain(sub), color::kMuted, line, width);
        y += Px(sub * 1.2f);
        y += Players(dl, left, y, width, song, who, bottom - Px(24));
        y += Px(first ? 30 : 16);
        shown++;
    }
    const int more = int(info.next.size()) - shown + info.more;
    if (more > 0) PaintText(dl, At(left, bottom - Px(22)), kPlain(20), color::kMuted, "and " + std::to_string(more) + " more");
}

// The board everywhere but over the players' open panels, which are under it
void DrawBoardAround(ImDrawList* dl, ImVec2 window, const song_pick_qr::Rect& frame, const ScreenInfo& info,
                     const song_pick_qr::Modules* code) {
    const auto part = [&](float left, float right, float bottom) {
        if (right <= left) return;
        dl->PushClipRect(ImVec2(left, 0), ImVec2(right, bottom));
        DrawBoard(dl, window, frame, info, code);
        dl->PopClipRect();
    };
    float from = 0;
    for (size_t i = 0; i < info.panel_tops.size(); i++) {
        if (!info.panel_tops[i]) continue;
        const float left = std::round(frame.x + Px(kPanelLeft + kPanelStep * float(i)));
        const float right = std::round(left + Px(kPanelWidth));
        part(from, left, window.y);
        part(std::max(from, left), right, std::round(frame.y + Px(float(info.panel_tops[i]))));
        from = right;
    }
    part(from, window.x, window.y);
}

void DrawCorner(ImDrawList* dl, const song_pick_qr::Rect& frame, const ScreenInfo& info,
                const song_pick_qr::Modules* code) {
    if (!code && info.next.empty()) return;
    const float side = code ? CodeSide(*code, Px(kCornerCode[std::clamp(info.size, 0, 2)])) : Px(132);
    const float pad = Px(5), text = Px(15);
    const bool next = !info.next.empty();
    const bool ready = info.soon && next && !info.next[0].players.empty();
    const float width = side + pad * 2;
    // every one of the next players, however many
    const float height = ready ? pad + Px(44) + Px(30) * static_cast<float>(info.next[0].players.size()) + pad
                               : pad + (code ? text + Px(4) + side + Px(4) : 0) + (next ? text * 2 + Px(4) : 0) + pad;

    const float edge = Px(28);
    float x = frame.x + frame.w - edge - width, y = frame.y + Px(316);
    switch (info.spot) {
        case ScreenSpot::kTopLeft: x = frame.x + edge; y = frame.y + edge; break;
        case ScreenSpot::kTopRight: y = frame.y + edge; break;
        case ScreenSpot::kBottomLeft: x = frame.x + edge; y = frame.y + frame.h - edge - height; break;
        case ScreenSpot::kBottomRight: y = frame.y + frame.h - edge - height; break;
        case ScreenSpot::kScore:
        case ScreenSpot::kOff: break;
    }
    const ImVec2 at = At(x, y);
    dl->AddRectFilled(at, ImVec2(at.x + width, at.y + height), color::kPanelFill, Px(5));
    float line = at.y + pad;
    // the next players first, as the song ends
    if (ready) {
        PaintText(dl, At(at.x + pad, line), kCaps(17), color::kYellow, "Get ready", side);
        line += Px(21);
        PaintText(dl, At(at.x + pad, line), kPlain(16), color::kText, info.next[0].title, side);
        line += Px(23);
        for (const auto& p : info.next[0].players) {
            PaintText(dl, At(at.x + pad, line), kPlain(16), color::kText, p.name, side);
            const std::string what = p.difficulty.empty() ? p.part : p.part + " \xC2\xB7 " + p.difficulty;
            PaintText(dl, At(at.x + pad, line + Px(15)), kCaps(11), color::kMuted, what, side);
            line += Px(30);
        }
        return;
    }
    if (code) {
        Centred(dl, at.x + width / 2, line, kCaps(14), color::kText, "Pick a song", side);
        line += text + Px(4);
        DrawCode(dl, At(at.x + pad, line), *code, side);
        line += side + Px(4);
    }
    if (next) {
        PaintText(dl, At(at.x + pad, line), kCaps(13), color::kYellow, "Up next");
        PaintText(dl, At(at.x + pad, line + text), kPlain(16), color::kText, info.next[0].title, side);
    }
}

}  // namespace

void DrawPartyScreen(ImDrawList* dl, ImVec2 window, const song_pick_qr::Rect& frame, const ScreenInfo& info,
                     const song_pick_qr::Modules* code) {
    switch (info.kind) {
        case party_queue::ScreenKind::kBoard: DrawBoardAround(dl, window, frame, info, code); break;
        case party_queue::ScreenKind::kCorner: DrawCorner(dl, frame, info, code); break;
        case party_queue::ScreenKind::kNone: break;
    }
}

}  // namespace band3::launcher::ui
