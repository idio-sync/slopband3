#include "instrument_lab.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <utility>
#include <vector>
#include <imgui.h>
#include "src/sdk_compat/cvar.h"
#include "hid_instruments.h"
#include "joypad_lag_status.h"
#include "midi_drums_driver.h"
#include "midi_guitar_driver.h"
#include "midi_keys_driver.h"
#include "pro_instrument_status.h"
#include "virtual_instrument.h"
#include "src/Audio/mic_mapping_status.h"
#include "src/Audio/usb_mic_capture.h"
#include "src/Launcher/launcher_style.h"
#include "src/Launcher/ui/controls.h"
#include "src/Launcher/ui/widgets.h"
#include "src/settings.h"

namespace band3::input {

namespace {

namespace ui = launcher::ui;
namespace color = launcher::ui::color;
using launcher::Px;
using ui::Controls;

constexpr const char* kFretNames[kFretCount] = {"Green", "Red", "Yellow", "Blue", "Orange"};
constexpr ImU32 kFretColors[kFretCount] = {color::kFretGreen, color::kFretRed, color::kFretYellow,
                                           color::kFretBlue, color::kFretOrange};
constexpr const char* kPadNames[kPadCount] = {"Red pad", "Yellow pad", "Blue pad", "Green pad"};
constexpr ImU32 kPadColors[kPadCount] = {color::kFretRed, color::kFretYellow, color::kFretBlue,
                                         color::kFretGreen};
constexpr const char* kCymbalNames[kCymbalCount] = {"Yellow cymbal", "Blue cymbal",
                                                    "Green cymbal"};
constexpr ImU32 kCymbalColors[kCymbalCount] = {color::kFretYellow, color::kFretBlue,
                                               color::kFretGreen};
constexpr const char* kStringNames[kStringCount] = {"Low E", "A", "D", "G", "B", "High E"};
constexpr const char* kNoteNames[12] = {"C", "Db", "D", "Eb", "E", "F",
                                        "Gb", "G", "Ab", "A", "Bb", "B"};
constexpr int kMustangFrets = 17;

constexpr ImGuiTableFlags kTable = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit |
                                   ImGuiTableFlags_PadOuterX;

// held for as long as the mouse is down on it
bool HoldButton(const Controls& ui, const char* label, ImU32 tint = 0) {
    ui.Button(label, tint);
    return ImGui::IsItemActive();
}

// true on the frame it is pressed
bool PressButton(const Controls& ui, const char* label, ImU32 tint = 0) {
    ui.Button(label, tint);
    return ImGui::IsItemActivated();
}

void WarnText(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, color::kWarn);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// inputs that only last while a button is held; cleared when the Lab stops
// drawing, so nothing stays stuck down
void ReleaseHeldButtons(InstrumentInputs& in) {
    in.guitar.nav = {};
    in.drums.nav = {};
    in.keys.nav = {};
    in.pro_guitar.nav = {};
    in.guitar.strum_up = false;
    in.guitar.strum_down = false;
    in.keys.overdrive = false;
}

NavInputs DrawNav(const Controls& ui) {
    NavInputs nav;
    ui.Heading("Buttons", "Held while pressed");
    nav.start = HoldButton(ui, "Start");
    ImGui::SameLine();
    nav.back = HoldButton(ui, "Back");
    ImGui::SameLine();
    nav.a = HoldButton(ui, "A", color::kFretGreen);
    ImGui::SameLine();
    nav.b = HoldButton(ui, "B", color::kFretRed);
    ImGui::SameLine();
    nav.x = HoldButton(ui, "X", color::kFretBlue);
    ImGui::SameLine();
    nav.y = HoldButton(ui, "Y", color::kFretYellow);
    ImGui::SameLine();
    nav.dpad_up = HoldButton(ui, "Up");
    ImGui::SameLine();
    nav.dpad_down = HoldButton(ui, "Down");
    ImGui::SameLine();
    nav.dpad_left = HoldButton(ui, "Left");
    ImGui::SameLine();
    nav.dpad_right = HoldButton(ui, "Right");
    return nav;
}

void DrawGuitar(const Controls& ui, GuitarInputs& g) {
    ui.Heading("Frets", "Click to hold or release");
    for (int f = 0; f < kFretCount; f++) {
        if (f > 0) ImGui::SameLine();
        ui.Toggle(kFretNames[f], &g.frets[f], kFretColors[f]);
    }
    ImGui::SameLine();
    ui.Toggle("Solo frets", &g.solo);
    ui.Heading("Strum, whammy and tilt");
    g.strum_up = HoldButton(ui, "Strum up");
    ImGui::SameLine();
    g.strum_down = HoldButton(ui, "Strum down");
    ImGui::SameLine();
    bool tilted = g.tilt >= 1.0f;
    if (ui.Toggle("Tilt", &tilted)) g.tilt = tilted ? 1.0f : 0.0f;
    ui.Slider("Whammy", &g.whammy, 0.0f, 1.0f);
    int pickup = g.pickup;
    if (ui.Slider("Pickup switch", &pickup, 0, 255)) g.pickup = static_cast<uint8_t>(pickup);
}

void DrawDrums(const Controls& ui, uint8_t velocity) {
    auto& instrument = VirtualInstrument::FromSettings();
    for (int p = 0; p < kPadCount; p++) {
        if (p > 0) ImGui::SameLine();
        if (PressButton(ui, kPadNames[p], kPadColors[p])) {
            instrument.Pulse([p, velocity](InstrumentInputs& in) { in.drums.pads[p] = velocity; });
        }
    }
    for (int c = 0; c < kCymbalCount; c++) {
        if (c > 0) ImGui::SameLine();
        if (PressButton(ui, kCymbalNames[c], kCymbalColors[c])) {
            instrument.Pulse(
                [c, velocity](InstrumentInputs& in) { in.drums.cymbals[c] = velocity; });
        }
    }
    if (PressButton(ui, "Kick", color::kFretOrange)) {
        instrument.Pulse([](InstrumentInputs& in) { in.drums.kick1 = true; });
    }
    ImGui::SameLine();
    if (PressButton(ui, "Kick 2", color::kFretOrange)) {
        instrument.Pulse([](InstrumentInputs& in) { in.drums.kick2 = true; });
    }
}

void DrawKeys(const Controls& ui, KeysInputs& k, uint8_t velocity) {
    for (int key = 0; key < kKeyCount; key++) {
        int note = key % 12;
        // an octave a line, the last C after the second
        if (note != 0 || key == kKeyCount - 1) ImGui::SameLine(0, Px(4));
        char label[8];
        std::snprintf(label, sizeof(label), "%s%d", kNoteNames[note], key / 12 + 1);
        bool sharp = note == 1 || note == 3 || note == 6 || note == 8 || note == 10;
        bool held = k.keys[key] != 0;
        if (ui.PianoKey(label, held, sharp, 46)) k.keys[key] = held ? 0 : velocity;
    }
    if (ui.Button("Release all")) k.keys = {};
    ImGui::SameLine();
    k.overdrive = HoldButton(ui, "Overdrive");
}

void DrawProGuitar(const Controls& ui, ProGuitarInputs& g, InstrumentKind kind, uint8_t velocity) {
    auto& instrument = VirtualInstrument::FromSettings();
    const int max_fret = kind == InstrumentKind::kProGuitarMustang ? kMustangFrets : kMaxProFret;
    for (int s = 0; s < kStringCount; s++) {
        ImGui::PushID(s);
        int fret = g.frets[s];
        if (ui.Slider(kStringNames[s], &fret, 0, max_fret)) {
            g.frets[s] = static_cast<uint8_t>(fret);
        }
        ImGui::SameLine();
        if (PressButton(ui, "Pluck")) {
            instrument.Pulse(
                [s, velocity](InstrumentInputs& in) { in.pro_guitar.velocities[s] = velocity; });
        }
        ImGui::PopID();
    }
    if (PressButton(ui, "Strum all")) {
        instrument.Pulse([velocity](InstrumentInputs& in) { in.pro_guitar.velocities.fill(velocity); });
    }
    ui.Heading("5-fret colors", "Click to hold or release");
    for (int f = 0; f < kFretCount; f++) {
        if (f > 0) ImGui::SameLine();
        ui.Toggle(kFretNames[f], &g.colors[f], kFretColors[f]);
    }
    ImGui::SameLine();
    ui.Toggle("Solo", &g.solo);
}

std::string Hex(unsigned value, int digits) {
    char out[16];
    std::snprintf(out, sizeof(out), "%0*X", digits, value);
    return out;
}

// a stick's value as its 16 bits
std::string Hex16(int16_t v) { return Hex(static_cast<uint16_t>(v), 4); }

// what a line of fields is, in a column left of it
void FieldsLabel(const char* label) {
    const float left = ImGui::GetCursorPosX();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(left + Px(112));
}

void DrawCaps(const Controls& ui, const Caps360& caps) {
    FieldsLabel("Capabilities");
    ui.Fields({{"subtype", std::to_string(caps.sub_type)},
               {"flags", Hex(caps.flags, 4)},
               {"LX", Hex16(caps.gamepad.thumb_lx)},
               {"LY", Hex16(caps.gamepad.thumb_ly)},
               {"RX", Hex16(caps.gamepad.thumb_rx)}});
}

void DrawState(const Controls& ui, const Gamepad360& g) {
    FieldsLabel("Sending");
    ui.Fields({{"buttons", Hex(g.buttons, 4)},
               {"LT", Hex(g.left_trigger, 2)},
               {"RT", Hex(g.right_trigger, 2)},
               {"LX", Hex16(g.thumb_lx)},
               {"LY", Hex16(g.thumb_ly)},
               {"RX", Hex16(g.thumb_rx)},
               {"RY", Hex16(g.thumb_ry)}});
}

void DrawReport(const Controls& ui, InstrumentKind kind) {
    ui.Heading("What the game gets");
    DrawCaps(ui, CapsFor(kind));
    DrawState(ui, Encode(kind, VirtualInstrument::FromSettings().Current()));
}

// a raw report as rows of 16 hex bytes, each row led by its offset
void DrawHex(const Controls& ui, const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) {
        ImGui::TextDisabled("(no reports yet)");
        return;
    }
    char line[96];
    for (size_t row = 0; row < bytes.size(); row += 16) {
        int n = std::snprintf(line, sizeof(line), "%02zu:", row);
        for (size_t i = row; i < bytes.size() && i < row + 16; i++) {
            n += std::snprintf(line + n, sizeof(line) - n, " %02x", bytes[i]);
        }
        ui.Digits(line);
    }
}

// a MIDI message's three bytes
void DrawMessage(const Controls& ui, uint8_t status, uint8_t data1, uint8_t data2) {
    char bytes[16];
    std::snprintf(bytes, sizeof(bytes), "%02x %02x %02x", status, data1, data2);
    ui.Digits(bytes);
}

void DrawConnectedInstruments(const Controls& ui) {
    if (!REXCVAR_GET(hid_instruments)) {
        ImGui::TextWrapped("PlayStation, Wii and Xbox One Rock Band instruments are read when "
                           "the hid_instruments setting is on (Escape > Settings > "
                           "Advanced, Other console instruments). It takes a restart.");
        return;
    }
    if (!HidInstrumentsActive()) {
        ImGui::TextWrapped("hid_instruments is on but the HID reader isn't running: restart if "
                           "it was just turned on, otherwise the log says why it didn't start.");
        return;
    }

    for (const auto& wrong : HidInstrumentsOnOtherDrivers()) {
        WarnText(WrongDriverMessage(wrong).c_str());
        ImGui::Spacing();
    }

    const auto statuses = HidInstrumentStatuses();
    if (statuses.empty()) {
        ImGui::TextWrapped("No instruments found. Plug in a dongle, or connect an Xbox One "
                           "instrument; it shows up within a second or so. Xbox One "
                           "instruments need GameInput 3 (the log says if it's missing).");
    }
    for (const auto& status : statuses) {
        char header[160];
        std::snprintf(header, sizeof(header), "%s (%04X:%04X)##%llx", status.name.c_str(),
                      status.vendor, status.product,
                      static_cast<unsigned long long>(status.id));
        if (!ImGui::CollapsingHeader(header, ImGuiTreeNodeFlags_DefaultOpen)) continue;

        ImGui::PushID(header);
        ImGui::Text("Reads as %s, release %04X, %llu reports",
                    HidInstrumentTypeLabel(status.instrument), status.release,
                    static_cast<unsigned long long>(status.report_count));
        ImGui::TextDisabled("Last report");
        DrawHex(ui, status.last_report);
        DrawCaps(ui, HidInstrumentCaps(status.instrument));
        DrawState(ui, status.state);
        if (status.capturing) {
            ImGui::TextUnformatted("Capturing...");
        } else if (ui.Button("Save a 5 second capture")) {
            StartHidCapture(status.id, std::chrono::seconds(5));
        }
        ImGui::PopID();
        ImGui::Spacing();
    }

    ui.Heading("Captures");
    const std::string message = LastHidCaptureMessage();
    if (!message.empty()) ImGui::TextWrapped("%s", message.c_str());
    ImGui::TextWrapped("A capture records the raw reports while you play whatever misbehaves, "
                       "into the logs folder next to the executable. Send it along with what "
                       "went wrong.");
}

void DrawMidiDrums(const Controls& ui) {
    if (!REXCVAR_GET(midi_drums)) {
        ImGui::TextWrapped("MIDI drum kits are read when the midi_drums setting is on (Escape > "
                           "Settings > Controllers, MIDI drum kit). It takes a restart.");
        return;
    }
    const MidiDrumsStatus status = GetMidiDrumsStatus();
    if (!status.running) {
        ImGui::TextWrapped("midi_drums is on but MIDI input isn't running: restart if it was "
                           "just turned on, otherwise the log says why it didn't start.");
        return;
    }

    if (!status.port.empty()) {
        ImGui::Text("Playing %s", status.port.c_str());
    } else {
        const std::string& wanted = REXCVAR_GET(midi_drums_device);
        ImGui::Text("Waiting for %s", wanted.empty() ? "a MIDI input" : wanted.c_str());
    }
    ui.Heading("MIDI inputs");
    if (status.ports.empty()) ImGui::TextUnformatted("(none found)");
    for (const auto& port : status.ports) ImGui::BulletText("%s", port.c_str());

    ui.Heading("Last notes", "Newest first");
    if (status.recent.empty()) {
        ImGui::TextUnformatted("(nothing yet; hit a pad)");
    } else if (ImGui::BeginTable("notes", 3, kTable)) {
        ImGui::TableSetupColumn("Note");
        ImGui::TableSetupColumn("Velocity");
        ImGui::TableSetupColumn("Plays", ImGuiTableColumnFlags_WidthStretch);
        ui.TableHeader();
        for (auto it = status.recent.rbegin(); it != status.recent.rend(); ++it) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%u", it->note);
            ImGui::TableNextColumn();
            ImGui::Text("%u", it->velocity);
            ImGui::TableNextColumn();
            if (it->part == midi_drums::Part::kNone) {
                ImGui::TextDisabled("not mapped");
            } else if (it->velocity < status.min_velocity) {
                ImGui::TextDisabled("%s, too quiet", midi_drums::PartName(it->part));
            } else if (it->combo) {
                ImGui::Text("%s, completing the %s combo", midi_drums::PartName(it->part),
                            it->combo);
            } else {
                ImGui::TextUnformatted(midi_drums::PartName(it->part));
            }
        }
        ImGui::EndTable();
    }
    ImGui::TextWrapped("To change what a note plays, set midi_drums_notes (Escape > Settings), e.g. "
                       "44=Kick,40=Snare. It takes a restart.");
}

