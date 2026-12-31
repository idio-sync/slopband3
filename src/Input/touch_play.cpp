#include "touch_play.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace band3::input::touch {

namespace {

// how far past the highway's edges an outer lane reaches, in lanes: a guitar's
// all but the width of a thumb, a drum kit's less, as the kick is beyond them
constexpr float kOuterReach = 1.5f;
constexpr float kOuterReachDrums = 0.4f;
// the targets drawn, above and below kStrikeY
constexpr float kTargetUp = 28.0f, kTargetDown = 26.0f;

// kWide: the lanes from here down the window, and the drums' kick below them
constexpr float kWideTop = 0.60f;
constexpr float kWideKickTop = 0.86f;

constexpr float kButtonW = 96.0f, kButtonH = 62.0f, kButtonGap = 10.0f, kButtonEdge = 12.0f;

// the velocity every hit and key has: a screen doesn't say how hard
constexpr uint8_t kVelocity = 100;

// The keytar's keys the five lanes are on, counted from its low C as
// instruments.h's are: the game (JoypadMidiController's MidiNoteToButton) takes
// C, D, E, F and G of either octave, and any other key as a miss. The lower
// octave, as that's the one the first player has where the game splits a
// keyboard between two.
constexpr std::array<int, 5> kLaneKeys{0, 2, 4, 5, 7};

// how long the overlay's light stays after a finger goes
constexpr Clock::duration kLight = std::chrono::milliseconds(90);

}

Point Frame::ToFrame(Point window) const {
    if (scale <= 0) return {};
    return {kFrameWidth / 2 + (window.x - centre.x) / scale, kFrameHeight / 2 + (window.y - centre.y) / scale};
}

Point Frame::ToWindow(Point frame) const {
    return {centre.x + (frame.x - kFrameWidth / 2) * scale, centre.y + (frame.y - kFrameHeight / 2) * scale};
}

Frame FrameIn(float window_w, float window_h) {
    return {{window_w / 2, window_h / 2}, std::min(window_w / kFrameWidth, window_h / kFrameHeight)};
}

float HalfWidth(float y) {
    return std::max(0.0f, kStrikeHalfWidth * (y - kVanishY) / (kStrikeY - kVanishY));
}

int LaneCount(InstrumentKind kind) { return kind == InstrumentKind::kDrums ? 4 : 5; }

int LaneAt(InstrumentKind kind, Layout layout, Point window, float window_w, float window_h) {
    if (window_w <= 0 || window_h <= 0) return -1;
    const int lanes = LaneCount(kind);
    const bool drums = kind == InstrumentKind::kDrums;
    if (layout == Layout::kWide) {
        if (window.y < window_h * kWideTop) return -1;
        if (drums && window.y >= window_h * kWideKickTop) return kKickLane;
        return std::clamp(static_cast<int>(window.x / window_w * lanes), 0, lanes - 1);
    }
    const Point p = FrameIn(window_w, window_h).ToFrame(window);
    if (p.y < kTouchTop) return -1;
    if (drums && p.y >= kKickTop) return kKickLane;
    const float half = HalfWidth(p.y);
    // lanes from the highway's left edge
    const float lane = (p.x - (kFrameWidth / 2 - half)) / (2 * half) * lanes;
    const float reach = drums ? kOuterReachDrums : kOuterReach;
    if (lane < -reach || lane >= lanes + reach) return drums ? kKickLane : -1;
    return std::clamp(static_cast<int>(std::floor(lane)), 0, lanes - 1);
}

std::array<Point, 4> LaneTarget(InstrumentKind kind, Layout layout, int lane, float window_w,
                                float window_h) {
    const int lanes = LaneCount(kind);
    const bool kick = kind == InstrumentKind::kDrums && lane == kKickLane;
    if (layout == Layout::kWide) {
        const float top = window_h * (kick ? kWideKickTop : kWideTop);
        const float bottom =
            kind == InstrumentKind::kDrums && !kick ? window_h * kWideKickTop : window_h;
        const float x0 = kick ? 0 : window_w * float(lane) / float(lanes);
        const float x1 = kick ? window_w : window_w * float(lane + 1) / float(lanes);
        return {Point{x0, top}, Point{x1, top}, Point{x1, bottom}, Point{x0, bottom}};
    }
    const Frame frame = FrameIn(window_w, window_h);
    const float y0 = kick ? kKickTop : kStrikeY - kTargetUp;
    const float y1 = kick ? kFrameHeight : kStrikeY + kTargetDown;
    const float left = kick ? 0.0f : float(lane) / float(lanes);
    const float right = kick ? 1.0f : float(lane + 1) / float(lanes);
    const auto at = [&](float across, float y) {
        return frame.ToWindow({kFrameWidth / 2 + HalfWidth(y) * (2 * across - 1), y});
    };
    return {at(left, y0), at(right, y0), at(right, y1), at(left, y1)};
}

