#include "ha_commands.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "http_request.h"

namespace band3::ha {

namespace {

// a payload bigger than this isn't read at all
constexpr size_t kMaxPayload = 1024;

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string_view Trim(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

bool SameText(std::string_view a, std::string_view b) { return Lower(a) == Lower(b); }

// what a shortname looks like: letters, digits and '_' (RB3's and customs')
bool LooksLikeShortname(std::string_view text) {
    if (text.empty()) return false;
    return std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || c == '-';
    });
}

std::string Quoted(std::string_view text) { return "\"" + std::string(text) + "\""; }

}  // namespace

const std::vector<VenueOption> kVenueOptions = {
    {"false", "Game's pick"}, {"arena", "Arena"},         {"big_club", "Big club"},
    {"small_club", "Small club"}, {"festival", "Festival"}, {"video", "Video venue"},
    {"theater", "Theater (imported)"}, {"rb1", "Rock Band 1 venue (imported)"},
    {"rb2", "Rock Band 2 venue (imported)"}, {"none", "None (black)"},
};

std::string CommandTopic(std::string_view id, std::string_view key) {
    return "band3/" + std::string(id) + "/" + std::string(key) + "/set";
}

std::string CommandFilter(std::string_view id) { return "band3/" + std::string(id) + "/+/set"; }

std::string VenueLabel(std::string_view value) {
    // forced_venue's "don't force" is any of these as the setting reads them
    if (value.empty() || SameText(value, "false")) return kVenueOptions.front().label;
    for (const VenueOption& option : kVenueOptions) {
        if (SameText(value, option.value)) return option.label;
    }
    return std::string(kCustomVenue);
}

std::optional<std::string> VenueValue(std::string_view label) {
    label = Trim(label);
    for (const VenueOption& option : kVenueOptions) {
        // the label as HA sends it, or the value itself (an automation's)
        if (SameText(label, option.label) || SameText(label, option.value)) return option.value;
    }
    return std::nullopt;
}

std::string OutcomeState(const Outcome& outcome) {
    return outcome.command + ": " + outcome.result;
}

std::string OutcomeAttributes(const Outcome& outcome) {
    return "{\"command\":" + http::JsonString(outcome.command) +
           ",\"payload\":" + http::JsonString(outcome.payload) +
           ",\"ok\":" + (outcome.ok ? "true" : "false") +
           ",\"result\":" + http::JsonString(outcome.result) + "}";
}

Parsed ParseCommand(std::string_view key, std::string_view payload) {
    using Kind = Command::Kind;
    const std::string_view text = Trim(payload);
    Parsed parsed;
    const auto press = [&](Kind kind) {
        if (SameText(text, "PRESS")) {
            parsed.command = Command{kind};
        } else {
            parsed.error = "expected PRESS";
        }
    };
    if (key == kPauseKey) {
        press(Kind::kPause);
    } else if (key == kResumeKey) {
        press(Kind::kResume);
    } else if (key == kQuitKey) {
        press(Kind::kQuit);
    } else if (key == kMuteKey) {
        if (SameText(text, "ON") || SameText(text, "OFF")) {
            parsed.command = Command{Kind::kMute};
            parsed.command->on = SameText(text, "ON");
        } else {
            parsed.error = "expected ON or OFF";
        }
    } else if (key == kVolumeKey) {
        const std::string number(text);
        char* end = nullptr;
        const double value = number.empty() ? 0.0 : std::strtod(number.c_str(), &end);
        if (number.empty() || end != number.c_str() + number.size() || !std::isfinite(value)) {
            parsed.error = "expected a number, 0-100";
        } else {
            parsed.command = Command{Kind::kVolume};
            parsed.command->number =
                static_cast<int>(std::lround(std::clamp(value, 0.0, 100.0)));
        }
    } else if (key == kVenueKey) {
        if (SameText(text, kCustomVenue)) {
            parsed.error = "set a custom venue in Settings";
        } else if (!VenueValue(text)) {
            parsed.error = "no venue called " + Quoted(text);
        } else {
            parsed.command = Command{Kind::kVenue};
            parsed.command->text = std::string(text);
        }
    } else if (key == kSongKey) {
        if (text.empty()) {
            parsed.error = "no song given";
        } else if (text.size() > kMaxText) {
            parsed.error = "too long";
        } else {
            parsed.command = Command{Kind::kSong};
            parsed.command->text = std::string(text);
        }
    } else {
        parsed.error = "not a command";
    }
    return parsed;
}

