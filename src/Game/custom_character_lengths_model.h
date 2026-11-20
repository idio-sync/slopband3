#pragma once
// Custom character bone lengths: a custom character
// (src/Hooks/custom_characters.cpp) can ship
// char/main/custom/characters/gen/<prefab>.lengths beside its scene, giving
// its skeleton's joints their own offsets in place of the gender's deform
// rest, so the game poses it on the body it was bound to (the Guitar Hero
// characters keep their own shoulder width, arm and leg lengths; RB3's body
// clips only turn the limb joints, so they still work). Plain text, written
// by tools/gh2/lengths.py:
//
//   # comments
//   band3-lengths 1
//   bone_pelvis.mesh 0.0000 1.1300 36.8500
//   bone_L-upperArm.mesh 9.5700 0.0000 0.0000
//
// The first line that isn't blank or a comment is the magic line; after it,
// each line is a joint and its local translation x y z (inches, in its
// parent's frame). A malformed line is skipped and counted; a file without the
// magic line gives nothing. Pure logic, tested in
// tests/custom_character_lengths_test.cpp.

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace band3::custom_character_lengths {

inline constexpr std::string_view kMagic = "band3-lengths 1";
inline constexpr std::string_view kExtension = ".lengths";
inline constexpr size_t kMaxJoints = 96;
inline constexpr size_t kMaxJointName = 48;
// an offset farther than this (inches) from its parent isn't a body's
inline constexpr float kMaxOffset = 120.0f;

struct Joint {
    std::string name;  // a skeleton Trans, e.g. bone_L-upperArm.mesh
    float x = 0, y = 0, z = 0;
};

struct Parsed {
    bool magic = false;
    std::vector<Joint> joints;
    size_t bad_lines = 0;
};

namespace detail {
inline std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// the next space/tab separated word of s, taken off it
inline std::string_view Word(std::string_view& s) {
    s = Trim(s);
    size_t n = 0;
    while (n < s.size() && s[n] != ' ' && s[n] != '\t') n++;
    std::string_view w = s.substr(0, n);
    s.remove_prefix(n);
    return w;
}

// a plain decimal number: optional sign, digits with at most one point, an
// optional exponent (no inf, nan or hex)
inline std::optional<float> Number(std::string_view w) {
    if (w.empty() || w.size() > 32) return std::nullopt;
    size_t i = 0;
    if (w[i] == '+' || w[i] == '-') i++;
    size_t digits = 0, points = 0;
    for (; i < w.size() && w[i] != 'e' && w[i] != 'E'; i++) {
        if (w[i] == '.') {
            if (++points > 1) return std::nullopt;
        } else if (w[i] >= '0' && w[i] <= '9') {
            digits++;
        } else {
            return std::nullopt;
        }
    }
    if (!digits) return std::nullopt;
    if (i < w.size()) {  // exponent
        i++;
        if (i < w.size() && (w[i] == '+' || w[i] == '-')) i++;
        if (i == w.size()) return std::nullopt;
        for (; i < w.size(); i++) {
            if (w[i] < '0' || w[i] > '9') return std::nullopt;
        }
    }
    const double v = std::strtod(std::string(w).c_str(), nullptr);
    if (!std::isfinite(v)) return std::nullopt;
    return static_cast<float>(v);
}
}  // namespace detail

// bone_<letters, digits, _ and -, at least one>.mesh, at most kMaxJointName
inline bool IsJointName(std::string_view s) {
    constexpr std::string_view kPrefix = "bone_", kSuffix = ".mesh";
    if (s.size() > kMaxJointName || s.size() <= kPrefix.size() + kSuffix.size()) return false;
    if (!s.starts_with(kPrefix) || !s.ends_with(kSuffix)) return false;
    for (char c : s.substr(kPrefix.size(), s.size() - kPrefix.size() - kSuffix.size())) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// one "name x y z" line
inline std::optional<Joint> ParseLine(std::string_view line) {
    std::string_view rest = line;
    const std::string_view name = detail::Word(rest);
    if (!IsJointName(name)) return std::nullopt;
    Joint j;
    j.name = std::string(name);
    float* out[3] = {&j.x, &j.y, &j.z};
    for (float* o : out) {
        const auto v = detail::Number(detail::Word(rest));
        if (!v || std::fabs(*v) > kMaxOffset) return std::nullopt;
        *o = *v;
    }
    if (!detail::Trim(rest).empty()) return std::nullopt;
    return j;
}

// a whole file; a joint named twice keeps its first line (the later ones
// count as bad), and at most kMaxJoints are kept
inline Parsed Parse(std::string_view text) {
    Parsed p;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        line = detail::Trim(line);
        if (line.empty() || line.front() == '#') continue;
        if (!p.magic) {
            if (line != kMagic) return Parsed{};
            p.magic = true;
            continue;
        }
        auto j = ParseLine(line);
        bool dup = false;
        if (j) {
            for (const Joint& k : p.joints) dup = dup || k.name == j->name;
        }
        if (!j || dup || p.joints.size() >= kMaxJoints) {
            p.bad_lines++;
            continue;
        }
        p.joints.push_back(std::move(*j));
    }
    return p;
}

// the sidecar's path in the game folder for a custom character's scene name
inline std::string SidecarPath(std::string_view folder, std::string_view prefab) {
    return std::string(folder) + "/gen/" + std::string(prefab) + std::string(kExtension);
}

}  // namespace band3::custom_character_lengths
