#include "party_input.h"
#include <atomic>
#include <mutex>
#include "party_band.h"
#include "src/Hooks/song_pause.h"
#include "src/Input/xinput_state.h"

namespace band3::party_queue {

namespace {

std::atomic<bool> g_lock{false}, g_join{true}, g_pick{true}, g_pause{false};
// where the last read was, for FilterPad, which reads right after
std::atomic<Where> g_where{Where::kMenus};
std::atomic<bool> g_any_pressed{false}, g_back_pressed{false};

struct Shared {
    std::mutex mutex;
    Remote remote;
    // The game takes a state in only when its packet number changes, so it
    // moves on whenever what's done to the state does
    struct Applied {
        bool filtered = false;
        Where where = Where::kMenus;
        uint16_t pressed = 0;
        BandPlace place;
        bool hidden = false;
        uint32_t packets = 0;
    };
    std::array<Applied, Remote::kPlayers> applied{};
    std::array<LeaveHold, Remote::kPlayers> holds{};
    std::array<uint16_t, Remote::kPlayers> raw{};  // the buttons down at the last read
    // Back went down while locked: the press that opens the menus isn't theirs
    std::array<bool, Remote::kPlayers> back_hidden{};
};

Shared& State() {
    static Shared shared;
    return shared;
}

LockRules Rules() {
    return {g_lock.load(std::memory_order_relaxed), g_join.load(std::memory_order_relaxed),
            g_pick.load(std::memory_order_relaxed), g_pause.load(std::memory_order_relaxed)};
}

}  // namespace

bool Locked() { return g_lock.load(std::memory_order_relaxed); }

void SetLockRules(const LockRules& rules) {
    g_join.store(rules.players_join, std::memory_order_relaxed);
    g_pick.store(rules.players_pick, std::memory_order_relaxed);
    g_pause.store(rules.players_pause, std::memory_order_relaxed);
    g_lock.store(rules.lock, std::memory_order_relaxed);
}

PadPresses TakePadPresses() {
    return {g_any_pressed.exchange(false, std::memory_order_relaxed),
            g_back_pressed.exchange(false, std::memory_order_relaxed)};
}

bool PressRemote(int player, uint16_t buttons) {
    std::lock_guard lock(State().mutex);
    return State().remote.Press(player, buttons, Remote::Clock::now(), JoinedPads());
}

std::array<bool, Remote::kPlayers> ConnectedPads() {
    std::lock_guard lock(State().mutex);
    return State().remote.Connected(Remote::Clock::now());
}

void OnPadRead(uint32_t user, rex::input::X_INPUT_STATE* state, uint8_t* base) {
    if (user >= Remote::kPlayers) return;
    const LockRules rules = Rules();
    Where where = Where::kMenus;
    BandPlace place;
    bool hidden = false;
    bool back_hidden = false;
    if (state) {
        const uint16_t down = state->gamepad.buttons;
        std::lock_guard lock(State().mutex);
        const auto pressed = static_cast<uint16_t>(down & ~State().raw[user]);
        State().raw[user] = down;
        if (pressed) g_any_pressed.store(true, std::memory_order_relaxed);
        if (pressed & input::xbox::kBack) {
            g_back_pressed.store(true, std::memory_order_relaxed);
            State().back_hidden[user] = rules.lock;
        }
        if (!(down & input::xbox::kBack)) State().back_hidden[user] = false;
        back_hidden = State().back_hidden[user];
    }
    if (rules.lock && state) {
        place = PlaceOf(user);
        const bool gameplay = song_pause::OnGameplayScreen(base);
        where = WhereIs(gameplay ? "" : song_pause::CurrentScreen(base), gameplay, song_pause::Paused());
        g_where.store(where, std::memory_order_relaxed);
        const input::Gamepad360 raw = input::LoadGamepad(state->gamepad);
        input::Gamepad360 kept = Filter(raw, where, rules, place);
        if (rules.players_join) {
            // where Start pauses, the pause menu has a way out of its own
            const bool may_leave = place.known && where != Where::kPaused &&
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
    if (back_hidden && !rules.lock) {
        state->gamepad.buttons = static_cast<uint16_t>(state->gamepad.buttons & ~input::xbox::kBack);
    }
    Shared& shared = State();
    std::lock_guard lock(shared.mutex);
    const uint16_t press = shared.remote.Update(user, state != nullptr, Remote::Clock::now());
    if (!state) return;
    if (press) state->gamepad.buttons = static_cast<uint16_t>(state->gamepad.buttons | press);
    Shared::Applied& applied = shared.applied[user];
    if (applied.filtered != rules.lock || applied.where != where || applied.pressed != press ||
        applied.hidden != hidden || applied.place.joined != place.joined || applied.place.known != place.known ||
        applied.place.choosing != place.choosing || applied.place.can_back != place.can_back) {
        applied.filtered = rules.lock;
        applied.where = where;
        applied.pressed = press;
        applied.hidden = hidden;
        applied.place = place;
        applied.packets++;
    }
    state->packet_number = state->packet_number + applied.packets;
}

void FilterPad(uint32_t user, rex::input::X_INPUT_STATE& state) {
    const LockRules rules = Rules();
    if (!rules.lock) return;
    input::StoreGamepad(
        Filter(input::LoadGamepad(state.gamepad), g_where.load(std::memory_order_relaxed), rules, PlaceOf(user)),
        state.gamepad);
}

}  // namespace band3::party_queue
