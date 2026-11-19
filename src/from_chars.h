#pragma once

// std::from_chars for every number type band3 parses. Apple's C++ library
// doesn't offer the floating-point overloads on band3's minimum macOS (13.3):
// newer libc++ keeps them in its shared library, which older macOS releases
// don't have. There floats and doubles go through strtod_l in the C locale
// instead, made to read what from_chars reads: no leading whitespace or '+',
// no hexadecimal. Everywhere else, and for integers, it's std::from_chars.

#include <charconv>
#include <concepts>
#include <system_error>

#ifdef __APPLE__
#include <cerrno>
#include <cstdlib>
#include <locale.h>
#include <string>
#include <xlocale.h>
#endif

namespace band3 {

template <typename T>
std::from_chars_result FromChars(const char* first, const char* last, T& value) {
#ifdef __APPLE__
    if constexpr (std::floating_point<T>) {
        if (first == last || *first == '+' || *first == ' ' || *first == '\t' || *first == '\n' ||
            *first == '\r' || *first == '\f' || *first == '\v')
            return {first, std::errc::invalid_argument};
        // strtod reads "0x..." as hexadecimal; from_chars stops after the 0
        const char* digits = first + (*first == '-' ? 1 : 0);
        std::string text(first, last);
        if (last - digits >= 2 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X'))
            text.resize(size_t(digits - first) + 1);
        static const locale_t c_locale = newlocale(LC_ALL_MASK, "C", nullptr);
        char* end = nullptr;
        errno = 0;
        const T parsed = std::same_as<T, float> ? strtof_l(text.c_str(), &end, c_locale)
                                                : static_cast<T>(strtod_l(text.c_str(), &end, c_locale));
        if (end == text.c_str()) return {first, std::errc::invalid_argument};
        const char* const ptr = first + (end - text.c_str());
        if (errno == ERANGE) return {ptr, std::errc::result_out_of_range};
        value = parsed;
        return {ptr, std::errc()};
    } else {
        return std::from_chars(first, last, value);
    }
#else
    return std::from_chars(first, last, value);
#endif
}

}  // namespace band3
