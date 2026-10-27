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
    const Row* rows;
    size_t count;
};

constexpr Row kTbrb[] = {
#include "video_suggestions_tbrb.inc"
};

constexpr Collection kCollections[] = {
    {"The Beatles: Rock Band footage", kTbrb, std::size(kTbrb)},
};

// lower case, without a version at the end (v2, v13)
std::string Stem(std::string_view shortname) {
    std::string out;
    for (const char c : shortname) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    size_t end = out.size();
    while (end > 0 && std::isdigit(static_cast<unsigned char>(out[end - 1]))) end--;
    if (end < out.size() && end > 0 && out[end - 1] == 'v') out.resize(end - 1);
    return out;
}

}

std::optional<SuggestedVideo> SuggestedVideoFor(std::string_view shortname) {
    const std::string stem = Stem(shortname);
    for (const Collection& collection : kCollections) {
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
