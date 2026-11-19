#pragma once
// Imported Rock Band 1 and 2 venues: which of them can stand in for a venue
// Rock Band 3 picks, and the forced_venue groups that name them. Pure logic,
// tested in tests/imported_venues_test.cpp; src/Game/imported_venues.cpp
// finds the venues and src/patches.cpp applies the picks.
//
// An imported venue is world/venue/<class>/<name>_rb1 (or _rb2), e.g.
// small_club_07_rb1 or theater_03_rb2, as RB1/RB2 named it plus its game.
// venue_era picks, for a venue the game picked itself (small_club_03):
//   rb3    the game's pick
//   mixed  a game at random among Rock Band 3 and those imported with a venue
//          of that class, then one of its venues (the game's pick for RB3's)
//   rb2    a Rock Band 2 venue of that class, else the game's pick; rb1 alike
// Theaters (RB3 has none) stand in for big clubs.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace band3::imported_venues {

struct Venue {
    std::string name;   // small_club_07_rb1
    std::string cls;    // small_club, big_club, arena or theater
    std::string game;   // rb1 or rb2
};

enum class Era { kRb3, kMixed, kRb2, kRb1 };

inline constexpr std::string_view kClasses[] = {"small_club", "big_club", "arena", "theater"};

// <class>_<digits>_rb1|rb2, or nothing
inline std::optional<Venue> Parse(std::string_view name) {
    for (std::string_view cls : kClasses) {
        if (name.size() <= cls.size() + 1 || name.substr(0, cls.size()) != cls ||
            name[cls.size()] != '_')
            continue;
        std::string_view rest = name.substr(cls.size() + 1);  // 07_rb1
        size_t digits = 0;
        while (digits < rest.size() && rest[digits] >= '0' && rest[digits] <= '9') ++digits;
        if (digits == 0) return std::nullopt;
        std::string_view game = rest.substr(digits);
        if (game != "_rb1" && game != "_rb2") return std::nullopt;
        return Venue{std::string(name), std::string(cls), std::string(game.substr(1))};
    }
    return std::nullopt;
}

// The old game's set it plays, under world/venue/ (the grafted scene loads it as a
// subdir): rb1/small_club/small_club_07/gen/small_club_07.milo_xbox
inline std::string SetPath(const Venue& v) {
    const std::string base = v.name.substr(0, v.name.size() - 4);  // without _rb1
    return v.game + "/" + v.cls + "/" + base + "/gen/" + base + ".milo_xbox";
}

// Whether a name is an imported venue's, or a theater's (RB3 has none of its own)
inline bool LooksImported(std::string_view name) {
    return Parse(name).has_value() || name.find("theater") != std::string_view::npos;
}

// The class of one of Rock Band 3's own venues (small_club_03 -> small_club);
// empty for festivals, video venues, "none", imported venues and anything else
inline std::string_view Rb3Class(std::string_view name) {
    for (std::string_view cls : {std::string_view("small_club"), std::string_view("big_club"),
                                 std::string_view("arena")}) {
        if (name.size() <= cls.size() + 1 || name.substr(0, cls.size()) != cls ||
            name[cls.size()] != '_')
            continue;
        std::string_view rest = name.substr(cls.size() + 1);
        if (rest.empty()) return {};
        for (char c : rest)
            if (c < '0' || c > '9') return {};
        return cls;
    }
    return {};
}

// venue_era's value; anything else is mixed
inline Era ParseEra(std::string_view value) {
    if (value == "rb3") return Era::kRb3;
    if (value == "rb2") return Era::kRb2;
    if (value == "rb1") return Era::kRb1;
    return Era::kMixed;
}

// game's venues that can stand in for a pick of class cls
inline std::vector<std::string> Candidates(const std::vector<Venue>& venues, std::string_view cls,
                                           std::string_view game) {
    std::vector<std::string> out;
    for (const Venue& v : venues) {
        if (v.game != game) continue;
        if (v.cls == cls || (cls == "big_club" && v.cls == "theater")) out.push_back(v.name);
    }
    return out;
}

// roll in [0, 1) to an index below n
inline size_t Index(double roll, size_t n) {
    if (n == 0) return 0;
    size_t i = roll <= 0 ? 0 : static_cast<size_t>(roll * static_cast<double>(n));
    return i < n ? i : n - 1;
}

// The venue to play instead of game_pick, or empty to keep it. roll_game picks
// the game (mixed), roll_venue the venue; both in [0, 1).
inline std::string Pick(std::string_view game_pick, Era era, const std::vector<Venue>& venues,
                        double roll_game, double roll_venue) {
    const std::string_view cls = Rb3Class(game_pick);
    if (cls.empty() || era == Era::kRb3) return {};
    if (era == Era::kRb2 || era == Era::kRb1) {
        std::vector<std::string> c = Candidates(venues, cls, era == Era::kRb2 ? "rb2" : "rb1");
        return c.empty() ? std::string() : c[Index(roll_venue, c.size())];
    }
    std::vector<std::vector<std::string>> games{{}};  // [0]: Rock Band 3, the game's pick
    for (std::string_view g : {std::string_view("rb2"), std::string_view("rb1")}) {
        std::vector<std::string> c = Candidates(venues, cls, g);
        if (!c.empty()) games.push_back(std::move(c));
    }
    const std::vector<std::string>& chosen = games[Index(roll_game, games.size())];
    return chosen.empty() ? std::string() : chosen[Index(roll_venue, chosen.size())];
}

// forced_venue's imported groups: theater, rb1, rb2. Empty if group is none of them
// (or none of its venues are imported).
inline bool IsGroup(std::string_view group) {
    return group == "theater" || group == "rb1" || group == "rb2";
}
inline std::vector<std::string> Group(const std::vector<Venue>& venues, std::string_view group) {
    std::vector<std::string> out;
    for (const Venue& v : venues) {
        if ((group == "theater" && v.cls == "theater") || v.game == group) out.push_back(v.name);
    }
    return out;
}

}  // namespace band3::imported_venues
