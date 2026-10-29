#include "midi_guitar.h"
#include <algorithm>
#include <cctype>
#include <utility>

namespace band3::input::midi_guitar {

namespace {

using namespace std::chrono_literals;

// a note shorter than a game read isn't lost (RB3 reads about once a frame)
constexpr auto kMinSound = 30ms;
// a menu button's tap: RB3's menus look once a frame, which a minimized game
// draws about 30 times a second (midi_keys.cpp)
constexpr auto kButtonTap = 100ms;
// open strings this close together, and this many of them, are a strum
constexpr auto kStrumWindow = 40ms;
constexpr size_t kStrumStrings = 4;
// how long a strum's last strings may still come in after it fired
constexpr auto kStrumTail = 150ms;
// how far the pedal goes to count as down
constexpr uint8_t kPedalDown = 64;

constexpr const char* kStringNames[kStringCount] = {"low E", "A", "D", "G", "B", "high E"};

std::vector<std::string_view> Tokens(std::string_view text) {
    std::vector<std::string_view> tokens;
    size_t i = 0;
    auto separator = [](char c) { return c == ' ' || c == ',' || c == '\t'; };
    while (i < text.size()) {
        while (i < text.size() && separator(text[i])) i++;
        const size_t start = i;
        while (i < text.size() && !separator(text[i])) i++;
        if (i > start) tokens.push_back(text.substr(start, i - start));
    }
    return tokens;
}

std::optional<int> Number(std::string_view text) {
    if (text.empty() || text.size() > 3) return std::nullopt;
    int n = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        n = n * 10 + (c - '0');
    }
    return n;
}

}

const char* StringName(int string) {
    return string >= 0 && string < kStringCount ? kStringNames[string] : "?";
}

Guitar::Guitar(const Settings& settings) : settings_(settings) {}

void Guitar::SetSettings(const Settings& settings) {
    if (settings.channels != settings_.channels || settings.open_notes != settings_.open_notes) {
        for (String& s : strings_) {
            s.meaning = Meaning::kNone;
            s.held = false;
            s.velocity = 0;
        }
        plucks_.clear();
    }
    settings_ = settings;
}

std::optional<int> Guitar::StringOf(uint8_t channel) const {
    for (int s = 0; s < kStringCount; s++) {
        if (settings_.channels[s] == channel) return s;
    }
    return std::nullopt;
}

// lets the plucks that waited out the strum window press their buttons
void Guitar::Resolve(Clock::time_point now) {
    if (plucks_.empty() || now < window_start_ + kStrumWindow) return;
    // the open strings' buttons, low E first
    static constexpr int kButtons[kStringCount] = {kDown, kUp, kLeft, kRight, kB, kA};
    static constexpr const char* kButtonNames[kStringCount] = {"Down", "Up", "Left",
                                                               "Right", "B", "A"};
    for (const Pluck& pluck : plucks_) {
        button_until_[kButtons[pluck.string]] = now + kButtonTap;
        timed_events_.push_back({pluck.message, kButtonNames[pluck.string]});
    }
    plucks_.clear();
}

std::optional<Event> Guitar::Receive(std::span<const uint8_t> message, Clock::time_point now,
                                     Mode mode) {
    Resolve(now);
    if (message.size() < 3) return std::nullopt;
    Event event;
    std::copy_n(message.begin(), event.message.size(), event.message.begin());
    const uint8_t type = message[0] & 0xF0;
    const uint8_t channel = message[0] & 0x0F;
    const uint8_t data1 = message[1] & 0x7F;
    const uint8_t data2 = message[2] & 0x7F;

    switch (type) {
    case 0x80:
    case 0x90: {
        // velocity 0 is a note-off
        const bool on = type == 0x90 && data2 > 0;
        const std::optional<int> string = StringOf(channel);
        if (!string) {
            if (!on) return std::nullopt;
            event.what = "channel " + std::to_string(channel + 1) + " plays no string";
            return event;
        }
        String& s = strings_[*string];
        if (!on) {
            // a note-off for a note the string has since moved on from does nothing
            if (s.held && s.note == data1) s.held = false;
            return std::nullopt;
        }
        const std::string name = StringName(*string);
        const int fret = data1 - settings_.open_notes[*string];
        if (fret < 0) {
            event.what = "below the " + name +
                         " string's open note (is the pickup sending a channel per string?)";
            return event;
        }
        if (fret > kMaxProFret) {
            event.what = "past fret " + std::to_string(kMaxProFret) + " on the " + name + " string";
            return event;
        }

        if (mode == Mode::kMenus) {
            // a menu note: the string stops sounding, if it was
            s.meaning = Meaning::kMenu;
            s.note = data1;
            s.held = true;
            s.velocity = 0;
            if (fret != 0) {
                event.what = "fretted: nothing in menus";
                return event;
            }
            if (now < strum_tail_until_) {
                event.what = "part of the strum";
                return event;
            }
            if (plucks_.empty()) window_start_ = now;
            const bool counted = std::ranges::any_of(
                plucks_, [&](const Pluck& p) { return p.string == *string; });
            if (!counted) plucks_.push_back({*string, event.message});
            if (plucks_.size() < kStrumStrings) return std::nullopt;
            plucks_.clear();
            button_until_[kStart] = now + kButtonTap;
            strum_tail_until_ = now + kStrumTail;
            event.what = "Start (strum)";
            return event;
        }

        // a strum is a change in the velocity RB3 reads, so one at the velocity
        // it last read is reported one off it
        uint8_t velocity = data2;
        if (velocity == s.reported) velocity = velocity > 1 ? velocity - 1 : velocity + 1;
        s.meaning = Meaning::kSounds;
        s.note = data1;
        s.fret = static_cast<uint8_t>(fret);
        s.velocity = velocity;
        s.held = true;
        s.last_on = now;
        event.what = fret == 0 ? name + " open" : name + ", fret " + std::to_string(fret);
        return event;
    }
    case 0xB0: {
        if (data1 != settings_.overdrive_cc) return std::nullopt;
        const bool down = settings_.invert_pedal ? data2 < kPedalDown : data2 >= kPedalDown;
        if (down == pedal_) return std::nullopt;
        pedal_ = down;
        event.what = down ? "overdrive pedal down" : "overdrive pedal up";
        return event;
    }
    default:
        // pitch bend among them: a bend never moves a fret
        return std::nullopt;
    }
}