CommandHandler::CommandHandler(Config config, GameControl& game)
    : config_(std::move(config)), game_(game) {}

void CommandHandler::Receive(const std::string& topic, const std::string& payload, bool retain,
                             Clock::time_point now) {
    const std::string prefix = "band3/" + config_.id + "/";
    constexpr std::string_view kSuffix = "/set";
    if (!topic.starts_with(prefix) || !topic.ends_with(kSuffix) ||
        topic.size() <= prefix.size() + kSuffix.size()) {
        return;
    }
    const std::string key = topic.substr(prefix.size(), topic.size() - prefix.size() - kSuffix.size());
    const bool known = key == kPauseKey || key == kResumeKey || key == kSongKey ||
                       key == kVenueKey || key == kVolumeKey || key == kMuteKey ||
                       (key == kQuitKey && config_.quit);
    if (!known) {
        if (!unknown_said_ && config_.log) {
            config_.log("ignored a command for " + Quoted(key) + ", which isn't one band3 takes" +
                            (key == kQuitKey ? " (ha_commands_quit is off)" : ""),
                        true);
        }
        unknown_said_ = true;
        return;
    }
    // A retained message only comes as the broker replays it at subscribing:
    // a command left behind, perhaps long ago, never one sent now.
    if (retain) {
        if (!retained_said_[topic] && config_.log) {
            config_.log("ignored a retained command on " + topic +
                            " (commands are never retained: clear it on the broker)",
                        true);
        }
        retained_said_[topic] = true;
        return;
    }
    Outcome base;
    base.command = key;
    base.payload = payload.substr(0, Outcome::kShownPayload);
    if (payload.size() > kMaxPayload) {
        base.result = "too long";
        Finish(base);
        return;
    }
    const Parsed parsed = ParseCommand(key, payload);
    if (!parsed.command) {
        base.result = parsed.error;
        Finish(base);
        return;
    }
    Run(*parsed.command, base, now);
}

void CommandHandler::Run(const Command& command, const Outcome& base, Clock::time_point now) {
    using Kind = Command::Kind;
    Outcome outcome = base;
    const auto done = [&](bool ok, std::string result) {
        outcome.ok = ok;
        outcome.result = std::move(result);
        Finish(outcome);
    };
    // reported now, ended by Poll
    const auto wait = [&](bool pause, std::string result) {
        outcome.ok = true;
        outcome.result = std::move(result);
        pending_ = Pending{outcome, pause, now + kSettleLimit};
        if (config_.report) config_.report(outcome);
    };
    switch (command.kind) {
    case Kind::kPause:
        if (!game_.Gameplay()) return done(false, "no song playing");
        if (pending_ && pending_->pause) return done(true, "pausing");
        if (game_.Paused() && !pending_) return done(true, "already paused");
        game_.Pause();
        return wait(true, "pausing");

    case Kind::kResume:
        if (!game_.Gameplay()) return done(false, "no song playing");
        if (game_.PauseMenuOpen()) return done(false, "close band3's pause menu first");
        if (pending_ && !pending_->pause) return done(true, "resuming");
        // its Start may not have landed yet: one more now could be taken for it
        if (pending_ && pending_->pause) return done(false, "still pausing, try again");
        if (!game_.Paused()) return done(true, "not paused");
        game_.ResumeAny();
        return wait(false, "resuming");

    case Kind::kSong: {
        song_asked_ = command.text;
        std::string error;
        const std::string shortname = FindSong(command.text, error);
        if (shortname.empty()) return done(false, error);
        switch (game_.JumpTo(shortname)) {
        case GameControl::Jump::kJumped: return done(true, "picked " + shortname);
        case GameControl::Jump::kNotInLibrary: return done(false, "open the Music Library first");
        case GameControl::Jump::kUnknownSong:
            return done(false, "no song called " + Quoted(command.text));
        case GameControl::Jump::kBusy: return done(false, "the game is busy, try again");
        }
        return done(false, "the game is busy, try again");
    }

    case Kind::kVenue: {
        const std::optional<std::string> value = VenueValue(command.text);
        if (!value) return done(false, "no venue called " + Quoted(command.text));
        game_.SetSessionVenue(*value);
        const std::string label = VenueLabel(*value);
        return done(true, label + " from the next song");
    }

    case Kind::kVolume:
        game_.SetVolume(command.number);
        return done(true, std::to_string(command.number) + " %");

    case Kind::kMute:
        game_.SetMuted(command.on);
        return done(true, command.on ? "muted" : "unmuted");

    case Kind::kQuit:
        if (!game_.Quit()) return done(false, "not ready yet");
        return done(true, "quitting");
    }
}

