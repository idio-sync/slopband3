#include "touch_driver.h"
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>
#include <atomic>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include <rex/logging/logger.h>
#include <rex/ui/ui_system.h>
#include "src/Input/input_system.h"
#include "src/Input/song_state.h"
#include "src/Input/touch_pointer.h"
#include "src/Input/virtual_instrument.h"
#include "src/Launcher/binds.h"
#include "src/sdk_compat/cvar.h"
#include "src/settings.h"

namespace band3::input::touch {

namespace {

// the player the screen plays as
constexpr int kTouchPlayer = 1;

struct Shared {
    std::mutex mutex;
    TouchPlay play;
    TouchPointer pointer;
    // the window's size as last drawn, in ImGui's units, which the lanes and
    // buttons are in; and SDL's window units to one of those, for the mouse's
    // events (they differ where the screen's scale isn't 1)
    float window_w = 0, window_h = 0;
    float sdl_x = 1, sdl_y = 1;
};

Shared& State() {
    static Shared shared;
    return shared;
}

std::atomic<bool> g_on{false};
std::atomic<bool> g_hidden{false};
// set on the UI thread before the watch starts, cleared after it stops
rex::ui::IUISystem* g_ui = nullptr;
bool g_watching = false;

InstrumentKind KindFrom(std::string_view setting) {
    return ParseInstrumentKind(setting).value_or(InstrumentKind::kGuitar);
}

Layout LayoutFrom(std::string_view setting) {
    return setting == "wide" ? Layout::kWide : Layout::kHighway;
}

// band3's own screens have the fingers: the launcher, the pause menu, any
// dialog that takes the controller
bool Covered() { return g_hidden.load() || GameInputBlocked(); }

bool LanesPlay() { return !Covered() && SongBeingPlayed(); }

// The mouse as the finger moves it, on SDL's queue, for the UI system to hand
// on like a real one's. Not under State().mutex: pushing runs the watches.
void PushPointer(const std::vector<PointerEvent>& events, SDL_WindowID window) {
    for (const PointerEvent& p : events) {
        SDL_Event e{};
        switch (p.kind) {
        case PointerEvent::Kind::kMove:
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = window;
            e.motion.which = SDL_TOUCH_MOUSEID;
            e.motion.x = p.at.x;
            e.motion.y = p.at.y;
            break;
        case PointerEvent::Kind::kPress:
        case PointerEvent::Kind::kRelease:
            e.type = p.kind == PointerEvent::Kind::kPress ? SDL_EVENT_MOUSE_BUTTON_DOWN
                                                          : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = window;
            e.button.which = SDL_TOUCH_MOUSEID;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.down = p.kind == PointerEvent::Kind::kPress;
            e.button.clicks = 1;
            e.button.x = p.at.x;
            e.button.y = p.at.y;
            break;
        case PointerEvent::Kind::kWheel:
            e.type = SDL_EVENT_MOUSE_WHEEL;
            e.wheel.windowID = window;
            e.wheel.which = SDL_TOUCH_MOUSEID;
            e.wheel.y = p.wheel;
            e.wheel.mouse_x = p.at.x;
            e.wheel.mouse_y = p.at.y;
            break;
        }
        SDL_PushEvent(&e);
    }
}

void PushEscape(SDL_WindowID window) {
    for (const bool down : {true, false}) {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.windowID = window;
        e.key.scancode = SDL_SCANCODE_ESCAPE;
        e.key.key = SDLK_ESCAPE;
        e.key.down = down;
        SDL_PushEvent(&e);
    }
}

// the buttons that are band3's rather than the instrument's; any thread
void PressOwn(Button button) {
    if (button == Button::kSettings) {
        binds::Press("bind_pause_menu");
    } else if (button == Button::kInstrument && g_ui) {
        g_ui->PostTask([] {
            const InstrumentKind next = NextKind(KindFrom(REXCVAR_GET(touch_instrument)));
            rex::cvar::SetFlagByName("touch_instrument", InstrumentKindId(next));
        });
    }
}

void OnFinger(const SDL_TouchFingerEvent& f) {
    const auto now = Clock::now();
    std::vector<PointerEvent> pointer;
    TouchPlay::Landed landed;
    float sdl_x = 1, sdl_y = 1;
    {
        Shared& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.window_w <= 0 || s.window_h <= 0) return;
        sdl_x = s.sdl_x;
        sdl_y = s.sdl_y;
        const Point at{f.x * s.window_w, f.y * s.window_h};
        const uint64_t id = f.fingerID;
        const bool playing = LanesPlay();
        s.play.SetPlaying(playing);
        if (playing) pointer = s.pointer.Cancel();
        switch (f.type) {
        case SDL_EVENT_FINGER_DOWN: {
            if (!Covered()) landed = s.play.Down(id, at, now);
            if (!playing && !landed.button) {
                pointer = s.pointer.Down(id, at, FrameIn(s.window_w, s.window_h).scale);
            }
            break;
        }
        case SDL_EVENT_FINGER_MOTION:
            s.play.Move(id, at);
            if (!playing) pointer = s.pointer.Move(id, at);
            break;
        case SDL_EVENT_FINGER_CANCELED:
            s.play.Up(id, now);
            if (!playing) pointer = s.pointer.Cancel();
            break;
        default:
            s.play.Up(id, now);
            if (!playing) pointer = s.pointer.Up(id, at);
            break;
        }
    }
    for (PointerEvent& p : pointer) p.at = {p.at.x * sdl_x, p.at.y * sdl_y};
    PushPointer(pointer, f.windowID);
    if (landed.button) PressOwn(*landed.button);
}

void PressForGame(Button button) {
    Shared& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.play.SetPlaying(LanesPlay());
    s.play.Press(button, Clock::now());
}

bool SDLCALL Watch(void*, SDL_Event* event) {
    if (!g_on.load()) return true;
    switch (event->type) {
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_CANCELED: OnFinger(event->tfinger); break;
    case SDL_EVENT_KEY_DOWN:
        // Android's Back: pauses a song, goes back in the game's menus, and is
        // Escape in band3's own screens
        if (event->key.scancode != SDL_SCANCODE_AC_BACK || event->key.repeat) break;
        if (Covered()) {
            PushEscape(event->key.windowID);
        } else {
            PressForGame(SongBeingPlayed() ? Button::kPause : Button::kBack);
        }
        break;
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        if (LanesPlay()) PressForGame(Button::kPause);
        break;
    default: break;
    }
    return true;
}

// The settings as they are now, or with `name` about to be `value`. UI thread.
void Apply(std::string_view name = {}, std::string_view value = {}) {
    bool on = REXCVAR_GET(touch_controls);
    std::string kind = REXCVAR_GET(touch_instrument);
    std::string layout = REXCVAR_GET(touch_layout);
    if (name == "touch_controls") on = value == "true" || value == "1";
    if (name == "touch_instrument") kind = value;
    if (name == "touch_layout") layout = value;

    const bool was = g_on.exchange(on);
    // SDL would press the mouse as a finger lands (touch_pointer.h)
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, on ? "0" : "1");
    {
        Shared& s = State();
        std::lock_guard<std::mutex> lock(s.mutex);
        s.play.Set(KindFrom(kind), LayoutFrom(layout), s.window_w, s.window_h);
        if (!on) s.play.Clear();
    }
    VirtualInstrument& instrument = VirtualInstrument::ForPlayer(kTouchPlayer);
    if (on) {
        instrument.SetSource([](InstrumentInputs& in) {
            Shared& s = State();
            std::lock_guard<std::mutex> lock(s.mutex);
            s.play.SetPlaying(LanesPlay());
            s.play.Apply(in, Clock::now());
        });
        instrument.Plug(KindFrom(kind));
        if (!was) REXLOG_INFO("Touch: the screen plays as player {}'s {}", kTouchPlayer, kind);
    } else if (was) {
        instrument.Unplug();
        instrument.SetSource({});
        REXLOG_INFO("Touch: off");
    }
}

