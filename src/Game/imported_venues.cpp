#include "src/Game/imported_venues.h"

#include "src/sdk_compat/cvar.h"
#include <rex/logging/logger.h>
#include <mutex>
#include <random>
#include "src/game_writes.h"
#include "src/settings.h"

namespace band3::imported_venues {

namespace {

std::mt19937& Rng() {
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}

double Roll() { return std::uniform_real_distribution<double>(0.0, 1.0)(Rng()); }

}  // namespace

const std::vector<Venue>& Found() {
    static std::once_flag once;
    static std::vector<Venue> venues;
    std::call_once(once, [] {
        for (std::string_view cls : kClasses) {
            const std::string folder = "world/venue/" + std::string(cls);
            for (const std::string& name : GameFolderDirs(folder)) {
                std::optional<Venue> v = Parse(name);
                if (!v || v->cls != cls) continue;
                if (!GameFileExists(folder + "/" + name + "/gen/" + name + ".milo_xbox")) continue;
                // its old set too, or the scene would wait for it forever
                if (!GameFileExists("world/venue/" + SetPath(*v))) {
                    REXLOG_WARN("Imported venue {}: its set world/venue/{} is missing, so it's left out",
                                name, SetPath(*v));
                    continue;
                }
                venues.push_back(std::move(*v));
            }
        }
        size_t rb1 = 0;
        for (const Venue& v : venues) rb1 += v.game == "rb1";
        if (!venues.empty())
            REXLOG_INFO("Imported venues: {} from Rock Band 1, {} from Rock Band 2", rb1,
                        venues.size() - rb1);
    });
    return venues;
}

std::string EraPick(std::string_view game_pick) {
    const Era era = ParseEra(REXCVAR_GET(venue_era));
    if (era == Era::kRb3 || Rb3Class(game_pick).empty() || Found().empty()) return {};
    return Pick(game_pick, era, Found(), Roll(), Roll());
}

bool Available(std::string_view name) {
    for (const Venue& v : Found())
        if (v.name == name) return true;
    return false;
}

std::string GroupPick(std::string_view group) {
    const std::vector<std::string> names = Group(Found(), group);
    return names.empty() ? std::string() : names[Index(Roll(), names.size())];
}

}  // namespace band3::imported_venues
