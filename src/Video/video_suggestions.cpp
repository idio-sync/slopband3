#include "video_suggestions.h"

#include <cctype>
#include <climits>

namespace band3::video {

namespace {

constexpr int kUnmeasured = INT_MIN;

struct Row {
    std::string_view shortname;  // without its version
    std::string_view video_id;
    bool whole;
    int offset_ms;  // kUnmeasured: none
};

struct Collection {
    std::string_view name;
    // its songs' artist: a shortname alone (Green Day's "holiday", "she")
    // could be another band's song
    std::string_view artist;
    const Row* rows;
    size_t count;
};

constexpr Row kTbrb[] = {
#include "video_suggestions_tbrb.inc"
};

constexpr Row kGdrb[] = {
#include "video_suggestions_gdrb.inc"
};

constexpr Collection kCollections[] = {
    {"The Beatles: Rock Band footage", "The Beatles", kTbrb, std::size(kTbrb)},
    {"Green Day: Rock Band footage", "Green Day", kGdrb, std::size(kGdrb)},
};

std::string Lower(std::string_view s) {
    std::string out;
    for (const char c : s) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// lower case, without a version at the end (v2, v13)
std::string Stem(std::string_view shortname) {
    std::string out = Lower(shortname);
    size_t end = out.size();
    while (end > 0 && std::isdigit(static_cast<unsigned char>(out[end - 1]))) end--;
    if (end < out.size() && end > 0 && out[end - 1] == 'v') out.resize(end - 1);
    return out;
}

}

std::optional<SuggestedVideo> SuggestedVideoFor(std::string_view shortname, std::string_view artist) {
    const std::string stem = Stem(shortname);
    const std::string by = Lower(artist);
    for (const Collection& collection : kCollections) {
        if (by != Lower(collection.artist)) continue;
        for (size_t i = 0; i < collection.count; i++) {
            const Row& row = collection.rows[i];
            if (row.shortname == stem) {
                return SuggestedVideo{.collection = collection.name,
                                      .url = "https://www.youtube.com/watch?v=" + std::string(row.video_id),
                                      .whole = row.whole,
                                      .offset = row.offset_ms == kUnmeasured
                                                    ? std::nullopt
                                                    : std::optional<double>(row.offset_ms / 1000.0)};
            }
        }
    }
    return std::nullopt;
}

}
