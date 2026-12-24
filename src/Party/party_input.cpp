#include "party_input.h"
#include <atomic>
#include <mutex>
#include "src/Hooks/song_pause.h"
#include "src/Input/xinput_state.h"

namespace band3::party_queue {

namespace {

std::atomic<bool> g_lock{false}, g_pick{true}, g_pause{false};
// where the last read was, for FilterPad, which reads right after
std::atomic<Where> g_where{Where::kMenus};

struct Shared {
    std::mutex mutex;
    Remote remote;
    // The game takes a state in only when its packet number changes, so it
    // moves on whenever what's done to the state does
    struct Applied {
        bool filtered = false;
        Where where = Where::kMenus;
        uint16_t pressed = 0;
        uint32_t packets = 0;
    };
    std::array<Applied, Remote::kPlayers> applied{};
};

Shared& State() {
    static Shared shared;
    return shared;
}

LockRules Rules() {
    return {g_lock.load(std::memory_order_relaxed), g_pick.load(std::memory_order_relaxed),
            g_pause.load(std::memory_order_relaxed)};
}

}  // namespace

void SetLockRules(const LockRules& rules) {
    g_pick.store(rules.players_pick, std::memory_order_relaxed);
    g_pause.store(rules.players_pause, std::memory_order_relaxed);
    g_lock.store(rules.lock, std::memory_order_relaxed);
}

bool PressRemote(int player, uint16_t buttons) {
    std::lock_guard lock(State().mutex);
    return State().remote.Press(player, buttons, Remote::Clock::now());
}

std::array<bool, Remote::kPlayers> ConnectedPads() {
    std::lock_guard lock(State().mutex);
    return State().remote.Connected(Remote::Clock::now());
}

void OnPadRead(uint32_t user, rex::input::X_INPUT_STATE* state, uint8_t* base) {
    if (user >= Remote::kPlayers) return;
    const LockRules rules = Rules();
    Where where = Where::kMenus;
    if (rules.lock && state) {
        const bool gameplay = song_pause::OnGameplayScreen(base);
        where = WhereIs(gameplay ? "" : song_pause::CurrentScreen(base), gameplay, song_pause::Paused());
        g_where.store(where, std::memory_order_relaxed);
        input::StoreGamepad(Filter(input::LoadGamepad(state->gamepad), where, rules), state->gamepad);
    }
    Shared& shared = State();
    std::lock_guard lock(shared.mutex);
    const uint16_t press = shared.remote.Update(user, state != nullptr, Remote::Clock::now());
    if (!state) return;
    if (press) state->gamepad.buttons = static_cast<uint16_t>(state->gamepad.buttons | press);
    Shared::Applied& applied = shared.applied[user];
    if (applied.filtered != rules.lock || applied.where != where || applied.pressed != press) {
        applied.filtered = rules.lock;
        applied.where = where;
        applied.pressed = press;
        applied.packets++;
    }
    state->packet_number = state->packet_number + applied.packets;
}

void FilterPad(rex::input::X_INPUT_STATE& state) {
    const LockRules rules = Rules();
    if (!rules.lock) return;
    input::StoreGamepad(
        Filter(input::LoadGamepad(state.gamepad), g_where.load(std::memory_order_relaxed), rules), state.gamepad);
}

}  // namespace band3::party_queue