ProGuitarInputs Guitar::State(Clock::time_point now, Mode mode) {
    Resolve(now);
    ProGuitarInputs in;
    for (int i = 0; i < kStringCount; i++) {
        String& s = strings_[i];
        uint8_t velocity = 0;
        if (s.meaning == Meaning::kSounds) {
            if (s.held || now < s.last_on + kMinSound) {
                velocity = s.velocity;
            } else {
                s.meaning = Meaning::kNone;
            }
        }
        // a string keeps its last fret once it's silent, as a real one does
        in.frets[i] = s.fret;
        in.velocities[i] = velocity;
        s.reported = velocity;
    }
    in.nav.dpad_down = now < button_until_[kDown];
    in.nav.dpad_up = now < button_until_[kUp];
    in.nav.dpad_left = now < button_until_[kLeft];
    in.nav.dpad_right = now < button_until_[kRight];
    in.nav.b = now < button_until_[kB];
    in.nav.a = now < button_until_[kA];
    in.nav.start = now < button_until_[kStart];
    // Back deploys overdrive; in menus it would go back
    if (pedal_ && mode == Mode::kPlaying) in.nav.back = true;
    return in;
}

std::vector<Event> Guitar::TakeTimedEvents() { return std::exchange(timed_events_, {}); }

std::optional<uint8_t> ParseNote(std::string_view text) {
    if (const auto number = Number(text)) {
        if (*number > 127) return std::nullopt;
        return static_cast<uint8_t>(*number);
    }
    if (text.empty()) return std::nullopt;
    // C D E F G A B, as semitones above C
    static constexpr int kLetters[7] = {9, 11, 0, 2, 4, 5, 7};  // A B C D E F G
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    if (letter < 'A' || letter > 'G') return std::nullopt;
    int semitone = kLetters[letter - 'A'];
    size_t i = 1;
    if (i < text.size() && (text[i] == '#' || text[i] == 'b')) {
        semitone += text[i] == '#' ? 1 : -1;
        i++;
    }
    bool negative = false;
    if (i < text.size() && text[i] == '-') {
        negative = true;
        i++;
    }
    const auto octave = Number(text.substr(i));
    if (!octave) return std::nullopt;
    const int note = ((negative ? -*octave : *octave) + 1) * 12 + semitone;
    if (note < 0 || note > 127) return std::nullopt;
    return static_cast<uint8_t>(note);
}

std::optional<std::array<uint8_t, kStringCount>> ParseChannels(std::string_view text) {
    const auto tokens = Tokens(text);
    if (tokens.size() != kStringCount) return std::nullopt;
    std::array<uint8_t, kStringCount> channels{};
    for (int s = 0; s < kStringCount; s++) {
        if (tokens[s] == "-") {
            channels[s] = kNoChannel;
            continue;
        }
        const auto n = Number(tokens[s]);
        if (!n || *n > 16) return std::nullopt;
        channels[s] = *n == 0 ? kNoChannel : static_cast<uint8_t>(*n - 1);
    }
    return channels;
}

std::optional<std::array<uint8_t, kStringCount>> ParseTuning(std::string_view text) {
    const auto tokens = Tokens(text);
    if (tokens.size() != kStringCount) return std::nullopt;
    std::array<uint8_t, kStringCount> notes{};
    for (int s = 0; s < kStringCount; s++) {
        const auto note = ParseNote(tokens[s]);
        if (!note) return std::nullopt;
        notes[s] = *note;
    }
    return notes;
}

}
