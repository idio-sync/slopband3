#include "key_names.h"
#include <imgui.h>
#include <utility>
#include <vector>

namespace band3::launcher {

namespace {

// The SDK's key names and their Windows virtual keys, in its order
// (rexruntime.dll's ParseVirtualKey table). Return and NumpadEnter share
// VK_RETURN; a key is named by the first.
constexpr std::pair<std::string_view, uint16_t> kSdkNames[] = {
    {"F1", 0x70},          {"F2", 0x71},          {"F3", 0x72},         {"F4", 0x73},
    {"F5", 0x74},          {"F6", 0x75},          {"F7", 0x76},         {"F8", 0x77},
    {"F9", 0x78},          {"F10", 0x79},         {"F11", 0x7A},        {"F12", 0x7B},
    {"F13", 0x7C},         {"F14", 0x7D},         {"F15", 0x7E},        {"F16", 0x7F},
    {"F17", 0x80},         {"F18", 0x81},         {"F19", 0x82},        {"F20", 0x83},
    {"F21", 0x84},         {"F22", 0x85},         {"F23", 0x86},        {"F24", 0x87},
    {"A", 0x41},           {"B", 0x42},           {"C", 0x43},          {"D", 0x44},
    {"E", 0x45},           {"F", 0x46},           {"G", 0x47},          {"H", 0x48},
    {"I", 0x49},           {"J", 0x4A},           {"K", 0x4B},          {"L", 0x4C},
    {"M", 0x4D},           {"N", 0x4E},           {"O", 0x4F},          {"P", 0x50},
    {"Q", 0x51},           {"R", 0x52},           {"S", 0x53},          {"T", 0x54},
    {"U", 0x55},           {"V", 0x56},           {"W", 0x57},          {"X", 0x58},
    {"Y", 0x59},           {"Z", 0x5A},           {"0", 0x30},          {"1", 0x31},
    {"2", 0x32},           {"3", 0x33},           {"4", 0x34},          {"5", 0x35},
    {"6", 0x36},           {"7", 0x37},           {"8", 0x38},          {"9", 0x39},
    {"Backtick", 0xC0},    {"Minus", 0xBD},       {"Plus", 0xBB},       {"Comma", 0xBC},
    {"Period", 0xBE},      {"Semicolon", 0xBA},   {"Slash", 0xBF},      {"Backslash", 0xDC},
    {"LBracket", 0xDB},    {"RBracket", 0xDD},    {"Quote", 0xDE},      {"Escape", 0x1B},
    {"Return", 0x0D},      {"Space", 0x20},       {"Tab", 0x09},        {"Backspace", 0x08},
    {"Delete", 0x2E},      {"Insert", 0x2D},      {"Home", 0x24},       {"End", 0x23},
    {"PageUp", 0x21},      {"PageDown", 0x22},    {"Left", 0x25},       {"Right", 0x27},
    {"Up", 0x26},          {"Down", 0x28},        {"Shift", 0x10},      {"Control", 0x11},
    {"Alt", 0x12},         {"Numpad0", 0x60},     {"Numpad1", 0x61},    {"Numpad2", 0x62},
    {"Numpad3", 0x63},     {"Numpad4", 0x64},     {"Numpad5", 0x65},    {"Numpad6", 0x66},
    {"Numpad7", 0x67},     {"Numpad8", 0x68},     {"Numpad9", 0x69},    {"NumpadEnter", 0x0D},
    {"NumpadPlus", 0x6B},  {"NumpadMinus", 0x6D}, {"NumpadStar", 0x6A}, {"NumpadSlash", 0x6F},
    {"PrintScreen", 0x2C}, {"Pause", 0x13},       {"CapsLock", 0x14},   {"NumLock", 0x90},
    {"ScrollLock", 0x91},  {"LMB", 0x01},         {"RMB", 0x02},        {"MMB", 0x04},
};

// The Windows virtual key behind an ImGui key, as the SDK's window maps them
// (rexruntime.dll's table: Shift, Ctrl and Alt come as the left ones), with
// the keys it doesn't send (the right ones, F13 to F24, the keypad's Enter)
// as Windows would. 0 for none.
uint16_t VirtualKeyOf(ImGuiKey key) {
    if (key >= ImGuiKey_0 && key <= ImGuiKey_9) return uint16_t(0x30 + (key - ImGuiKey_0));
    if (key >= ImGuiKey_A && key <= ImGuiKey_Z) return uint16_t(0x41 + (key - ImGuiKey_A));
    if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24) return uint16_t(0x70 + (key - ImGuiKey_F1));
    if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9) {
        return uint16_t(0x60 + (key - ImGuiKey_Keypad0));
    }
    switch (key) {
    case ImGuiKey_Tab: return 0x09;
    case ImGuiKey_LeftArrow: return 0x25;
    case ImGuiKey_RightArrow: return 0x27;
    case ImGuiKey_UpArrow: return 0x26;
    case ImGuiKey_DownArrow: return 0x28;
    case ImGuiKey_PageUp: return 0x21;
    case ImGuiKey_PageDown: return 0x22;
    case ImGuiKey_Home: return 0x24;
    case ImGuiKey_End: return 0x23;
    case ImGuiKey_Insert: return 0x2D;
    case ImGuiKey_Delete: return 0x2E;
    case ImGuiKey_Backspace: return 0x08;
    case ImGuiKey_Space: return 0x20;
    case ImGuiKey_Enter:
    case ImGuiKey_KeypadEnter: return 0x0D;
    case ImGuiKey_Escape: return 0x1B;
    case ImGuiKey_LeftShift:
    case ImGuiKey_RightShift: return 0x10;
    case ImGuiKey_LeftCtrl:
    case ImGuiKey_RightCtrl: return 0x11;
    case ImGuiKey_LeftAlt:
    case ImGuiKey_RightAlt: return 0x12;
    case ImGuiKey_Apostrophe: return 0xDE;
    case ImGuiKey_Comma: return 0xBC;
    case ImGuiKey_Minus: return 0xBD;
    case ImGuiKey_Period: return 0xBE;
    case ImGuiKey_Slash: return 0xBF;
    case ImGuiKey_Semicolon: return 0xBA;
    case ImGuiKey_Equal: return 0xBB;
    case ImGuiKey_LeftBracket: return 0xDB;
    case ImGuiKey_Backslash: return 0xDC;
    case ImGuiKey_RightBracket: return 0xDD;
    case ImGuiKey_GraveAccent: return 0xC0;
    case ImGuiKey_CapsLock: return 0x14;
    case ImGuiKey_ScrollLock: return 0x91;
    case ImGuiKey_NumLock: return 0x90;
    case ImGuiKey_PrintScreen: return 0x2C;
    case ImGuiKey_Pause: return 0x13;
    // the SDK's window sends the keypad's point as VK_DECIMAL, which it can't name
    case ImGuiKey_KeypadDecimal: return 0x6E;
    case ImGuiKey_KeypadDivide: return 0x6F;
    case ImGuiKey_KeypadMultiply: return 0x6A;
    case ImGuiKey_KeypadSubtract: return 0x6D;
    case ImGuiKey_KeypadAdd: return 0x6B;
    // the mouse's buttons are the SDK's LMB, RMB and MMB, but a click is no
    // key press: it cancels waiting for one
    default: return 0;
    }
}

}

