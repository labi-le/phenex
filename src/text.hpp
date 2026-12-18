#ifndef PHENEX_TEXT_HPP
#define PHENEX_TEXT_HPP

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

namespace phenex {

inline std::string lowercase_ascii(std::string_view input) {
    std::string output(input);
    for (char& ch : output) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return output;
}

inline bool is_ascii_space(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

inline bool is_blank(std::string_view input) noexcept {
    return std::ranges::all_of(input, [](char ch) { return is_ascii_space(ch); });
}

inline std::size_t utf8_codepoint_count(std::string_view input) noexcept {
    std::size_t count = 0;
    for (const char ch : input) {
        if ((static_cast<unsigned char>(ch) & 0xC0U) != 0x80U) {
            ++count;
        }
    }
    return count;
}

}  // namespace phenex

#endif