void CommandHandler::Poll(Clock::time_point now) {
    if (!pending_) return;
    Outcome outcome = pending_->outcome;
    const bool paused = game_.Paused();
    const bool over = now >= pending_->until;
    if (pending_->pause) {
        if (paused) {
            outcome.ok = true;
            outcome.result = "done";
        } else if (!game_.Gameplay()) {
            outcome.ok = false;
            outcome.result = "no song playing";
        } else if (!game_.PauseBusy() || over) {
            outcome.ok = false;
            outcome.result = "nothing paused it";
        } else {
            return;
        }
    } else {
        if (!paused) {
            outcome.ok = true;
            outcome.result = "done";
        } else if (!game_.Gameplay()) {
            outcome.ok = false;
            outcome.result = "no song playing";
        } else if (!game_.PauseBusy() || over) {
            outcome.ok = false;
            outcome.result = "nothing resumed it: press Start";
        } else {
            return;
        }
    }
    pending_.reset();
    Finish(outcome);
}

void CommandHandler::SubscriptionRefused() {
    if (refused_said_) return;
    refused_said_ = true;
    Outcome outcome;
    outcome.command = "commands";
    outcome.result = "refused by the broker";
    Finish(outcome);
}

void CommandHandler::Finish(Outcome outcome) {
    if (config_.report) config_.report(outcome);
    if (!config_.log) return;
    // A button pressed again and again (outside a song, or once paused) says
    // the same each time: the log has it once, until that command says
    // something else.
    std::string& last = last_logged_[outcome.command];
    std::string text = OutcomeState(outcome);
    if (text == last) return;
    last = text;
    config_.log(text, !outcome.ok);
}

std::string CommandHandler::FindSong(const std::string& name, std::string& error) {
    const std::vector<GameControl::Song> songs = game_.Songs();
    const std::string wanted = Lower(name);
    for (const GameControl::Song& song : songs) {
        if (Lower(song.shortname) == wanted) return song.shortname;
    }
    std::vector<const GameControl::Song*> titled;
    for (const GameControl::Song& song : songs) {
        if (Lower(song.title) == wanted) titled.push_back(&song);
    }
    if (titled.size() == 1) return titled.front()->shortname;
    if (titled.size() > 1) {
        error = std::to_string(titled.size()) + " songs called " + Quoted(name) +
                ", use the shortname";
        return {};
    }
    // no list yet (the library hasn't been listed this session): a name that
    // could be a shortname goes to the game as one
    if (songs.empty() && LooksLikeShortname(name)) return name;
    error = "no song called " + Quoted(name);
    return {};
}

}  // namespace band3::ha