void DrawMidiKeys(const Controls& ui) {
    if (!REXCVAR_GET(midi_keys)) {
        ImGui::TextWrapped("MIDI keyboards are read when the midi_keys setting is on (Escape > "
                           "Settings > Controllers, MIDI keyboard). It takes a restart.");
        return;
    }
    const MidiKeysStatus status = GetMidiKeysStatus();
    if (!status.running) {
        ImGui::TextWrapped("midi_keys is on but MIDI input isn't running: restart if it was "
                           "just turned on, otherwise the log says why it didn't start.");
        return;
    }

    if (!status.port.empty()) {
        ImGui::Text("Playing %s", status.port.c_str());
    } else {
        const std::string& wanted = REXCVAR_GET(midi_keys_device);
        ImGui::Text("Waiting for %s", wanted.empty() ? "a MIDI input" : wanted.c_str());
    }
    ui.Heading("MIDI inputs");
    if (status.ports.empty()) ImGui::TextUnformatted("(none found)");
    for (const auto& port : status.ports) ImGui::BulletText("%s", port.c_str());

    ui.Heading("Keyboard");
    ImGui::Text("Lowest C: note %u (%s)", status.base_note,
                midi_keys::NoteName(status.base_note).c_str());
    ImGui::Text("Now: %s", status.mode == midi_keys::Mode::kPlaying
                               ? "in a song, every key plays"
                               : "menus, the lowest octave is buttons");
    ui.Heading("Last messages", "Newest first");
    if (status.recent.empty()) {
        ImGui::TextUnformatted("(nothing yet; play a key)");
    } else if (ImGui::BeginTable("events", 3, kTable)) {
        ImGui::TableSetupColumn("Message");
        ImGui::TableSetupColumn("Note");
        ImGui::TableSetupColumn("Does", ImGuiTableColumnFlags_WidthStretch);
        ui.TableHeader();
        for (auto it = status.recent.rbegin(); it != status.recent.rend(); ++it) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            // the pause chord, which no message fires, has no bytes
            if (it->message[0] == 0) {
                ImGui::TextDisabled("(held)");
            } else {
                DrawMessage(ui, it->message[0], it->message[1], it->message[2]);
            }
            ImGui::TableNextColumn();
            if (const auto note = midi_keys::NoteOf(it->message)) {
                ImGui::Text("%d (%s)", *note, midi_keys::NoteName(*note).c_str());
            }
            ImGui::TableNextColumn();
            if (it->what == "outside the 25 keys" || it->what == "unused in menus") {
                ImGui::TextDisabled("%s", it->what.c_str());
            } else {
                ImGui::TextUnformatted(it->what.c_str());
            }
        }
        ImGui::EndTable();
    }
    ImGui::TextWrapped("To set the lowest C, press your keyboard's lowest C, read its note here "
                       "and set midi_keys_base_note to it (Escape > Settings > "
                       "Controllers, Keyboard lowest C). It takes at once.");
}

