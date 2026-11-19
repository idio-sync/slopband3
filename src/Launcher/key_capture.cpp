#include "key_capture.h"
#include <algorithm>
#include <imgui.h>
#include "key_names.h"

namespace band3::launcher {

namespace {

// the frame a row last waited for a key in; below any frame when none does
constexpr int kNone = -2;
int g_capture_frame = kNone;

}

void NoteKeyCapture(int frame) { g_capture_frame = frame; }

void EndKeyCapture() { g_capture_frame = kNone; }

bool KeyCaptureActive(int frame) { return g_capture_frame != kNone && g_capture_frame >= frame - 1; }

std::string_view CapturedKeyName(std::span<const ImGuiKey> pressed) {
    for (const ImGuiKey key : pressed) {
        if (const std::string_view name = SdkKeyName(key); !name.empty()) return name;
    }
    return {};
}

std::string CapturedKeyChord(std::span<const ImGuiKey> pressed, uint8_t mods) {
    for (const ImGuiKey key : pressed) {
        const std::string_view name = SdkKeyName(key);
        if (name.empty() || name == "Shift" || name == "Control" || name == "Alt") continue;
        return FormatKeyChord(KeyChord{.mods = mods, .key = std::string(name)});
    }
    return {};
}

bool BindGuard::Down(uint16_t virtual_key, bool repeat, bool capturing) {
    const bool held = std::ranges::find(held_, virtual_key) != held_.end();
    if (capturing) {
        if (!held) held_.push_back(virtual_key);
        return true;
    }
    if (repeat && held) return true;
    // pressed afresh: whatever it took of this key, the key came up since
    if (held) std::erase(held_, virtual_key);
    return false;
}

void BindGuard::Up(uint16_t virtual_key) { std::erase(held_, virtual_key); }

}
