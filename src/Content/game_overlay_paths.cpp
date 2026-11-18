#include "game_overlay_paths.h"

#include <cctype>

#include "src/text_encoding.h"

namespace band3::content {

namespace {

bool IsSeparator(char c) { return c == '\\' || c == '/'; }

// the rest of `path` after `prefix` (any case); nullopt if it doesn't start so
std::optional<std::string_view> After(std::string_view path, std::string_view prefix) {
    if (prefix.empty() || path.size() < prefix.size()) return std::nullopt;
    for (size_t i = 0; i < prefix.size(); i++) {
        const auto a = static_cast<unsigned char>(path[i]);
        const auto b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) return std::nullopt;
    }
    return path.substr(prefix.size());
}

}  // namespace

std::optional<std::string> GameRelativePath(std::string_view guest_path,
                                            std::string_view game_device) {
    std::optional<std::string_view> rest;
    for (std::string_view drive : {std::string_view("game:"), std::string_view("d:")}) {
        if ((rest = After(guest_path, drive))) break;
    }
    if (!rest) {
        rest = After(guest_path, game_device);
        // the device itself, or a path in it: not another device that starts the same
        if (rest && !rest->empty() && !IsSeparator(rest->front())) rest.reset();
    }
    if (!rest) return std::nullopt;

    std::string relative;
    size_t start = 0;
    while (start <= rest->size()) {
        size_t end = start;
        while (end < rest->size() && !IsSeparator((*rest)[end])) end++;
        const std::string_view part = rest->substr(start, end - start);
        if (!part.empty() && part != ".") {
            if (!relative.empty()) relative += '\\';
            relative += part;
        }
        start = end + 1;
    }
    return text::AsUtf8(relative);
}

Route RouteOpen(const OpenIntent& intent, Presence writes, Presence data) {
    // what the writes folder has wins; a directory both have lists both
    if (writes == Presence::kDirectory) {
        return data == Presence::kDirectory ? Route::kMerged : Route::kWrites;
    }
    if (writes == Presence::kFile) return Route::kWrites;
    switch (data) {
        case Presence::kDirectory:
            return Route::kData;
        case Presence::kFile:
            if (!intent.write && intent.keep_contents) return Route::kData;
            return intent.keep_contents ? Route::kCopyUpThenWrites : Route::kParentsThenWrites;
        case Presence::kNone:
            return intent.create ? Route::kParentsThenWrites : Route::kData;
    }
    return Route::kData;
}

}  // namespace band3::content
