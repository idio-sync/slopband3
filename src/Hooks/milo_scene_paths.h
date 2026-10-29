// the loose files RB3Enhanced's Milo scene mods read (see milo_scene.cpp)
#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace band3 {

namespace detail {
inline bool EndsWithNoCase(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() &&
           std::equal(suffix.begin(), suffix.end(), s.end() - suffix.size(), [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) ==
                      std::tolower(static_cast<unsigned char>(b));
           });
}
}  // namespace detail

// The ARK path of a loose file replacing one object of a Milo scene, as
// RB3Enhanced names them: the scene's file without ".milo_xbox", as a folder,
// and the object's name in it, so char/main/shared/gen/prefabs.milo_xbox's
// "x.tex" is char/main/shared/gen/prefabs/x.tex. "" for a scene that isn't a
// .milo_xbox file or names a device (dlc0:, game:...), which aren't looked at,
// and for an object without a name or one that names a folder.
inline std::string SceneObjectPath(std::string_view scene, std::string_view object) {
    constexpr std::string_view kExtension = ".milo_xbox";
    if (object.empty() || object.find_first_of("/\\:") != std::string_view::npos) return {};
    if (scene.find(':') != std::string_view::npos) return {};
    if (!detail::EndsWithNoCase(scene, kExtension) || scene.size() == kExtension.size()) return {};
    std::string out(scene.substr(0, scene.size() - kExtension.size()));
    std::replace(out.begin(), out.end(), '\\', '/');
    out += '/';
    out += object;
    return out;
}

}  // namespace band3
