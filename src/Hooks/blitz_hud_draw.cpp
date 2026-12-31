#include "src/Hooks/blitz_hud_draw.h"
#include <algorithm>
#include <array>
#include <string>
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

}  // namespace band3::blitz