const char* ButtonLabel(Button button) {
    switch (button) {
    case Button::kPause: return "PAUSE";
    case Button::kOverdrive: return "OVERDRIVE";
    case Button::kBack: return "BACK";
    case Button::kUp: return "UP";
    case Button::kDown: return "DOWN";
    case Button::kStart: return "START";
    case Button::kX: return "X";
    case Button::kY: return "Y";
    case Button::kInstrument: return "INSTRUMENT";
    case Button::kSettings: return "SETTINGS";
    }
    return "";
}

std::vector<PlacedButton> Buttons(InstrumentKind kind, bool playing, float window_w,
                                  float window_h) {
    std::vector<PlacedButton> out;
    if (window_w <= 0 || window_h <= 0) return out;
    const float s = FrameIn(window_w, window_h).scale;
    // `y` in frame pixels from the window's top, or from its bottom if negative
    const auto place = [&](Button button, bool right, float y, float h = kButtonH) {
        const float x = right ? window_w - (kButtonEdge + kButtonW) * s : kButtonEdge * s;
        const float top = y >= 0 ? y * s : window_h + y * s;
        out.push_back({button, {x, top, x + kButtonW * s, top + h * s}});
    };
    const auto from_bottom = [](int n) {
        return -(kButtonEdge + kButtonH) - float(n) * (kButtonH + kButtonGap);
    };
    if (playing) {
        place(Button::kPause, false, kButtonEdge);
        // a drum kit deploys it from its fills
        if (kind != InstrumentKind::kDrums) place(Button::kOverdrive, true, 296, 96);
        return out;
    }
    place(Button::kSettings, false, kButtonEdge);
    place(Button::kInstrument, false, kButtonEdge + kButtonH + kButtonGap);
    place(Button::kBack, false, from_bottom(0));
    place(Button::kStart, true, from_bottom(0));
    place(Button::kY, true, from_bottom(1));
    place(Button::kX, true, from_bottom(2));
    place(Button::kDown, true, from_bottom(3));
    place(Button::kUp, true, from_bottom(4));
    return out;
}

std::optional<Button> ButtonAt(InstrumentKind kind, bool playing, Point window, float window_w,
                               float window_h) {
    for (const PlacedButton& b : Buttons(kind, playing, window_w, window_h)) {
        if (b.box.Holds(window)) return b.button;
    }
    return std::nullopt;
}

InstrumentKind NextKind(InstrumentKind kind) {
    switch (kind) {
    case InstrumentKind::kGuitar: return InstrumentKind::kDrums;
    case InstrumentKind::kDrums: return InstrumentKind::kKeys;
    default: return InstrumentKind::kGuitar;
    }
}

// TouchPlay

void TouchPlay::Set(InstrumentKind kind, Layout layout, float window_w, float window_h) {
    if (kind == kind_ && layout == layout_ && window_w == window_w_ && window_h == window_h_) return;
    kind_ = kind;
    layout_ = layout;
    window_w_ = window_w;
    window_h_ = window_h;
    Clear();
}

void TouchPlay::SetPlaying(bool playing) {
    if (playing == playing_) return;
    playing_ = playing;
    Clear();
}

void TouchPlay::Clear() {
    fingers_.clear();
    strummed_at_.reset();
    strum_lanes_ = 0;
    hits_ = {};
    keys_ = {};
    lit_until_ = {};
    pressed_until_.clear();
}

TouchPlay::Landed TouchPlay::Down(uint64_t finger, Point window, Clock::time_point now) {
    Finger f;
    f.down_y = f.y = window.y;
    Landed landed;
    landed.button = f.button = ButtonAt(kind_, playing_, window, window_w_, window_h_);
    if (f.button) {
        Press(*f.button, now);
    } else if (playing_) {
        landed.lane = f.lane = LaneAt(kind_, layout_, window, window_w_, window_h_);
    }
    if (f.lane >= 0) {
        lit_until_[size_t(f.lane)] = now + kLight;
        if (kind_ == InstrumentKind::kDrums) {
            // two waiting at most: more would sound long after the fingers
            Hit& hit = hits_[size_t(f.lane)];
            hit.queued = std::min(hit.queued + 1, 2);
        } else if (kind_ == InstrumentKind::kKeys) {
            Key& key = keys_[size_t(f.lane)];
            const bool down = now < key.until || std::ranges::any_of(fingers_, [&](const auto& other) {
                return other.second.lane == f.lane;
            });
            if (down) key.gap = now + kHitGap;
            key.until = (down ? key.gap : now) + kKeyHold;
        } else {
            const uint32_t bit = 1u << f.lane;
            if (strummed_at_ && now - *strummed_at_ < kChordWindow) {
                strum_lanes_ |= bit;
            } else {
                strum_++;
                strummed_at_ = now;
                strum_lanes_ = bit;
                strum_up_ = !strum_up_;
            }
            f.strum = strum_;
        }
    }
    fingers_[finger] = f;
    return landed;
}

