#pragma once

#include <string_view>

// The overshell's character list in sections (character_sections.cpp)
namespace band3::character_sections {

// a section header's title, for Locale::Localize's fallback; null for a token
// that isn't one
const char* FallbackName(std::string_view token);

}