void DrawMidiGuitar(const Controls& ui) {
    if (!REXCVAR_GET(midi_guitar)) {
        ImGui::TextWrapped("MIDI guitars (experimental) are read when the midi_guitar setting is on "
                           "(Escape > Settings > Controllers, MIDI guitar). It takes a restart.");
        return;
    }
    const MidiGuitarStatus status = GetMidiGuitarStatus();
    if (!status.running) {
        ImGui::TextWrapped("midi_guitar is on but MIDI input isn't running: restart if it was "
                           "just turned on, otherwise the log says why it didn't start.");
        return;
    }

    if (!status.port.empty()) {
        ImGui::Text("Playing %s", status.port.c_str());
    } else {
        const std::string& wanted = REXCVAR_GET(midi_guitar_device);
        ImGui::Text("Waiting for %s", wanted.empty() ? "a MIDI input" : wanted.c_str());
    }
    if (const std::string& pedal = REXCVAR_GET(midi_guitar_overdrive_device); !pedal.empty()) {
        if (!status.pedal_port.empty()) {
            ImGui::Text("Pedal from %s", status.pedal_port.c_str());
        } else {
            ImGui::Text("Waiting for the pedal's %s (another band3 MIDI device may hold it)",
                        pedal.c_str());
        }
    }
    ui.Heading("MIDI inputs");
    if (status.ports.empty()) ImGui::TextUnformatted("(none found)");
    for (const auto& port : status.ports) ImGui::BulletText("%s", port.c_str());

    ui.Heading("Strings");
    if (status.bad_channels) {
        ImGui::TextWrapped("midi_guitar_channels isn't six channels, so the default (6 5 4 3 2 1) "
                           "plays.");
    }
    if (status.bad_tuning) {
        ImGui::TextWrapped("midi_guitar_tuning isn't six notes, so standard tuning plays.");
    }
    ImGui::Text("Now: %s", status.mode == midi_guitar::Mode::kPlaying
                               ? "in a song, every string plays"
                               : "menus, open strings are buttons");
    if (ImGui::BeginTable("strings", 5, kTable)) {
        ImGui::TableSetupColumn("String");
        ImGui::TableSetupColumn("Channel");
        ImGui::TableSetupColumn("Open");
        ImGui::TableSetupColumn("Fret");
        ImGui::TableSetupColumn("Velocity", ImGuiTableColumnFlags_WidthStretch);
        ui.TableHeader();
        // high E on top, as tablature has it
        for (int s = kStringCount - 1; s >= 0; s--) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(midi_guitar::StringName(s));
            ImGui::TableNextColumn();
            const uint8_t channel = status.settings.channels[s];
            if (channel == midi_guitar::kNoChannel) {
                ImGui::TextDisabled("none");
            } else {
                ImGui::Text("%u", channel + 1);
            }
            ImGui::TableNextColumn();
            const uint8_t open = status.settings.open_notes[s];
            ImGui::Text("%u (%s)", open, midi_keys::NoteName(open).c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%u", status.frets[s]);
            ImGui::TableNextColumn();
            if (status.velocities[s] == 0) {
                ImGui::TextDisabled("silent");
            } else {
                ImGui::Text("%u", status.velocities[s]);
            }
        }
        ImGui::EndTable();
    }
    ImGui::Text("Overdrive pedal (controller %u): %s", status.settings.overdrive_cc,
                status.pedal ? "down" : "up");

    ui.Heading("Last messages", "Newest first");
    if (status.recent.empty()) {
        ImGui::TextUnformatted("(nothing yet; play a string)");
    } else if (ImGui::BeginTable("events", 3, kTable)) {
        ImGui::TableSetupColumn("Message");
        ImGui::TableSetupColumn("Note");
        ImGui::TableSetupColumn("Does", ImGuiTableColumnFlags_WidthStretch);
        ui.TableHeader();
        for (auto it = status.recent.rbegin(); it != status.recent.rend(); ++it) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            DrawMessage(ui, it->message[0], it->message[1], it->message[2]);
            ImGui::TableNextColumn();
            if (const auto note = midi_keys::NoteOf(it->message)) {
                ImGui::Text("ch %d, %d (%s)", (it->message[0] & 0x0F) + 1, *note,
                            midi_keys::NoteName(*note).c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(it->what.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::TextWrapped("Set the pickup to mono mode, one channel per string. If notes land on the "
                       "wrong strings, set midi_guitar_channels; if frets are off, "
                       "midi_guitar_tuning (Escape > Settings > Controllers). Both take at once.");
}

// the JoypadTypes whose pro data RB3 reads (UsbMidiGuitar::Poll and
// UsbMidiKeyboard::Poll, for the Xbox types)
bool GameReadsProData(uint32_t game_type) {
    return game_type == 30 || game_type == 31 || game_type == 32 || game_type == 34;
}

void DrawProInstruments(const Controls& ui) {
    if (!ProPadsPolled()) {
        ImGui::TextWrapped("The game hasn't polled its controllers yet; this fills in once it's "
                           "running.");
        return;
    }
    ImGui::TextWrapped("RB3 reads Pro Keys and Pro Guitar from 16 bytes per player, which band3 "
                       "writes for keytars and pro guitars. The game only reads them for a "
                       "player it sees as one of those, so check that column first.");

    const auto pads = ProPadStatuses();
    if (ImGui::BeginTable("pro", 4, kTable)) {
        ImGui::TableSetupColumn("Player");
        ImGui::TableSetupColumn("Instrument");
        ImGui::TableSetupColumn("Game sees");
        ImGui::TableSetupColumn("Bytes band3 wrote", ImGuiTableColumnFlags_WidthStretch);
        ui.TableHeader();
        for (int pad = 0; pad < kProPads; pad++) {
            const ProPadStatus& s = pads[pad];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", pad + 1);

            ImGui::TableNextColumn();
            if (!s.connected) {
                ImGui::TextDisabled("none");
            } else if (s.subtype == kSubtypeKeytar) {
                ImGui::TextUnformatted("keytar");
            } else if (s.subtype == kSubtypeProGuitar) {
                ImGui::TextUnformatted("pro guitar");
            } else {
                ImGui::Text("subtype %u", s.subtype);
            }

            ImGui::TableNextColumn();
            if (const char* name = JoypadTypeName(s.game_type)) {
                ImGui::Text("%s (%u)", name, s.game_type);
            } else {
                ImGui::Text("type %u", s.game_type);
            }

            ImGui::TableNextColumn();
            if (!s.writing) {
                ImGui::TextDisabled("not written");
                continue;
            }
            char hex[64];
            int n = 0;
            for (uint8_t b : s.data) n += std::snprintf(hex + n, sizeof(hex) - n, "%02x ", b);
            ui.Digits(hex);
            if (!GameReadsProData(s.game_type)) {
                WarnText("the game doesn't read these for this type");
            }
        }
        ImGui::EndTable();
    }
    ImGui::TextWrapped("Bytes 0-9 are the instrument's triggers and sticks. If the game sees the "
                       "right type and the keys or frets are still wrong, send these bytes "
                       "along with what you pressed.");
}

void DrawUsbMics(const Controls& ui) {
    if (!REXCVAR_GET(usb_mics)) {
        ImGui::TextWrapped("Microphones are used when the usb_mics setting is on (Escape > "
                           "Settings > Advanced, PC microphones). It takes a restart.");
        return;
    }
    const audio::UsbMicStatus status = audio::GetUsbMicStatus();
    if (!status.running) {
        ImGui::TextWrapped("usb_mics is on but recording isn't running: restart if it was just "
                           "turned on, otherwise the log says why it didn't start.");
        return;
    }
    if (status.test_tone > 0) {
        ImGui::Text("Singing a %d Hz test tone into mic slot 1", status.test_tone);
    }

    if (ImGui::BeginTable("mics", 6, kTable)) {
        ImGui::TableSetupColumn("Slot");
        ImGui::TableSetupColumn("Recording", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Game thread");
        ImGui::TableSetupColumn("Connected");
        ImGui::TableSetupColumn("Audio fed");
        ImGui::TableSetupColumn("Gain");
        ui.TableHeader();
        for (int i = 0; i < audio::usb_mic::kSlots; i++) {
            const audio::UsbMicSlotStatus& s = status.slots[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", i + 1);
            ImGui::TableNextColumn();
            if (s.device.empty()) {
                ImGui::TextDisabled("nothing");
            } else {
                ImGui::TextUnformatted(s.device.c_str());
            }
            ImGui::TableNextColumn();
            if (s.thread) {
                ImGui::TextUnformatted("running");
            } else {
                ImGui::TextDisabled("not started");
            }
            ImGui::TableNextColumn();
            if (s.connected) {
                ImGui::TextUnformatted("yes");
            } else if (s.refusals > 0) {
                ImGui::Text("waiting (%llu tries)", static_cast<unsigned long long>(s.refusals));
            } else {
                ImGui::TextDisabled("no");
            }
            ImGui::TableNextColumn();
            // 16-bit samples
            ImGui::Text("%.1f s", static_cast<double>(s.bytes_fed) /
                                      (audio::usb_mic::kSampleRate * 2));
            ImGui::TableNextColumn();
            if (s.connected) {
                ImGui::Text("%+.1f dB", 20.0 * std::log10(s.gain));
            } else {
                ImGui::TextDisabled("-");
            }
        }
        ImGui::EndTable();
    }

    ui.Heading("Recording devices");
    if (status.test_tone > 0) {
        ImGui::TextUnformatted("(not listed while the test tone plays)");
    } else if (status.devices.empty()) {
        ImGui::TextUnformatted("(none found)");
    }
    for (const auto& device : status.devices) ImGui::BulletText("%s", device.c_str());
    ImGui::TextWrapped("The game starts a thread for each slot along with its audio. Waiting "
                       "means the game hasn't set the slot up yet, which should happen by the "
                       "time vocals are picked; audio fed then climbs while a song plays. "
                       "Gain is the game's mic gain applied to the audio: 0 dB in normal "
                       "play, lower during tambourine sections.");
}

void DrawMicMapping(const Controls& ui) {
    ui.Heading("Which mic each player sings through");
    const audio::MicMapping mapping = audio::GetMicMapping();
    if (!mapping.seen) {
        ImGui::TextWrapped("The game hasn't assigned its mics yet. It does when a mic connects "
                           "or disconnects, or players join.");
        return;
    }
    ImGui::Text("Mics the game has:");
    if (mapping.mics.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("none");
    }
    for (const audio::MicMappingMic& mic : mapping.mics) {
        ImGui::SameLine();
        ImGui::Text(mic.locked ? "%d (held)" : "%d (free)", mic.id);
    }

    if (ImGui::BeginTable("mic_players", 3, kTable)) {
        ImGui::TableSetupColumn("Player");
        ImGui::TableSetupColumn("Sings through");
        ImGui::TableSetupColumn("Asked for", ImGuiTableColumnFlags_WidthStretch);
        ui.TableHeader();
        for (size_t i = 0; i < mapping.players.size(); i++) {
            const audio::MicMappingPlayer& p = mapping.players[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%zu", i + 1);
            ImGui::TableNextColumn();
            if (p.actual < 0) {
                ImGui::TextDisabled("no mic");
            } else {
                ImGui::Text("mic %d", p.actual);
            }
            ImGui::TableNextColumn();
            if (p.preferred < 0) {
                ImGui::TextDisabled("any");
            } else {
                ImGui::Text("mic %d", p.preferred);
            }
        }
        ImGui::EndTable();
    }
    ImGui::TextWrapped("These are the game's mic IDs. A mic that is connected and fed but held "
                       "by no player is one the game has but gives to nobody.");
}

void DrawMicrophones(const Controls& ui) {
    DrawUsbMics(ui);
    DrawMicMapping(ui);
}

void DrawLag(const Controls& ui) {
    if (!ProPadsPolled()) {
        ImGui::TextWrapped("The game hasn't polled its controllers yet; this fills in once it's "
                           "running.");
        return;
    }
    ImGui::TextWrapped("The extra lag, in ms, RB3 builds in for each player's controller type, "
                       "on top of calibration. band3's instruments reach the game as Xbox ones, "
                       "so they get the Xbox hardware's numbers unless joypad_lag (Escape > "
                       "Settings > Controllers, Controller delay) changes them, by the type number shown "
                       "here. The game sets these at startup.");

    const auto pads = ProPadStatuses();
    bool overridden = false;
    // the players across, since the situations' names are too long to be
    if (ImGui::BeginTable("lag", 1 + kProPads, kTable)) {
        ImGui::TableSetupColumn("Player");
        for (int pad = 0; pad < kProPads; pad++) {
            ImGui::TableSetupColumn(std::to_string(pad + 1).c_str(), ImGuiTableColumnFlags_WidthStretch);
        }
        ui.TableHeader();
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("Type");
        for (const ProPadStatus& s : pads) {
            ImGui::TableNextColumn();
            if (const char* name = JoypadTypeName(s.game_type)) {
                ImGui::TextWrapped("%s (%u)", name, s.game_type);
            } else {
                ImGui::Text("type %u", s.game_type);
            }
        }
        for (int c = 0; c < kLagContexts; c++) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(LagContextName(c));
            for (const ProPadStatus& s : pads) {
                ImGui::TableNextColumn();
                const auto lag = JoypadLagFor(s.game_type);
                if (!lag) {
                    ImGui::TextDisabled("-");
                } else if (lag->used[c] != lag->game[c]) {
                    overridden = true;
                    ImGui::PushStyleColor(ImGuiCol_Text, color::kChanged);
                    ImGui::Text("%.0f*", lag->used[c]);
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("joypad_lag; the game's is %.0f", lag->game[c]);
                    }
                } else {
                    ImGui::Text("%.0f", lag->used[c]);
                }
            }
        }
        ImGui::EndTable();
    }
    if (overridden) ImGui::TextDisabled("* set by joypad_lag");
}

// the Lab's pages, down its left side
constexpr const char* kPageNames[] = {"Virtual instrument", "Connected instruments", "MIDI drums",
                                      "MIDI keyboard",      "MIDI guitar",           "Pro instruments",
                                      "Microphones",        "Lag"};
constexpr int kPageCount = static_cast<int>(std::size(kPageNames));
constexpr int kVirtualPage = 0;

void DrawPage(const Controls& ui, int page) {
    switch (page) {
    case 1: DrawConnectedInstruments(ui); break;
    case 2: DrawMidiDrums(ui); break;
    case 3: DrawMidiKeys(ui); break;
    case 4: DrawMidiGuitar(ui); break;
    case 5: DrawProInstruments(ui); break;
    case 6: DrawMicrophones(ui); break;
    case 7: DrawLag(ui); break;
    default: break;
    }
}

}

InstrumentLabDialog::InstrumentLabDialog(rex::ui::ImGuiDrawer* imgui_drawer, SkinGetter skin)
    : rex::ui::ImGuiDialog(imgui_drawer), skin_(std::move(skin)) {}

// in the pause menu's and Settings' look (src/Launcher/ui), scaled with the
// window as they are, over the SDK's style for the length of the Lab
void InstrumentLabDialog::OnDraw(ImGuiIO& io) {
    // the Lab's buttons are held only while its Virtual instrument page shows: let
    // go of them once when it stops showing, and otherwise leave the instrument
    // to whatever else plays it (the test harness)
    bool virtual_page = false;
    if (visible_) {
        ImGuiStyle& style = ImGui::GetStyle();
        const ImGuiStyle sdk_style = style;
        launcher::SetScale(launcher::ScaleFor(io.DisplaySize));
        ui::SetLook(ui::LookFromSetting(REXCVAR_GET(launcher_style)));
        launcher::ApplyStyle(style, launcher::Scale());
        ui::ApplyThemeStyle(style);
        ui::PushThemeFont(ui::kPlain(ui::text::kBody));
        virtual_page = DrawLab(io, skin_());
        ImGui::PopFont();
        style = sdk_style;
    }
    if (showing_virtual_ && !virtual_page) {
        auto& instrument = VirtualInstrument::FromSettings();
        InstrumentInputs held = instrument.Held();
        ReleaseHeldButtons(held);
        instrument.SetHeld(held);
    }
    showing_virtual_ = virtual_page;
}

bool InstrumentLabDialog::DrawLab(const ImGuiIO& io, const ui::Skin& skin) {
    // placed and sized for the game's window, again when that changes size
    const ImGuiCond place = scale_ == launcher::Scale() ? ImGuiCond_FirstUseEver : ImGuiCond_Always;
    scale_ = launcher::Scale();
    const ImVec2 size(std::min(Px(1100), io.DisplaySize.x), std::min(Px(650), io.DisplaySize.y));
    ImGui::SetNextWindowPos(ImVec2(std::round((io.DisplaySize.x - size.x) * 0.5f),
                                   std::round((io.DisplaySize.y - size.y) * 0.5f)),
                            place);
    ImGui::SetNextWindowSize(size, place);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(Px(820), size.x), std::min(Px(440), size.y)),
                                        io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(30), Px(24)));
    // the frame is the theme's panel, dragged by any empty part of it. No
    // navigation: the controllers and the keyboard are the game's meanwhile.
    const bool drawn = ImGui::Begin("Instrument Lab", nullptr,
                                    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                                        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    // End pairs with every Begin, whatever Begin returns
    if (!drawn) {
        ImGui::End();
        return false;
    }

    const ImVec2 min = ImGui::GetWindowPos();
    const ImVec2 max(min.x + ImGui::GetWindowSize().x, min.y + ImGui::GetWindowSize().y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ui::DrawPanel(dl, min, max, skin);
    // the corner it's resized by, inside the frame's ornament
    for (const float reach : {6.0f, 12.0f}) {
        dl->AddLine(ImVec2(max.x - Px(22), max.y - Px(22) - Px(reach)),
                    ImVec2(max.x - Px(22) - Px(reach), max.y - Px(22)), color::kMuted, Px(2));
    }
    DrawHeader(dl, min, max, skin);

    const float body_top = Px(82);
    const float list_width = DrawPageList(dl, ImVec2(min.x + Px(24), min.y + body_top), skin);
    ImGui::SetCursorPos(ImVec2(Px(24) + list_width + Px(20), body_top));
    // each page keeps its own place when scrolled
    ImGui::PushID(page_);
    if (ImGui::BeginChild("page", ImGui::GetContentRegionAvail(), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav)) {
        const Controls ui(skin);
        if (page_ == kVirtualPage) {
            InstrumentInputs in = VirtualInstrument::FromSettings().Held();
            DrawVirtualInstrument(ui, in);
            VirtualInstrument::FromSettings().SetHeld(in);
        } else {
            DrawPage(ui, page_);
        }
    }
    ImGui::EndChild();
    ImGui::PopID();
    ImGui::End();
    return page_ == kVirtualPage;
}

void InstrumentLabDialog::DrawHeader(ImDrawList* dl, ImVec2 min, ImVec2 max, const ui::Skin& skin) {
    ui::PaintText(dl, ImVec2(min.x + Px(38), min.y + Px(24)), ui::kCaps(38),
                  ui::SimpleLook() ? color::kFlatTitle : color::kText, "Instrument Lab");
    ui::DrawRule(dl, ImVec2(min.x + Px(24), min.y + Px(66)), ImVec2(max.x - Px(24), min.y + Px(70)), skin);

    // the key that closes it, which a click does too
    std::string key = rex::cvar::GetFlagByName("bind_instrument_lab");
    if (key.empty()) key = "X";
    const ui::TextStyle style = ui::kCaps(ui::text::kHelp);
    const float key_height = Px(22);
    const float width = std::max(key_height, ui::TextWidth(ui::kCaps(ui::text::kKey), key) + Px(12)) +
                        Px(10) + ui::TextWidth(style, "Close");
    const ImVec2 at(max.x - Px(38) - width, min.y + Px(32));
    ImGui::SetCursorScreenPos(ImVec2(at.x - Px(8), at.y - Px(6)));
    if (ImGui::InvisibleButton("close", ImVec2(width + Px(16), key_height + Px(12)))) visible_ = false;
    const ImU32 ink = ImGui::IsItemHovered() ? color::kYellow : color::kText;
    const float key_width = ui::DrawKeyCap(dl, at, key, key_height);
    ui::PaintText(dl, ImVec2(at.x + key_width + Px(10), at.y + (key_height - Px(ui::text::kHelp)) * 0.5f),
                  style, ink, "Close");
}

float InstrumentLabDialog::DrawPageList(ImDrawList* dl, ImVec2 at, const ui::Skin& skin) {
    const ui::TextStyle style = ui::kCaps(20);
    const float height = Px(36), pad = Px(14);
    float width = 0;
    for (const char* name : kPageNames) width = std::max(width, ui::TextWidth(style, name) + pad * 2);
    for (int i = 0; i < kPageCount; i++) {
        const ImVec2 imin(at.x, at.y + height * float(i));
        ImGui::SetCursorScreenPos(imin);
        if (ImGui::InvisibleButton(kPageNames[i], ImVec2(width, height))) page_ = i;
        if (ImGui::IsItemHovered() && i != page_) {
            ui::DrawHighlight(dl, imin, ImVec2(imin.x + width, imin.y + height), skin, Px(4), 0.28f);
        }
    }
    // the bar glides in the list's own space, so dragging the window carries it along
    ui::Rect bar = glide_.Follow({0, float(page_) * height, width, float(page_ + 1) * height}, ImGui::GetTime());
    bar = {at.x + bar.x0, at.y + bar.y0, at.x + bar.x1, at.y + bar.y1};
    ui::DrawHighlight(dl, ui::RectMin(bar), ui::RectMax(bar), skin, Px(4));
    for (int i = 0; i < kPageCount; i++) {
        const ImVec2 imin(at.x, at.y + height * float(i)), imax(at.x + width, imin.y + height);
        ui::SplitByBar(dl, imin, imax, bar, [&](bool lit) {
            ui::PaintText(dl, ImVec2(imin.x + pad, imin.y + (height - Px(style.size)) * 0.5f), style,
                          lit ? color::kOnYellow : color::kText, kPageNames[i]);
        });
    }
    return width;
}

void InstrumentLabDialog::DrawVirtualInstrument(const Controls& ui, InstrumentInputs& in) {
    auto& instrument = VirtualInstrument::FromSettings();

    const bool connected = REXCVAR_GET(virtual_instrument);
    if (ui.Row("connected",
               {.label = "Connected", .value = connected ? "On" : "Off", .on = connected, .value_caps = true},
               false)) {
        rex::cvar::SetFlagByName("virtual_instrument", connected ? "false" : "true");
    }
    // both go round, so either arrow reaches them all
    const int player = REXCVAR_GET(virtual_instrument_player);
    const std::string player_name = std::to_string(player);
    if (const int step = ui.Row("player", {.label = "Player", .value = player_name}, true)) {
        rex::cvar::SetFlagByName("virtual_instrument_player", std::to_string((player - 1 + step + 4) % 4 + 1));
    }
    const InstrumentKind kind = instrument.kind();
    if (const int step = ui.Row("instrument", {.label = "Instrument", .value = InstrumentKindLabel(kind)}, true)) {
        const int count = static_cast<int>(std::size(kInstrumentKinds));
        const int at = static_cast<int>(std::ranges::find(kInstrumentKinds, kind) - std::begin(kInstrumentKinds));
        instrument.SetKind(kInstrumentKinds[(at + step + count) % count]);
    }
    ImGui::Dummy(ImVec2(0, 0));
    ImGui::TextDisabled("%s", connected ? "Changing the instrument or player unplugs it for a moment."
                                        : "Not connected; turn Connected on to plug it in.");

    const NavInputs nav = DrawNav(ui);

    switch (kind) {
    case InstrumentKind::kGuitar: break;
    case InstrumentKind::kDrums: ui.Heading("Hits"); break;
    case InstrumentKind::kKeys: ui.Heading("Keys", "Click to hold or release"); break;
    case InstrumentKind::kProGuitarMustang:
    case InstrumentKind::kProGuitarSquier:
        ui.Heading("Strings", "Fret held on each (0 = open), then pluck");
        break;
    }
    if (kind != InstrumentKind::kGuitar) ui.Slider("Velocity", &velocity_, 1, 127);
    const auto velocity = static_cast<uint8_t>(velocity_);

    switch (kind) {
    case InstrumentKind::kGuitar:
        in.guitar.nav = nav;
        DrawGuitar(ui, in.guitar);
        break;
    case InstrumentKind::kDrums:
        in.drums.nav = nav;
        DrawDrums(ui, velocity);
        break;
    case InstrumentKind::kKeys:
        in.keys.nav = nav;
        DrawKeys(ui, in.keys, velocity);
        break;
    case InstrumentKind::kProGuitarMustang:
    case InstrumentKind::kProGuitarSquier:
        in.pro_guitar.nav = nav;
        DrawProGuitar(ui, in.pro_guitar, kind, velocity);
        break;
    }

    DrawReport(ui, kind);
}

}
