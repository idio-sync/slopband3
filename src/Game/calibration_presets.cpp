#include "calibration_presets.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <system_error>
#include <toml++/toml.hpp>
#include "src/Launcher/config_file.h"
#include "src/text_encoding.h"

namespace band3::calibration {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kFile = "calibrations.toml";

// ASCII only: other letters have to be the same
bool SameIgnoringCase(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// `text` cut to `count` characters, never inside one
std::string_view FirstCharacters(std::string_view text, size_t count) {
    size_t characters = 0;
    for (size_t i = 0; i < text.size(); i++) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) continue;
        if (characters++ == count) return text.substr(0, i);
    }
    return text;
}

std::string_view Trim(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}

// a thousandth of a millisecond is plenty, and reads better than a float's rest
double Rounded(double ms) {
    const double value = std::round(ms * 1000) / 1000;
    return value == 0 ? 0 : value;  // not -0.0
}

}  // namespace

Lag ToLag(const Raw& raw, const Platform& platform) {
    const double sync = raw.sync_offset;
    return {.audio = -(double(raw.song_offset) + sync + platform.audio), .video = -(sync + platform.video)};
}

Raw ToRaw(const Lag& lag, const Platform& platform) {
    const double sync = -(lag.video + platform.video);
    return {.sync_offset = float(sync), .song_offset = float(-(lag.audio + sync + platform.audio))};
}

Lag Shown(const Lag& lag, const Platform& platform) { return ToLag(ToRaw(lag, kConsole), platform); }

bool Sane(const Lag& lag) {
    // (false for a NaN too)
    return std::abs(lag.audio) <= kMaxLag && std::abs(lag.video) <= kMaxLag;
}

bool Same(const Lag& a, const Lag& b) {
    return std::abs(a.audio - b.audio) <= kTolerance && std::abs(a.video - b.video) <= kTolerance;
}

std::string LagText(double ms) {
    if (!(std::abs(ms) < 1e6)) return "?";
    return std::to_string(static_cast<long>(std::floor(ms + 0.5))) + " ms";
}

std::string CleanName(std::string_view name) {
    std::string text;
    for (const char c : text::AsUtf8(name)) {
        const auto u = static_cast<unsigned char>(c);
        if (u >= 0x20 && u != 0x7F) text += c;
    }
    return std::string(Trim(FirstCharacters(Trim(text), kMaxNameLength)));
}

std::string CheckName(std::string_view name, const Store& store, std::optional<size_t> except) {
    if (name.empty()) return "A preset needs a name.";
    if (const auto taken = Find(store, name); taken && taken != except) {
        return "There's a preset named " + store.presets[*taken].name + " already.";
    }
    return {};
}

std::string SuggestName(const Setup& setup, const Store& store) {
    std::string name;
    if (setup.crt) {
        name = "CRT";
    } else if (!setup.audio_device.empty()) {
        // Windows' names are "Headphones (USB Audio Device)": the first part
        // when it doesn't all fit
        std::string_view device = setup.audio_device;
        if (FirstCharacters(device, kMaxNameLength).size() < device.size()) {
            if (const size_t at = device.find(" ("); at != std::string_view::npos && at > 0) {
                device = device.substr(0, at);
            }
        }
        name = CleanName(device);
    }
    if (name.empty()) name = CleanName(setup.display);
    if (name.empty()) name = "Calibration";
    if (!Find(store, name)) return name;
    for (int n = 2;; n++) {
        const std::string number = " " + std::to_string(n);
        std::string numbered(Trim(FirstCharacters(name, kMaxNameLength - number.size())));
        numbered += number;
        if (!Find(store, numbered)) return numbered;
    }
}

std::optional<size_t> Find(const Store& store, std::string_view name) {
    for (size_t i = 0; i < store.presets.size(); i++) {
        if (SameIgnoringCase(store.presets[i].name, name)) return i;
    }
    return std::nullopt;
}

std::string ParseStore(std::string_view text, Store& out, std::vector<std::string>* dropped) {
    out = Store{};
    toml::table table;
#if TOML_EXCEPTIONS
    try {
        table = toml::parse(text);
    } catch (const toml::parse_error& error) {
        return std::string(error.description());
    }
#else
    auto result = toml::parse(text);
    if (!result) return std::string(result.error().description());
    table = std::move(result).table();
#endif
    const auto* presets = table["preset"].as_array();
    if (!presets) return {};
    for (const auto& node : *presets) {
        const auto* entry = node.as_table();
        if (!entry) continue;
        Preset preset;
        preset.name = CleanName((*entry)["name"].value_or(std::string()));
        // (whole numbers too, for a file edited by hand)
        const auto audio = (*entry)["audio_lag"].value<double>();
        const auto video = (*entry)["video_lag"].value<double>();
        if (audio && video) preset.lag = {*audio, *video};
        if (!audio || !video || !Sane(preset.lag) || !CheckName(preset.name, out).empty()) {
            if (dropped) dropped->push_back(preset.name);
            continue;
        }
        preset.setup.audio_device = (*entry)["audio_device"].value_or(std::string());
        preset.setup.display = (*entry)["display"].value_or(std::string());
        preset.setup.crt = (*entry)["crt"].value_or(false);
        out.presets.push_back(std::move(preset));
    }
    return {};
}