std::string_view SdkKeyName(ImGuiKey key) {
    const uint16_t vk = VirtualKeyOf(key);
    if (vk == 0) return {};
    for (const auto& [name, code] : kSdkNames) {
        if (code == vk) return name;
    }
    return {};
}

uint16_t SdkKeyCode(std::string_view name) {
    for (const auto& [n, code] : kSdkNames) {
        if (n == name) return code;
    }
    return 0;
}

namespace {

std::string_view TrimSpaces(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}

// the bit of a modifier the SDK knows, or 0
uint8_t ModifierBit(std::string_view name) {
    if (name == "Shift") return kModShift;
    if (name == "Ctrl" || name == "Control") return kModCtrl;
    if (name == "Alt") return kModAlt;
    return 0;
}

}

KeyChord ParseKeyChord(std::string_view text) {
    KeyChord out;
    std::string_view rest = TrimSpaces(text);
    // as the SDK does: a '+' at the start, or none, ends the modifiers
    for (size_t plus = rest.find('+'); plus != std::string_view::npos && plus > 0; plus = rest.find('+')) {
        const uint8_t bit = ModifierBit(rest.substr(0, plus));
        if (bit == 0) break;
        out.mods |= bit;
        rest.remove_prefix(plus + 1);
    }
    out.key = std::string(rest);
    return out;
}

std::string FormatKeyChord(const KeyChord& chord) {
    std::string out;
    if (chord.mods & kModCtrl) out += "Ctrl+";
    if (chord.mods & kModShift) out += "Shift+";
    if (chord.mods & kModAlt) out += "Alt+";
    return out + chord.key;
}

bool SameKeyChord(const KeyChord& a, const KeyChord& b) {
    if (a.mods != b.mods) return false;
    const uint16_t code = SdkKeyCode(a.key);
    if (code != 0) return code == SdkKeyCode(b.key);
    return SdkKeyCode(b.key) == 0 && a.key == b.key;
}

std::vector<std::string> SplitKeyList(std::string_view list) {
    std::vector<std::string> out;
    while (true) {
        const size_t comma = list.find(',');
        const std::string_view piece = TrimSpaces(list.substr(0, comma));
        if (!piece.empty()) out.emplace_back(piece);
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
    return out;
}

std::string JoinKeyList(const std::vector<std::string>& chords) {
    std::string out;
    for (const std::string& chord : chords) out += (out.empty() ? "" : ",") + chord;
    return out;
}

std::string KeyListLabel(std::string_view list) {
    std::string out;
    for (const std::string& chord : SplitKeyList(list)) out += (out.empty() ? "" : ", ") + chord;
    return out;
}

std::string ToggleKeyChord(std::string_view list, std::string_view chord) {
    const KeyChord toggled = ParseKeyChord(chord);
    std::vector<std::string> chords = SplitKeyList(list);
    const size_t removed = std::erase_if(
        chords, [&](const std::string& c) { return SameKeyChord(ParseKeyChord(c), toggled); });
    if (removed == 0) chords.push_back(FormatKeyChord(toggled));
    return JoinKeyList(chords);
}

}
