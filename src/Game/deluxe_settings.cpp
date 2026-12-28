#include "deluxe_settings.h"

#include <algorithm>

namespace band3::deluxe_settings {

namespace {

const Hidden kHidden[] = {
    // Venue > Graphics: Venue FPS and FPS counter, each an if_else of its two
    {"dxState_Graphics", {"os_venuefps_on", "os_venuefps_off", "os_fps_counter_on", "os_fps_counter_off"}},
    // Advanced: Controller Input Offsets, a page of its own
    {"dxState_Advanced", {"os_controller_input_offsets"}},
    // Advanced > Functional Options: the intro movie, a switch of its three
    // (os_intro_*, or os_current_intro_movie_* since Deluxe's e17479c, in r1774)
    {"dxState_FunctionalOptions",
     {"os_intro_deluxe", "os_intro_vanilla", "os_intro_disabled", "os_current_intro_movie_deluxe",
      "os_current_intro_movie_vanilla", "os_current_intro_movie_disabled"}},
    // Set Speeds: Song speed, {sprintf {localize os_song_speed} ...}
    {kSpeedsPage, {"os_song_speed"}},
};

constexpr std::string_view kSelectedData[] = {"selected_data"};

void FindSpeedRowTests(const Node& node, std::vector<size_t>& path, std::vector<std::vector<size_t>>& out) {
    if (node.kind != Node::Kind::kArray) return;
    const auto& n = node.nodes;
    if (n.size() == 3 && n[0].kind == Node::Kind::kSymbol && (n[0].symbol == "==" || n[0].symbol == "!=") &&
        n[2].kind == Node::Kind::kInt && n[2].value == 2 && Mentions(n[1], kSelectedData)) {
        path.push_back(2);
        out.push_back(path);
        path.pop_back();
        return;
    }
    for (size_t i = 0; i < n.size(); i++) {
        path.push_back(i);
        FindSpeedRowTests(n[i], path, out);
        path.pop_back();
    }
}

}  // namespace

std::span<const Hidden> HiddenEntries() { return kHidden; }

bool Mentions(const Node& node, std::span<const std::string_view> symbols) {
    switch (node.kind) {
    case Node::Kind::kSymbol: return std::ranges::find(symbols, node.symbol) != symbols.end();
    case Node::Kind::kArray:
        return std::ranges::any_of(node.nodes, [&](const Node& n) { return Mentions(n, symbols); });
    default: return false;
    }
}

std::vector<size_t> Removals(const Node& view, std::span<const std::string_view> symbols) {
    std::vector<size_t> out;
    if (view.kind != Node::Kind::kArray) return out;
    // the first node is the list's name, view
    for (size_t i = view.nodes.size(); i-- > 1;) {
        if (Mentions(view.nodes[i], symbols)) out.push_back(i);
    }
    return out;
}

std::vector<std::vector<size_t>> SpeedRowTests(const Node& button) {
    std::vector<std::vector<size_t>> out;
    std::vector<size_t> path;
    FindSpeedRowTests(button, path, out);
    return out;
}

std::vector<Change> Carry(const DeluxeValues& deluxe, const Band3Values& band3, const LagText& lag) {
    std::vector<Change> out;
    // Deluxe's Venue FPS on sets 60 ($emulatefps >= 35 is how it reads it back)
    if (deluxe.venue_fps && *deluxe.venue_fps >= 35 && band3.background_fps == 0) {
        out.push_back({"background_fps", "60"});
    }
    if (deluxe.fps_counter.value_or(false) && !band3.debug_overlay) out.push_back({"debug_overlay", "true"});
    if (band3.intro_movie.empty() || band3.intro_movie == "game") {
        if (deluxe.intro == "vanilla") out.push_back({"intro_movie", "rb3"});
        if (deluxe.intro == "disabled") out.push_back({"intro_movie", "none"});
    }
    if (lag.lag_for && lag.with_lag) {
        std::string text = band3.joypad_lag;
        for (const auto& [type, ms] : deluxe.lags) {
            if (!lag.lag_for(text, type)) text = lag.with_lag(text, type, ms);
        }
        if (text != band3.joypad_lag) out.push_back({"joypad_lag", text});
    }
    return out;
}

std::string_view IntroFor(std::string_view intro_movie) {
    if (intro_movie == "none") return "disabled";
    if (intro_movie == "rb3") return "vanilla";
    return "deluxe";
}

std::string DeluxeScript(std::string_view intro_movie) {
    // RunScript has no macros: FALSE is 0
    return std::string("{if {find_exists $syscfg dx_settings} {do"
                       " {set $emulatefps 30} {set $dx_60fps 0}"
                       " {if {exists dx_fps_counter} {dx_fps_counter set_visible 0}}"
                       " {set $dx_current_intro_movie ") +
           std::string(IntroFor(intro_movie)) + "}}}";
}

}  // namespace band3::deluxe_settings
