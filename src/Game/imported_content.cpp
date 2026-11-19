#include "src/Game/imported_content.h"

#include <format>
#include <set>
#include <system_error>
#include "src/Game/classic_sounds_model.h"
#include "src/Game/imported_movies_model.h"
#include "src/Game/imported_venues_model.h"

namespace band3::imported_content {

namespace {

namespace fs = std::filesystem;

bool Exists(std::span<const fs::path> folders, const std::string& rel) {
    std::error_code ec;
    for (const fs::path& f : folders)
        if (!f.empty() && fs::is_regular_file(f / fs::path(rel), ec)) return true;
    return false;
}

}  // namespace

Found Scan(std::span<const fs::path> folders) {
    Found out;
    std::error_code ec;
    for (std::string_view cls : imported_venues::kClasses) {
        const std::string folder = "world/venue/" + std::string(cls);
        // the folders' venues together, as the game's mount lists them
        std::set<std::string> names;
        for (const fs::path& root : folders) {
            if (root.empty()) continue;
            for (const auto& entry : fs::directory_iterator(root / fs::path(folder), ec)) {
                if (entry.is_directory(ec)) names.insert(entry.path().filename().string());
            }
            ec.clear();
        }
        for (const std::string& name : names) {
            auto v = imported_venues::Parse(name);
            if (!v || v->cls != cls) continue;
            if (!Exists(folders, folder + "/" + name + "/gen/" + name + ".milo_xbox") ||
                !Exists(folders, "world/venue/" + imported_venues::SetPath(*v)))
                continue;
            (v->game == "rb1" ? out.rb1_venues : out.rb2_venues)++;
            if (v->cls == "theater") out.theaters++;
        }
    }
    using imported_movies::OldFile;
    using imported_movies::Slot;
    for (Slot slot : {Slot::kIntro, Slot::kCredits}) {
        out.rb1_movies += Exists(folders, "videos/" + std::string(OldFile(slot, "rb1")));
        out.rb2_movies += Exists(folders, "videos/" + std::string(OldFile(slot, "rb2")));
    }
    out.classic_sounds = Exists(folders, classic_sounds::ClassicPath("sfx/gen/ingame_bank.milo_xbox"));
    return out;
}

std::optional<std::string> Note(std::string_view section, const Found& found) {
    if (section == "Venue") {
        const int all = found.rb1_venues + found.rb2_venues;
        if (all == 0)
            return std::string(
                "No Rock Band 1 or 2 venues are in the game folder, so Venues from and the imported "
                "venue choices play Rock Band 3's own.");
        std::string s = std::format("In the game folder: {} Rock Band 1 and {} Rock Band 2 venues",
                                    found.rb1_venues, found.rb2_venues);
        s += found.theaters ? std::format(", {} of them theaters.", found.theaters) : ".";
        if (found.rb1_venues == 0) s += " Venues from Rock Band 1 plays Rock Band 3's.";
        if (found.rb2_venues == 0) s += " Venues from Rock Band 2 plays Rock Band 3's.";
        return s;
    }
    if (section == "Game movies") {
        if (found.rb1_movies == 2 && found.rb2_movies == 2) return std::nullopt;
        if (found.rb1_movies == 0 && found.rb2_movies == 0)
            return std::string(
                "Rock Band 1 and 2's movies aren't in the game folder (videos\\rb1, videos\\rb2), so "
                "these play the game's own.");
        std::string s;
        if (found.rb2_movies < 2)
            s += found.rb2_movies ? "One of Rock Band 2's movies is missing (videos\\rb2). "
                                  : "Rock Band 2's movies aren't in the game folder (videos\\rb2). ";
        if (found.rb1_movies < 2)
            s += found.rb1_movies ? "One of Rock Band 1's movies is missing (videos\\rb1). "
                                  : "Rock Band 1's movies aren't in the game folder (videos\\rb1). ";
        return s + "The game's own play in their place.";
    }
    if (section == "Sounds") {
        if (found.classic_sounds) return std::nullopt;
        return std::string(
            "The classic sounds aren't in the game folder (sfx\\classic), so Classic plays Rock "
            "Band 3's.");
    }
    return std::nullopt;
}

}  // namespace band3::imported_content
