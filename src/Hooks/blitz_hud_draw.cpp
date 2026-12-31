#include "src/Hooks/blitz_hud_draw.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include "src/Launcher/ui/hub_model.h"
#include "src/Launcher/ui/theme.h"

namespace band3::blitz {

namespace {

namespace ui = band3::launcher::ui;

// the parts' colours, the frets' as the launcher draws them
constexpr std::array<ImU32, kParts> kColours{ui::color::kFretYellow, ui::color::kFretRed,
                                             ui::color::kFretGreen, ui::color::kFretBlue};
constexpr ImU32 kPanel = IM_COL32(4, 8, 22, 190);
constexpr ImU32 kRow = IM_COL32(255, 255, 255, 14);
constexpr ImU32 kRowPlayed = IM_COL32(255, 255, 255, 48);
constexpr ImU32 kBarBack = IM_COL32(255, 255, 255, 34);

constexpr float kPad = 12;
constexpr float kHeader = 62;
constexpr float kRowHeight = 34;
constexpr float kRowGap = 4;
constexpr float kBar = 5;

// the roads' colors, and each part's cell of RB3's icons
constexpr std::array<ImU32, kParts> kRoads{ui::color::kFretGreen, ui::color::kFretRed,
                                           ui::color::kFretYellow, ui::color::kFretOrange};
constexpr std::array<ui::IconCell, kParts> kIcons{{{2, 0}, {0, 0}, {1, 0}, {3, 0}}};

ImU32 Faded(ImU32 colour, float alpha) {
    const auto a = static_cast<ImU32>(static_cast<float>(colour >> IM_COL32_A_SHIFT & 0xFF) * alpha);
    return (colour & ~IM_COL32_A_MASK) | a << IM_COL32_A_SHIFT;
}

std::string Times(int multiplier) { return std::to_string(multiplier) + "x"; }

}  // namespace

void DrawHud(ImDrawList* dl, ImVec2 at, float scale, const Snapshot& s, const HudGlow& glow) {
    const auto pos = [&](float x, float y) { return ImVec2(at.x + x * scale, at.y + y * scale); };
    const auto box = [&](float x0, float y0, float x1, float y1, ImU32 colour, float radius) {
        dl->AddRectFilled(pos(x0, y0), pos(x1, y1), colour, radius * scale);
    };
    const auto text = [&](float x, float y, const ui::TextStyle& style, ImU32 colour,
                          const std::string& line) {
        return ui::PaintText(dl, pos(x, y), style, colour, line) / scale;
    };
    const auto text_right = [&](float x, float y, const ui::TextStyle& style, ImU32 colour,
                                const std::string& line) {
        text(x - ui::TextWidth(style, line) / scale, y, style, colour, line);
    };
    const float right = kHudWidth - kPad;

    box(0, 0, kHudWidth, kHudHeight, kPanel, 8);
    if (glow.checkpoint > 0) {
        dl->AddRect(pos(0, 0), pos(kHudWidth, kHudHeight), Faded(ui::color::kYellow, glow.checkpoint),
                    8 * scale, 0, 3 * scale);
    }

    // how high the multipliers can go, and at the checkpoint coming
    const bool last = s.stretch >= s.stretches;
    text(kPad, 8, ui::kCaps(ui::text::kChip), ui::color::kMuted, "Up to");
    text(kPad + 62, 4, ui::kCaps(ui::text::kRow), glow.checkpoint > 0 ? ui::color::kYellow : ui::color::kText,
         Times(s.cap));
    if (!last) {
        text_right(right, 8, ui::kCaps(ui::text::kChip),
                   s.next_cap > s.cap ? ui::color::kGood : ui::color::kMuted, "Next " + Times(s.next_cap));
    }
    text(kPad, 32, ui::kPlain(ui::text::kKey), ui::color::kMuted,
         last ? "Last stretch" : "Checkpoint " + std::to_string(s.stretch) + " of " +
                                     std::to_string(s.stretches - 1));
    box(kPad, kHeader - 10, right, kHeader - 6, kBarBack, 2);
    if (s.done > 0) {
        box(kPad, kHeader - 10, kPad + (right - kPad) * s.done, kHeader - 6, ui::color::kSoft, 2);
    }

    // the lowest of the parts that count holds the rest back
    int lowest = 0;
    for (const Snapshot::PartNow& part : s.parts) {
        if (part.has && !part.resting && (!lowest || part.level < lowest)) lowest = part.level;
    }
    float y = kHeader;
    for (int p = 0; p < kParts; p++) {
        const Snapshot::PartNow& part = s.parts[p];
        const bool played = p == s.current;
        const float shown = !part.has ? 0.25f : played ? 1.0f : part.resting ? 0.5f : 0.85f;
        box(kPad, y, right, y + kRowHeight, played ? kRowPlayed : kRow, 4);
        if (played) box(kPad, y, kPad + 4, y + kRowHeight, kColours[p], 2);
        text(kPad + 12, y + 3, ui::kCaps(ui::text::kBody), Faded(ui::color::kText, shown), PartName(p));
        if (part.has) {
            // orange for the ones to raise before the checkpoint
            const bool behind = !last && !part.resting && !part.at_cap && part.level == lowest;
            const ImU32 colour = part.at_cap ? ui::color::kYellow
                                 : behind    ? ui::color::kChanged
                                             : ui::color::kText;
            text_right(right - 8, y + 1, ui::kCaps(ui::text::kRow), Faded(colour, shown),
                       Times(part.level));
            const float left = kPad + 12, end = right - 8, top = y + kRowHeight - kBar - 3;
            box(left, top, end, top + kBar, kBarBack, 2);
            if (part.fill > 0) {
                box(left, top, left + (end - left) * std::min(part.fill, 1.0f), top + kBar,
                    Faded(kColours[p], shown), 2);
            }
        }
        y += kRowHeight + kRowGap;
    }

    // the streak: how far to paying, then what it paid last
    if (s.on_fire) {
        const std::string line = glow.bonus > 0 ? "Blitz! +" + std::to_string(s.bonus)
                                                : "Blitz! " + std::to_string(s.streak);
        text(kPad, y - 1, ui::kCaps(ui::text::kChip),
             glow.bonus > 0 ? ui::color::kYellow : ui::color::kWarn, line);
    } else {
        text(kPad, y - 1, ui::kPlain(ui::text::kKey), ui::color::kMuted,
             "Streak " + std::to_string(s.streak) + " / " + std::to_string(kBonusStreak));
    }
}

void DrawRoadIcons(ImDrawList* dl, ImVec2 picture, float scale, const Snapshot& s, const ui::Skin& skin) {
    // in the road's lengths; longer than wide, as it's seen from low down
    constexpr float kMiddle = -4, kWide = 2.9f, kLong = 6.5f, kIcon = 0.68f;
    if (!s.plane.on) return;
    const std::array<float, 9>& m = s.plane.to_picture;
    const auto at = [&](float x, float y) {
        const float w = m[6] * x + m[7] * y + m[8];
        return ImVec2(picture.x + (m[0] * x + m[1] * y + m[2]) / w * scale,
                      picture.y + (m[3] * x + m[4] * y + m[5]) / w * scale);
    };
    for (int p = 0; p < kParts; p++) {
        if (!s.parts[p].has || p == s.current) continue;
        const float shown = s.parts[p].resting ? 0.5f : 1.0f;
        const float wide = kWide * s.plane.across, middle = s.plane.middle[p];
        const auto circle = [&](float times) {
            constexpr int kPoints = 40;
            for (int i = 0; i < kPoints; i++) {
                const float angle = static_cast<float>(i) * 2 * 3.14159265f / kPoints;
                dl->PathLineTo(at(middle + wide * times * std::cos(angle), kMiddle + kLong * times * std::sin(angle)));
            }
        };
        circle(1);
        dl->PathFillConvex(Faded(IM_COL32(4, 8, 22, 235), shown));
        circle(0.94f);
        dl->PathStroke(Faded(kRoads[p], shown), ImDrawFlags_Closed, 4 * scale);
        if (!skin.Has(ui::SkinPart::kIcons)) continue;
        // in strips, so that the far side is the smaller one all the way
        constexpr int kStrips = 8;
        const ui::IconCell cell = kIcons[p];
        const float x = wide * kIcon, u0 = cell.column / 4.0f, u1 = (cell.column + 1) / 4.0f;
        const auto y = [&](int i) { return kMiddle + kLong * kIcon * (1 - 2.0f * static_cast<float>(i) / kStrips); };
        const auto v = [&](int i) { return (cell.row + static_cast<float>(i) / kStrips) / 4.0f; };
        for (int i = 0; i < kStrips; i++) {
            dl->AddImageQuad(skin.Texture(ui::SkinPart::kIcons), at(middle - x, y(i)), at(middle + x, y(i)),
                             at(middle + x, y(i + 1)), at(middle - x, y(i + 1)), ImVec2(u0, v(i)), ImVec2(u1, v(i)),
                             ImVec2(u1, v(i + 1)), ImVec2(u0, v(i + 1)), Faded(IM_COL32_WHITE, shown));
        }
    }
}

void DrawLadder(ImDrawList* dl, ImVec2 at, float scale, const Snapshot& s, const Ladder& ladder,
                const std::array<float, kParts>& rows, const HudGlow& glow, const ui::Skin& skin) {
    constexpr float kTop = 44, kRung = 36, kColumn = 36, kRadius = 14, kPi = 3.14159265f;
    const auto pos = [&](float x, float y) { return ImVec2(at.x + x * scale, at.y + y * scale); };
    const auto box = [&](float x0, float y0, float x1, float y1, ImU32 color) {
        dl->AddRectFilled(pos(x0, y0), pos(x1, y1), color);
    };
    const auto text = [&](float x, float y, const ui::TextStyle& style, ImU32 color, const std::string& line) {
        ui::PaintText(dl, pos(x, y), style, color, line);
    };
    const auto text_right = [&](float x, float y, const ui::TextStyle& style, ImU32 color,
                                const std::string& line) {
        text(x - ui::TextWidth(style, line) / scale, y, style, color, line);
    };
    const float right = kLadderWidth - kPad;

    // darker at the left, as the venue shows through at the road's side
    constexpr ImU32 kDark = IM_COL32(4, 8, 22, 205), kClear = IM_COL32(4, 8, 22, 120);
    dl->AddRectFilledMultiColor(pos(0, 0), pos(kLadderWidth, kLadderHeight), kDark, kClear, kClear, kDark);

    const bool last = s.stretch >= s.stretches;
    text(kPad, 8, ui::kPlain(ui::text::kKey), ui::color::kSoft,
         last ? "Last stretch"
              : "Checkpoint " + std::to_string(s.stretch) + " of " + std::to_string(s.stretches - 1));
    box(kPad, 32, right, 36, kBarBack);
    if (s.done > 0) box(kPad, 32, kPad + (right - kPad) * s.done, 36, ui::color::kSoft);

    // the multipliers: open up to the cap, then the ones the checkpoint would
    // open now; orange where a part holds the next cap back
    for (int row = 0; row < kLadderRows; row++) {
        const int level = ladder.top - row;
        const float y = kTop + static_cast<float>(row) * kRung;
        bool behind = false;
        for (const Snapshot::PartNow& part : s.parts) {
            behind |= !last && part.has && !part.resting && !part.at_cap && part.level == s.lowest &&
                      part.level == level;
        }
        const bool open = level <= s.cap;
        if (open && row % 2) box(0, y, kLadderWidth, y + kRung, kRow);
        const ImU32 color = behind                             ? ui::color::kChanged
                            : level == s.cap                   ? ui::color::kYellow
                            : open                             ? ui::color::kText
                            : !last && level <= s.next_cap     ? ui::color::kGood
                                                               : Faded(ui::color::kMuted, 0.45f);
        text_right(right, y + 5, ui::kCaps(ui::text::kRow), color, Times(level));
        // the cap, a line no part passes before the checkpoint
        if (level == s.cap) {
            const float thick = 2 + 3 * glow.checkpoint;
            box(0, y - thick / 2, kLadderWidth, y + thick / 2,
                Faded(ui::color::kYellow, 0.6f + 0.4f * glow.checkpoint));
        }
    }

    for (int p = 0; p < kParts; p++) {
        const Snapshot::PartNow& part = s.parts[p];
        if (!part.has) continue;
        const bool played = p == s.current;
        const float shown = part.resting && !played ? 0.45f : 1.0f;
        const ImVec2 middle =
            pos(kPad + kRadius + static_cast<float>(p) * kColumn, kTop + (rows[p] + 0.5f) * kRung);
        const float radius = kRadius * scale;
        const ImU32 color = Faded(kRoads[p], shown);
        if (played) dl->AddCircleFilled(middle, radius + 3 * scale, IM_COL32(255, 255, 255, 235));
        dl->AddCircleFilled(middle, radius, IM_COL32(4, 8, 22, 255));
        dl->AddCircleFilled(middle, radius, Faded(kRoads[p], played ? 0.45f : 0.18f * shown));
        // how far it is to the next multiplier, around it
        dl->AddCircle(middle, radius - scale, Faded(kRoads[p], 0.35f * shown), 0, 2.5f * scale);
        const float fill = part.at_cap ? 1.0f : std::clamp(part.fill, 0.0f, 1.0f);
        if (fill > 0) {
            dl->PathArcTo(middle, radius - scale, -kPi / 2, (2 * fill - 0.5f) * kPi);
            dl->PathStroke(color, 0, 2.5f * scale);
        }
        if (skin.Has(ui::SkinPart::kIcons)) {
            const ImVec2 half(10 * scale, 10 * scale);
            const ui::IconCell cell = kIcons[p];
            dl->AddImage(skin.Texture(ui::SkinPart::kIcons), ImVec2(middle.x - half.x, middle.y - half.y),
                         ImVec2(middle.x + half.x, middle.y + half.y),
                         ImVec2(cell.column / 4.0f, cell.row / 4.0f),
                         ImVec2((cell.column + 1) / 4.0f, (cell.row + 1) / 4.0f),
                         Faded(IM_COL32_WHITE, shown));
        } else {
            const ui::TextStyle style = ui::kCaps(ui::text::kKey);
            const std::string initial(1, PartName(p)[0]);
            ui::PaintText(dl, ImVec2(middle.x - ui::TextWidth(style, initial) / 2, middle.y - 10 * scale), style,
                          Faded(ui::color::kText, shown), initial);
        }
        // too low for the ladder: its own number
        if (part.level < ladder.bottom) {
            text(kPad + static_cast<float>(p) * kColumn, kTop + (kLadderRows - 1) * kRung - 8,
                 ui::kCaps(ui::text::kKey), ui::color::kChanged, Times(part.level));
        }
    }

    // the streak: how far to paying, then what it paid last
    const float y = kTop + kLadderRows * kRung + 3;
    if (s.on_fire) {
        text(kPad, y, ui::kCaps(ui::text::kChip), glow.bonus > 0 ? ui::color::kYellow : ui::color::kWarn,
             glow.bonus > 0 ? "Blitz! +" + std::to_string(s.bonus) : "Blitz! " + std::to_string(s.streak));
    } else {
        text(kPad, y, ui::kPlain(ui::text::kKey), ui::color::kMuted,
             "Streak " + std::to_string(s.streak) + " / " + std::to_string(kBonusStreak));
    }
}

}  // namespace band3::blitz
