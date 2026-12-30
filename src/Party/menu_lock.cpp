#include "menu_lock.h"
#include <algorithm>
#include <utility>

namespace band3::party_queue {

namespace xbox = input::xbox;

namespace {
constexpr uint16_t kGuide = 0x0400;
constexpr uint16_t kDpad = xbox::kDpadUp | xbox::kDpadDown | xbox::kDpadLeft | xbox::kDpadRight;
}

Where WhereIs(std::string_view screen, bool gameplay, bool paused) {
    if (gameplay) return paused ? Where::kPaused : Where::kPlaying;
    if (screen == "part_difficulty_screen") return Where::kPartSelect;
    return Where::kMenus;
}

input::Gamepad360 Filter(const input::Gamepad360& in, Where where, const LockRules& rules,
                         const BandPlace& place) {
    if (!rules.lock) return in;
    input::Gamepad360 out;
    if (place.known && !place.joined) {
        // someone picking up an instrument
        if (rules.players_join && where != Where::kPaused) out.buttons = in.buttons & xbox::kStart;
        return out;
    }
    if (rules.queue_screen && where == Where::kMenus) {
        if (place.menu) {
            out = in;
            out.buttons &= static_cast<uint16_t>(~kGuide);
        } else if (place.joined) {
            out.buttons = in.buttons & xbox::kStart;
        }
        return out;
    }
    if (place.choosing) {
        // no red from the first choice: it leaves the song
        const int buttons = kDpad | xbox::kButtonA | (place.can_back ? xbox::kButtonB : 0);
        if (rules.players_pick) out.buttons = static_cast<uint16_t>(in.buttons & buttons);
        return out;
    }
    switch (where) {
        case Where::kPlaying:
            out = in;
            out.buttons &= static_cast<uint16_t>(~kGuide);
            if (!rules.players_pause) out.buttons &= static_cast<uint16_t>(~xbox::kStart);
            return out;
        case Where::kPartSelect:
            // no red: from the first choice it leaves for the library
            if (rules.players_pick) out.buttons = in.buttons & (kDpad | xbox::kButtonA);
            return out;
        case Where::kMenus:
        case Where::kPaused:
            break;
    }
    return out;
}

bool LeaveHold::Update(bool start, bool may_leave, bool joined, Clock::time_point now) {
    if (!start) {
        since_.reset();
        began_joined_ = done_ = false;
        return false;
    }
    if (!since_) {
        since_ = now;
        began_joined_ = joined;
    }
    // held through a menu where it doesn't count, it starts over
    if (!may_leave) since_ = now;
    if (done_ || !began_joined_ || !joined || now - *since_ < kHold) return false;
    return done_ = true;
}

std::optional<uint16_t> RemoteButton(std::string_view name) {
    static constexpr std::pair<std::string_view, uint16_t> kButtons[] = {
        {"up", xbox::kDpadUp},     {"down", xbox::kDpadDown}, {"left", xbox::kDpadLeft},
        {"right", xbox::kDpadRight}, {"green", xbox::kButtonA}, {"red", xbox::kButtonB},
        {"yellow", xbox::kButtonY}, {"blue", xbox::kButtonX},  {"start", xbox::kStart},
        {"back", xbox::kBack},
    };
    for (const auto& [key, bits] : kButtons) {
        if (key == name) return bits;
    }
    return std::nullopt;
}

std::array<bool, Remote::kPlayers> Remote::Connected(Clock::time_point now) const {
    std::array<bool, kPlayers> out{};
    for (uint32_t i = 0; i < kPlayers; i++) out[i] = seen_[i] && now - *seen_[i] < kFresh;
    return out;
}

bool Remote::Press(int player, uint16_t buttons, Clock::time_point now, const std::array<bool, kPlayers>& joined) {
    const auto connected = Connected(now);
    uint32_t user = kPlayers;
    if (player == 0) {
        // the menus only listen to the band
        for (uint32_t i = 0; i < kPlayers && user == kPlayers; i++) {
            if (connected[i] && joined[i]) user = i;
        }
        for (uint32_t i = 0; i < kPlayers && user == kPlayers; i++) {
            if (connected[i]) user = i;
        }
    } else if (player >= 1 && player <= static_cast<int>(kPlayers) && connected[static_cast<size_t>(player - 1)]) {
        user = static_cast<uint32_t>(player - 1);
    }
    if (user == kPlayers || waiting_ == kMaxWaiting) return false;
    if (waiting_ == 0) queued_at_ = now;
    queue_[waiting_++] = {user, buttons};
    return true;
}

uint16_t Remote::Update(uint32_t user, bool connected, Clock::time_point now) {
    if (user >= kPlayers) return 0;
    if (connected) seen_[user] = now;
    else seen_[user].reset();
    if (waiting_ == 0) return 0;
    const auto next = [&] {
        std::move(queue_.begin() + 1, queue_.begin() + static_cast<std::ptrdiff_t>(waiting_), queue_.begin());
        waiting_--;
        since_.reset();
        queued_at_ = now;
    };
    // its controller went before its press began: don't hold up the rest
    if (!since_ && queued_at_ && now - *queued_at_ > kFresh) {
        next();
        return 0;
    }
    if (queue_[0].user != user) return 0;
    if (!connected) {
        next();
        return 0;
    }
    if (!since_) since_ = now;
    if (now - *since_ < kHold) return queue_[0].buttons;
    if (now - *since_ >= kHold + kGap) next();
    return 0;
}

}  // namespace band3::party_queue