std::string FormatStore(const Store& store) {
    std::ostringstream out;
    out << "# band3's calibration presets (the pause menu's Calibration). The lags are in\n"
        << "# milliseconds, as the game's Options show them. The device and display are the\n"
        << "# ones in use when it was saved.\n";
    for (const Preset& p : store.presets) {
        out << "\n[[preset]]\nname = " << launcher::TomlString(p.name)
            << "\naudio_lag = " << launcher::FormatFloat(Rounded(p.lag.audio))
            << "\nvideo_lag = " << launcher::FormatFloat(Rounded(p.lag.video));
        if (!p.setup.audio_device.empty()) {
            out << "\naudio_device = " << launcher::TomlString(text::AsUtf8(p.setup.audio_device));
        }
        if (!p.setup.display.empty()) out << "\ndisplay = " << launcher::TomlString(text::AsUtf8(p.setup.display));
        out << "\ncrt = " << (p.setup.crt ? "true" : "false") << "\n";
    }
    return out.str();
}

LoadResult LoadStore(const fs::path& user_data, std::string_view stamp) {
    LoadResult result;
    const fs::path file = user_data / kFile;
    std::error_code ec;
    if (!fs::exists(file, ec)) return result;
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    // (streaming an empty file in sets text's failbit, not in's)
    text << in.rdbuf();
    result.problem = in ? ParseStore(text.str(), result.store, &result.dropped) : "it can't be opened";
    if (result.problem.empty()) return result;
    in.close();
    result.store = Store{};
    result.broken = user_data / (std::string(kFile) + ".broken-" + std::string(stamp));
    fs::rename(file, result.broken, ec);
    if (ec) result.broken.clear();
    return result;
}

std::string SaveStore(const fs::path& user_data, const Store& store) {
    const std::string text = FormatStore(store);
    // never a file band3 couldn't read back
    if (Store check; !ParseStore(text, check).empty()) return "calibrations.toml wouldn't read back";
    std::error_code ec;
    fs::create_directories(user_data, ec);
    const fs::path file = user_data / kFile;
    const fs::path tmp = user_data / (std::string(kFile) + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (!out) return "calibrations.toml can't be written";
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return "calibrations.toml can't be replaced";
    }
    return {};
}

bool Matches(const Setup& saved, const Setup& now) {
    if (saved.crt != now.crt) return false;
    bool known = saved.crt;
    const auto differs = [&](const std::string& a, const std::string& b) {
        if (a.empty() || b.empty()) return false;
        known = true;
        return a != b;
    };
    if (differs(saved.audio_device, now.audio_device)) return false;
    if (differs(saved.display, now.display)) return false;
    return known;
}

std::optional<size_t> Matching(const Store& store, const Setup& now) {
    std::optional<size_t> found;
    for (size_t i = 0; i < store.presets.size(); i++) {
        if (!Matches(store.presets[i].setup, now)) continue;
        if (found) return std::nullopt;
        found = i;
    }
    return found;
}

Hold HoldFor(const Game& game) {
    if (!game.ready) return Hold::kStarting;
    if (game.in_song) return Hold::kSong;
    if (game.calibrating) return Hold::kCalibrating;
    return Hold::kNone;
}

bool IsCalibrationScreen(std::string_view name) {
    // cal_welcome_screen, cal_audio_screen and the rest, and the loading
    // screen before them (meta_loading_calibration_screen)
    return name.starts_with("cal_") || name.find("calibration") != std::string_view::npos;
}

std::optional<size_t> SetupWatch::Step(double now, const Setup& setup, const Game& game, const Store& store) {
    if (seen_ != setup) {
        seen_ = setup;
        since_ = now;
        // back to what it was before it settled: nothing changed
        decided_ = answered_ == setup;
    }
    if (decided_ || now - since_ < kSettle) return std::nullopt;
    if (HoldFor(game) != Hold::kNone || game.pending) return std::nullopt;
    decided_ = true;
    answered_ = setup;
    const auto match = Matching(store, setup);
    if (!match || Same(store.presets[*match].lag, game.Current())) return std::nullopt;
    return match;
}

}  // namespace band3::calibration