constexpr const char* kSettings[] = {"touch_controls", "touch_instrument", "touch_layout"};

}

void Start(rex::ui::IUISystem& ui) {
    if (g_watching) return;
    g_ui = &ui;
    // Android's Back comes as a key rather than closing band3
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    if (!SDL_AddEventWatch(Watch, nullptr)) {
        REXLOG_WARN("Touch: SDL gives no events, so the screen can't be played: {}", SDL_GetError());
        return;
    }
    g_watching = true;
    Apply();
    for (const char* setting : kSettings) {
        rex::cvar::RegisterChangeCallback(
            setting, [](std::string_view name, std::string_view value) { Apply(name, value); });
    }
}

void Stop() {
    if (!g_watching) return;
    for (const char* setting : kSettings) rex::cvar::UnregisterChangeCallbacks(setting);
    SDL_RemoveEventWatch(Watch, nullptr);
    g_watching = false;
    g_on.store(false);
    VirtualInstrument::ForPlayer(kTouchPlayer).SetSource({});
    g_ui = nullptr;
}

void SetHidden(bool hidden) { g_hidden.store(hidden); }

View UpdateView(float window_w, float window_h) {
    // band3's only SDL window
    int count = 0, sdl_w = 0, sdl_h = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    if (windows && count > 0) SDL_GetWindowSize(windows[0], &sdl_w, &sdl_h);
    SDL_free(windows);
    Shared& s = State();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (window_w != s.window_w || window_h != s.window_h) {
        s.window_w = window_w;
        s.window_h = window_h;
        s.play.Set(s.play.kind(), s.play.layout(), window_w, window_h);
    }
    if (sdl_w > 0 && sdl_h > 0 && window_w > 0 && window_h > 0) {
        s.sdl_x = float(sdl_w) / window_w;
        s.sdl_y = float(sdl_h) / window_h;
    }
    const bool playing = LanesPlay();
    s.play.SetPlaying(playing);
    return {.shown = g_on.load() && !Covered(),
            .playing = playing,
            .guides = REXCVAR_GET(touch_guides),
            .kind = s.play.kind(),
            .layout = s.play.layout(),
            .lit_lanes = s.play.LitLanes(Clock::now())};
}

}
