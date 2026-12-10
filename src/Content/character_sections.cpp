#include "character_sections.h"

#include <algorithm>
#include <cctype>
#include "character_list.h"
#include "src/Net/http_request.h"
#include "src/Net/json.h"

namespace band3::content {

namespace {

constexpr int kVersion = 1;

std::string Lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool SameTag(std::string_view a, std::string_view b) { return Lower(a) == Lower(b); }

std::string_view Trimmed(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

SectionRules MakeDefaultRules() {
    SectionRules rules;
    rules.fixed = {
        {.title = "Rock Band 3", .stock = true},
        {.title = "Rock Band 1 & 2", .prefixes = {"prefab_classic_"}},
        {.title = "The Beatles & Green Day", .tags = {"TBRB", "GDRB"}},
        {.title = "Guitar Hero",
         .tags = {"GH", "GH2", "GH3", "GHA", "GH:A", "GHWT", "GH:WT", "GHM", "GH:M", "GHVH", "GH:VH", "GH5", "GHWoR",
                  "GH:WoR"}},
        {.title = "Br\xC3\xBCtal Legend", .tags = {"BL"}, .prefixes = {"prefab_bl_"}},
        {.title = "Fortnite", .tags = {"FN", "FF"}},
    };
    rules.tag_titles = {
        {"BH", "Band Hero"},
        {"PKMN", "Pok\xC3\xA9mon"},
        {"TADC", "The Amazing Digital Circus"},
        {"FNAF", "Five Nights at Freddy's"},
        {"OC", "Original characters"},
        {"DBS", "Dragon Ball"},
        {"KPDH", "KPop Demon Hunters"},
        {"MW2", "Call of Duty"},
        {"GTA:SA", "Grand Theft Auto"},
        {"GTA:IV", "Grand Theft Auto"},
        {"GTA:V", "Grand Theft Auto"},
        {"P3", "Persona"},
        {"P4", "Persona"},
        {"P5", "Persona"},
        {"MOTU", "Masters of the Universe"},
        {"Zelda:TP", "The Legend of Zelda"},
        {"L4D2", "Left 4 Dead 2"},
        {"HSR", "Honkai: Star Rail"},
        {"JJBA", "JoJo's Bizarre Adventure"},
        {"JJK", "Jujutsu Kaisen"},
        {"VT", "VTubers"},
        {"Ironmouse", "VTubers"},
        {"MGS", "Metal Gear Solid"},
        {"RE4", "Resident Evil"},
        {"DC", "DC"},
        {"Marvel", "Marvel"},
    };
    return rules;
}

// the fixed section a character is in, if any
const FixedSection* FixedFor(const SectionedCharacter& c, const std::string& tag, const SectionRules& rules) {
    for (const FixedSection& s : rules.fixed) {
        if (s.stock && IsStockCharacter(c.name)) return &s;
        for (const std::string& prefix : s.prefixes) {
            if (!prefix.empty() && c.name.starts_with(prefix)) return &s;
        }
        if (!tag.empty()) {
            for (const std::string& t : s.tags) {
                if (SameTag(t, tag)) return &s;
            }
        }
    }
    return nullptr;
}

// a tag's section title
std::string TagTitle(const std::string& tag, const SectionRules& rules) {
    for (const auto& [t, title] : rules.tag_titles) {
        if (SameTag(t, tag)) return title;
    }
    return tag;
}

std::vector<std::string> SplitNames(std::string_view list) {
    std::vector<std::string> out;
    while (!list.empty()) {
        const size_t end = std::min(list.find(';'), list.size());
        const std::string_view name = Trimmed(list.substr(0, end));
        list.remove_prefix(std::min(end + 1, list.size()));
        if (name.empty()) continue;
        if (std::ranges::find(out, name) == out.end()) out.emplace_back(name);
    }
    return out;
}

std::vector<std::string> Texts(const json::Value& array) {
    std::vector<std::string> out;
    for (const json::Value& v : array.Items()) {
        std::string text = v.Text();
        if (!text.empty()) out.push_back(std::move(text));
    }
    return out;
}

}  // namespace

const SectionRules& DefaultSectionRules() {
    static const SectionRules rules = MakeDefaultRules();
    return rules;
}

std::optional<SectionRules> ParseSectionRules(std::string_view text) {
    const auto parsed = json::Parse(text);
    if (!parsed || (*parsed)["version"].Number(0) != kVersion) return std::nullopt;
    const json::Value& root = *parsed;
    SectionRules rules;
    for (const json::Value& s : root["sections"].Items()) {
        FixedSection section;
        section.title = s["title"].Text();
        if (section.title.empty()) continue;
        section.tags = Texts(s["tags"]);
        section.prefixes = Texts(s["prefixes"]);
        section.stock = s["stock"].Bool(false);
        rules.fixed.push_back(std::move(section));
    }
    if (root["tag_titles"].IsObject()) {
        for (const auto& [tag, title] : root["tag_titles"].Members()) {
            if (!tag.empty() && !title.Text().empty()) rules.tag_titles[tag] = title.Text();
        }
    }
    const double min = root["min_section_size"].Number(3);
    rules.min_size = min < 1 ? 1 : size_t(min);
    if (const std::string other = root["other"].Text(); !other.empty()) rules.other = other;
    return rules;
}

std::string FranchiseTag(std::string_view title) {
    title = Trimmed(title);
    if (!title.starts_with('[')) return {};
    const size_t end = title.find(']');
    if (end == std::string_view::npos) return {};
    return std::string(Trimmed(title.substr(1, end - 1)));
}

std::vector<Section> Sections(const std::vector<SectionedCharacter>& characters, const SectionRules& rules) {
    std::vector<Section> fixed(rules.fixed.size());
    for (size_t i = 0; i < rules.fixed.size(); i++) fixed[i].title = rules.fixed[i].title;
    // the tags' sections, by title (compared without case)
    std::map<std::string, Section> tagged;
    Section other{rules.other, {}};
    for (size_t i = 0; i < characters.size(); i++) {
        const std::string tag = FranchiseTag(characters[i].title);
        if (const FixedSection* f = FixedFor(characters[i], tag, rules)) {
            fixed[size_t(f - rules.fixed.data())].members.push_back(i);
        } else if (!tag.empty()) {
            const std::string title = TagTitle(tag, rules);
            Section& s = tagged[Lower(title)];
            if (s.title.empty()) s.title = title;
            s.members.push_back(i);
        } else {
            other.members.push_back(i);
        }
    }
    std::vector<Section> out;
    for (Section& s : fixed) {
        if (!s.members.empty()) out.push_back(std::move(s));
    }
    for (auto& [key, s] : tagged) {
        if (s.members.size() >= rules.min_size) {
            out.push_back(std::move(s));
        } else {
            other.members.insert(other.members.end(), s.members.begin(), s.members.end());
        }
    }
    // in the order they were given
    std::ranges::sort(other.members);
    if (!other.members.empty()) out.push_back(std::move(other));
    return out;
}

std::vector<ListRow> ArrangeCharacterList(const std::vector<GameRow>& rows, const std::vector<std::string>& recent,
                                          const std::set<std::string>& favorites, const SectionRules& rules,
                                          bool with_recent) {
    std::vector<ListRow> out;
    bool current_given = false;
    const auto add = [&](size_t game) {
        const bool current = rows[game].current && !current_given;
        current_given = current_given || current;
        out.push_back({.game = game, .current = current});
    };
    const auto header = [&](std::string_view title) { out.push_back({.header = true, .title = std::string(title)}); };

    // the characters, each once: own before prefabs, as the game has them
    std::vector<size_t> own, prefabs;
    std::set<std::string> seen;
    std::optional<size_t> own_header, current;
    for (size_t i = 0; i < rows.size(); i++) {
        const GameRow& r = rows[i];
        switch (r.kind) {
        case GameRow::kLead: add(i); break;
        case GameRow::kOwnHeader:
            if (!own_header) own_header = i;
            break;
        case GameRow::kOtherHeader: break;
        case GameRow::kOwn:
        case GameRow::kPrefab: {
            // a prefab twice (the game puts the current one first) once; own
            // characters can share a name
            const bool again = r.kind == GameRow::kPrefab && !seen.insert(r.name).second;
            if (r.current && !current) current = i;
            if (again) break;
            (r.kind == GameRow::kOwn ? own : prefabs).push_back(i);
            break;
        }
        }
    }
    // a character's row, by name
    const auto find = [&](const std::string& name) -> std::optional<size_t> {
        if (name.empty()) return std::nullopt;
        for (const size_t i : own) {
            if (rows[i].name == name) return i;
        }
        for (const size_t i : prefabs) {
            if (rows[i].name == name) return i;
        }
        return std::nullopt;
    };

    if (with_recent) {
        std::vector<size_t> picks;
        if (current) picks.push_back(*current);
        for (const std::string& name : recent) {
            if (picks.size() >= kRecentCount) break;
            if (current && rows[*current].name == name) continue;
            const auto found = find(name);
            if (found && std::ranges::find(picks, *found) == picks.end()) picks.push_back(*found);
        }
        if (!picks.empty()) {
            header(kRecentTitle);
            for (const size_t i : picks) add(i);
        }
    }

    std::vector<size_t> favored;
    for (const size_t i : own) {
        if (favorites.contains(rows[i].name)) favored.push_back(i);
    }
    for (const size_t i : prefabs) {
        if (favorites.contains(rows[i].name)) favored.push_back(i);
    }
    if (!favored.empty()) {
        header(kFavoritesTitle);
        for (const size_t i : favored) add(i);
    }

    if (!own.empty()) {
        if (own_header) {
            out.push_back({.game = *own_header});
        } else {
            header("My Characters");
        }
        for (const size_t i : own) add(i);
    }

    std::vector<SectionedCharacter> sectioned;
    for (const size_t i : prefabs) sectioned.push_back({rows[i].name, rows[i].title});
    for (const Section& s : Sections(sectioned, rules)) {
        header(s.title);
        for (const size_t m : s.members) add(prefabs[m]);
    }
    return out;
}

std::vector<std::string> PushRecent(std::vector<std::string> list, std::string_view name, size_t keep) {
    if (name.empty()) return list;
    std::erase(list, name);
    list.insert(list.begin(), std::string(name));
    if (list.size() > keep) list.resize(keep);
    return list;
}

std::string FormatRecentCharacters(const RecentCharacters& recent) {
    using http::JsonString;
    std::string out = "{\"version\": " + std::to_string(kVersion) + ", \"profiles\": {";
    bool first = true;
    for (const auto& [profile, names] : recent) {
        out += first ? "\n  " : ",\n  ";
        first = false;
        out += JsonString(profile) + ": [";
        for (size_t i = 0; i < names.size(); i++) out += (i ? ", " : "") + JsonString(names[i]);
        out += "]";
    }
    return out + "\n}}\n";
}

RecentCharacters ParseRecentCharacters(std::string_view text) {
    RecentCharacters out;
    const auto json = json::Parse(text);
    if (!json || (*json)["version"].Number(0) != kVersion || !(*json)["profiles"].IsObject()) return out;
    for (const auto& [profile, names] : (*json)["profiles"].Members()) {
        std::vector<std::string> list;
        for (const std::string& name : Texts(names)) {
            if (std::ranges::find(list, name) == list.end() && list.size() < kRecentCount) list.push_back(name);
        }
        if (!profile.empty() && !list.empty()) out[profile] = std::move(list);
    }
    return out;
}

std::vector<std::string> SplitFavoriteCharacters(std::string_view list) { return SplitNames(list); }

std::string JoinFavoriteCharacters(std::vector<std::string> names) {
    std::ranges::sort(names);
    names.erase(std::unique(names.begin(), names.end()), names.end());
    std::string out;
    for (const std::string& name : names) {
        if (!out.empty()) out += ';';
        out += name;
    }
    return out;
}

std::string ToggleFavoriteCharacter(std::string_view list, std::string_view name) {
    std::vector<std::string> names = SplitNames(list);
    const auto found = std::ranges::find(names, name);
    if (found != names.end()) {
        names.erase(found);
    } else if (!name.empty()) {
        names.emplace_back(name);
    }
    return JoinFavoriteCharacters(std::move(names));
}

}
