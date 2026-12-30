#include "party_input.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include "party_band.h"
#include "src/Hooks/song_pause.h"
#include "src/Input/xinput_state.h"

namespace band3::party_queue {

namespace {

std::atomic<bool> g_lock{false}, g_join{true}, g_pick{true}, g_pause{false}, g_queue_screen{false};
// where the last read was, for FilterPad, which reads right after
std::atomic<Where> g_where{Where::kMenus};

// when each controller was last pressed, before anything is taken out
std::array<std::atomic<std::chrono::steady_clock::rep>, Remote::kPlayers> g_pressed{};

struct Shared {
    std::mutex mutex;
    Remote remote;
    // The game takes a state in only when its packet number changes, so it
    // moves on whenever what's done to the state does
    struct Applied {
        bool filtered = false;
        bool queue_screen = false;
        Where where = Where::kMenus;
        uint16_t pressed = 0;
        BandPlace place;
        bool hidden = false;
        uint32_t packets = 0;
    };
    std::array<Applied, Remote::kPlayers> applied{};
    std::array<LeaveHold, Remote::kPlayers> holds{};
};

Shared& State() {
    static Shared shared;
    return shared;
}

LockRules CurrentRules() {
    return {g_lock.load(std::memory_order_relaxed), g_join.load(std::memory_order_relaxed),
            g_pick.load(std::memory_order_relaxed), g_pause.load(std::memory_order_relaxed),
            g_queue_screen.load(std::memory_order_relaxed)};
}

}  // namespace

bool Locked() { return g_lock.load(std::memory_order_relaxed); }

void SetLockRules(const LockRules& rules) {
    g_join.store(rules.players_join, std::memory_order_relaxed);
    g_pick.store(rules.players_pick, std::memory_order_relaxed);
    g_pause.store(rules.players_pause, std::memory_order_relaxed);
    g_queue_screen.store(rules.queue_screen, std::memory_order_relaxed);
    g_lock.store(rules.lock, std::memory_order_relaxed);
}

bool PressRemote(int player, uint16_t buttons) {
    std::lock_guard lock(State().mutex);
    return State().remote.Press(player, buttons, Remote::Clock::now(), PressingPads());
}

std::array<bool, Remote::kPlayers> ConnectedPads() {
    std::lock_guard lock(State().mutex);
    return State().remote.Connected(Remote::Clock::now());
}

std::array<double, Remote::kPlayers> IdlePads() {
    using Clock = std::chrono::steady_clock;
    const auto now = Clock::now().time_since_epoch();
    std::array<double, Remote::kPlayers> out{};
    for (size_t i = 0; i < out.size(); i++) {
        out[i] = std::chrono::duration<double>(now - Clock::duration(g_pressed[i].load(std::memory_order_relaxed))).count();
    }
    return out;
}

void NotePad(uint32_t user, const rex::input::X_INPUT_STATE* state) {
    if (user >= Remote::kPlayers || !state) return;
    const input::Gamepad360 pad = input::LoadGamepad(state->gamepad);
    if (!pad.buttons && pad.thumb_ly > -0x4000 && pad.thumb_ly < 0x4000) return;
    g_pressed[user].store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
}

void OnPadRead(uint32_t user, rex::input::X_INPUT_STATE* state, uint8_t* base) {
    if (user >= Remote::kPlayers) return;
    NotePad(user, state);
    const LockRules rules = CurrentRules();
    Where where = Where::kMenus;
    BandPlace place;
    bool hidden = false;
    if (rules.lock && state) {
        place = PlaceOf(user);
        const bool gameplay = song_pause::OnGameplayScreen(base);
        where = WhereIs(gameplay ? "" : song_pause::CurrentScreen(base), gameplay, song_pause::Paused());
        g_where.store(where, std::memory_order_relaxed);
        const input::Gamepad360 raw = input::LoadGamepad(state->gamepad);
        input::Gamepad360 kept = Filter(raw, where, rules, place);
        if (rules.players_join) {
            // where Start pauses or opens their panel, those have a way out
            const bool may_leave = place.known && where != Where::kPaused &&
                                   !(where == Where::kMenus && rules.queue_screen) &&
                                   !(where == Where::kPlaying && rules.players_pause);
            std::lock_guard lock(State().mutex);
            LeaveHold& hold = State().holds[user];
            const bool left = hold.Update((raw.buttons & input::xbox::kStart) != 0, may_leave,
                                          place.known && place.joined, LeaveHold::Clock::now());
            if (left) RequestLeave(static_cast<int>(user));
            hidden = hold.Hide() && may_leave;
        }
        if (hidden) kept.buttons &= static_cast<uint16_t>(~input::xbox::kStart);
        input::StoreGamepad(kept, state->gamepad);
    }
    Shared& shared = State();
    std::lock_guard lock(shared.mutex);
    const uint16_t press = shared.remote.Update(user, state != nullptr, Remote::Clock::now());
    if (!state) return;
    if (press) state->gamepad.buttons = static_cast<uint16_t>(state->gamepad.buttons | press);
    Shared::Applied& applied = shared.applied[user];
    if (applied.filtered != rules.lock || applied.where != where || applied.pressed != press ||
        applied.hidden != hidden || applied.queue_screen != rules.queue_screen ||
        applied.place.menu != place.menu || applied.place.joined != place.joined || applied.place.known != place.known ||
        applied.place.choosing != place.choosing || applied.place.can_back != place.can_back) {
        applied.filtered = rules.lock;
        applied.where = where;
        applied.queue_screen = rules.queue_screen;
        applied.pressed = press;
        applied.hidden = hidden;
        applied.place = place;
        applied.packets++;
    }
    state->packet_number = state->packet_number + applied.packets;
}

void FilterPad(uint32_t user, rex::input::X_INPUT_STATE& state) {
    const LockRules rules = CurrentRules();
    if (!rules.lock) return;
    input::StoreGamepad(
        Filter(input::LoadGamepad(state.gamepad), g_where.load(std::memory_order_relaxed), rules, PlaceOf(user)),
        state.gamepad);
}

}  // namespace band3::party_queue