void TouchPlay::Move(uint64_t finger, Point window) {
    const auto it = fingers_.find(finger);
    if (it != fingers_.end()) it->second.y = window.y;
}

void TouchPlay::Up(uint64_t finger, Clock::time_point now) {
    const auto it = fingers_.find(finger);
    if (it == fingers_.end()) return;
    if (it->second.lane >= 0) {
        auto& until = lit_until_[size_t(it->second.lane)];
        until = std::max(until, now + kLight);
    }
    fingers_.erase(it);
}

void TouchPlay::Press(Button button, Clock::time_point now) {
    pressed_until_[button] = now + kButtonHold;
}

bool TouchPlay::Pressed(Button button, Clock::time_point now) const {
    const auto it = pressed_until_.find(button);
    if (it != pressed_until_.end() && now < it->second) return true;
    return std::ranges::any_of(fingers_, [&](const auto& f) { return f.second.button == button; });
}

void TouchPlay::ApplyNav(NavInputs& nav, Clock::time_point now) const {
    const auto add = [&](bool& held, Button button) { held = held || Pressed(button, now); };
    add(nav.start, Button::kPause);
    add(nav.start, Button::kStart);
    add(nav.b, Button::kBack);
    add(nav.x, Button::kX);
    add(nav.y, Button::kY);
    add(nav.dpad_up, Button::kUp);
    add(nav.dpad_down, Button::kDown);
}

void TouchPlay::ApplyGuitar(GuitarInputs& in, Clock::time_point now) {
    ApplyNav(in.nav, now);
    if (Pressed(Button::kOverdrive, now)) in.nav.back = true;
    if (!playing_ || !strummed_at_) return;
    const auto since = now - *strummed_at_;
    // Only the last strum's fingers fret: one still down from the note before
    // (lifted late, or the end of its sustain) would make a chord of this one.
    uint32_t lanes = since < kFretLinger ? strum_lanes_ : 0;
    float travel = 0;
    for (const auto& [id, f] : fingers_) {
        if (f.lane < 0 || f.strum != strum_) continue;
        lanes |= 1u << f.lane;
        travel = std::max(travel, std::abs(f.y - f.down_y));
    }
    for (int l = 0; l < kFretCount; l++) {
        if (lanes & (1u << l)) in.frets[size_t(l)] = true;
    }
    if (since < kStrumHold) (strum_up_ ? in.strum_up : in.strum_down) = true;
    const float scale = FrameIn(window_w_, window_h_).scale;
    const float bar = scale > 0 ? (travel / scale - kWhammyRest) / (kWhammyTravel - kWhammyRest) : 0;
    in.whammy = std::max(in.whammy, std::clamp(bar, 0.0f, 1.0f));
}

void TouchPlay::ApplyDrums(DrumInputs& in, Clock::time_point now) {
    ApplyNav(in.nav, now);
    if (!playing_) return;
    for (size_t l = 0; l < hits_.size(); l++) {
        Hit& hit = hits_[l];
        if (hit.on && now >= hit.on_until) {
            hit.on = false;
            hit.off_until = now + kHitGap;
        }
        if (!hit.on && hit.queued > 0 && now >= hit.off_until) {
            hit.queued--;
            hit.on = true;
            hit.on_until = now + kHitHold;
        }
        if (!hit.on) continue;
        if (l == size_t(kKickLane)) {
            in.kick1 = true;
        } else {
            in.pads[l] = kVelocity;
        }
    }
}

void TouchPlay::ApplyKeys(KeysInputs& in, Clock::time_point now) {
    ApplyNav(in.nav, now);
    if (Pressed(Button::kOverdrive, now)) in.overdrive = true;
    if (!playing_) return;
    std::array<bool, 5> held{};
    for (const auto& [id, f] : fingers_) {
        if (f.lane >= 0) held[size_t(f.lane)] = true;
    }
    for (size_t l = 0; l < keys_.size(); l++) {
        if ((held[l] || now < keys_[l].until) && now >= keys_[l].gap) in.keys[size_t(kLaneKeys[l])] = kVelocity;
    }
}

void TouchPlay::Apply(InstrumentInputs& in, Clock::time_point now) {
    switch (kind_) {
    case InstrumentKind::kGuitar: ApplyGuitar(in.guitar, now); break;
    case InstrumentKind::kDrums: ApplyDrums(in.drums, now); break;
    case InstrumentKind::kKeys: ApplyKeys(in.keys, now); break;
    default: break;  // Pro Guitar has no lanes to tap
    }
}

uint32_t TouchPlay::LitLanes(Clock::time_point now) const {
    uint32_t lit = 0;
    for (size_t l = 0; l < lit_until_.size(); l++) {
        if (now < lit_until_[l]) lit |= 1u << l;
    }
    for (const auto& [id, f] : fingers_) {
        if (f.lane >= 0) lit |= 1u << f.lane;
    }
    return lit;
}

}
