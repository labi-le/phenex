#ifndef PHENEX_TEXT_HPP
#define PHENEX_TEXT_HPP

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace phenex {

namespace detail {

struct Utf8Codepoint {
    char32_t value = 0;
    std::size_t length = 0;
};

inline Utf8Codepoint decode_utf8(std::string_view input, std::size_t offset) noexcept {
    const auto first = static_cast<unsigned char>(input[offset]);
    if (first < 0x80U) {
        return {.value = static_cast<char32_t>(first), .length = 1U};
    }
    std::size_t length = 0U;
    char32_t value = 0;
    if ((first & 0xE0U) == 0xC0U) {
        length = 2U;
        value = static_cast<char32_t>(first & 0x1FU);
    } else if ((first & 0xF0U) == 0xE0U) {
        length = 3U;
        value = static_cast<char32_t>(first & 0x0FU);
    } else if ((first & 0xF8U) == 0xF0U) {
        length = 4U;
        value = static_cast<char32_t>(first & 0x07U);
    } else {
        return {.value = 0xFFFDU, .length = 1U};
    }
    if (length > input.size() - offset) {
        return {.value = 0xFFFDU, .length = 1U};
    }
    for (std::size_t index = 1U; index < length; ++index) {
        const auto next = static_cast<unsigned char>(input[offset + index]);
        if ((next & 0xC0U) != 0x80U) {
            return {.value = 0xFFFDU, .length = 1U};
        }
        value = static_cast<char32_t>((value << 6U) | static_cast<char32_t>(next & 0x3FU));
    }
    return {.value = value, .length = length};
}

constexpr bool is_cyrillic_uppercase(char32_t value) noexcept {
    return (value >= 0x0410 && value <= 0x042F) || value == 0x0401;
}

constexpr bool is_cyrillic_lowercase(char32_t value) noexcept {
    return (value >= 0x0430 && value <= 0x044F) || value == 0x0451;
}

constexpr bool is_cyrillic_letter(char32_t value) noexcept {
    return is_cyrillic_uppercase(value) || is_cyrillic_lowercase(value);
}

constexpr bool is_combining_mark(char32_t value) noexcept {
    return value >= 0x0300 && value <= 0x036F;
}

constexpr char32_t lowercase_cyrillic(char32_t value) noexcept {
    return value == 0x0401 ? 0x0451 : value + 0x20;
}

}  // namespace detail

inline std::string lowercase_ascii(std::string_view input) {
    std::string output(input);
    for (char& ch : output) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return output;
}

inline std::string normalize_cyrillic_mixed_case(std::string_view input) {
    std::string output(input);
    std::size_t index = 0U;
    while (index < input.size()) {
        const auto codepoint = detail::decode_utf8(input, index);
        if (!detail::is_cyrillic_letter(codepoint.value)
            && !detail::is_combining_mark(codepoint.value)) {
            index += codepoint.length;
            continue;
        }
        const std::size_t word_start = index;
        bool has_lowercase = false;
        while (index < input.size()) {
            const auto word_codepoint = detail::decode_utf8(input, index);
            if (detail::is_cyrillic_lowercase(word_codepoint.value)) {
                has_lowercase = true;
            } else if (!detail::is_cyrillic_letter(word_codepoint.value)
                       && !detail::is_combining_mark(word_codepoint.value)) {
                break;
            }
            index += word_codepoint.length;
        }
        if (!has_lowercase) {
            continue;
        }
        bool seen_letter = false;
        std::size_t position = word_start;
        while (position < index) {
            const auto word_codepoint = detail::decode_utf8(input, position);
            if (detail::is_cyrillic_letter(word_codepoint.value)) {
                if (seen_letter) {
                    if (detail::is_cyrillic_uppercase(word_codepoint.value)) {
                        const char32_t lower = detail::lowercase_cyrillic(word_codepoint.value);
                        output[position] = static_cast<char>(0xC0U | ((lower >> 6U) & 0x1FU));
                        output[position + 1U] = static_cast<char>(0x80U | (lower & 0x3FU));
                    }
                } else {
                    seen_letter = true;
                }
            }
            position += word_codepoint.length;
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

namespace detail {

constexpr bool is_codepoint_space(char32_t value) noexcept {
    return value == U' ' || value == U'\t' || value == U'\n' || value == U'\r' || value == U'\f'
           || value == U'\v';
}

constexpr bool is_sentence_terminator(char32_t value) noexcept {
    return value == U'.' || value == U'!' || value == U'?' || value == U'\u2026' || value == U'\n';
}

constexpr bool is_clause_separator(char32_t value) noexcept {
    return value == U',' || value == U';' || value == U':' || value == U'\u2014';
}

inline std::string_view trim_ascii_view(std::string_view input) noexcept {
    std::size_t start = 0U;
    while (start < input.size() && is_ascii_space(input[start])) {
        ++start;
    }
    std::size_t end = input.size();
    while (end > start && is_ascii_space(input[end - 1U])) {
        --end;
    }
    return input.substr(start, end - start);
}

struct CodepointInfo {
    std::size_t offset = 0U;
    char32_t value = 0;
};

inline std::vector<CodepointInfo> decode_codepoints(std::string_view input) {
    std::vector<CodepointInfo> result;
    result.reserve(input.size());
    std::size_t offset = 0U;
    while (offset < input.size()) {
        const Utf8Codepoint decoded = decode_utf8(input, offset);
        result.push_back(CodepointInfo{.offset = offset, .value = decoded.value});
        offset += decoded.length;
    }
    return result;
}

inline std::vector<std::string> split_overlong_sentence(std::string_view sentence,
                                                        std::size_t limit) {
    std::vector<std::string> pieces;
    const std::vector<CodepointInfo> codepoints = decode_codepoints(sentence);
    const std::size_t total = codepoints.size();
    std::size_t start = 0U;
    while (start < total) {
        while (start < total && is_codepoint_space(codepoints[start].value)) {
            ++start;
        }
        if (start >= total) {
            break;
        }
        std::size_t end = total;
        if (total - start > limit) {
            end = start + limit;
            while (end > start + 1U && end < total && is_combining_mark(codepoints[end].value)) {
                --end;
            }
            bool cut_found = false;
            for (std::size_t index = end; index > start + 1U; --index) {
                const std::size_t position = index - 1U;
                if (is_clause_separator(codepoints[position].value)) {
                    end = position + 1U;
                    cut_found = true;
                    break;
                }
            }
            if (!cut_found) {
                for (std::size_t index = end; index > start + 1U; --index) {
                    const std::size_t position = index - 1U;
                    if (is_codepoint_space(codepoints[position].value)) {
                        end = position;
                        break;
                    }
                }
            }
            while (end < total && end > start && is_combining_mark(codepoints[end].value)) {
                --end;
            }
            if (end <= start) {
                end = start + 1U;
                while (end < total && is_combining_mark(codepoints[end].value)) {
                    ++end;
                }
            }
        }
        const std::size_t byte_start = codepoints[start].offset;
        const std::size_t byte_end = end < total ? codepoints[end].offset : sentence.size();
        const std::string_view piece =
            trim_ascii_view(sentence.substr(byte_start, byte_end - byte_start));
        if (!piece.empty()) {
            pieces.emplace_back(piece);
        }
        start = end;
    }
    return pieces;
}

}  // namespace detail

inline std::vector<std::string> split_text_chunks(std::string_view text,
                                                  std::size_t max_chars = 220U) {
    if (utf8_codepoint_count(text) <= max_chars) {
        return {std::string(text)};
    }
    const std::size_t limit = std::max<std::size_t>(1U, max_chars);
    const std::vector<detail::CodepointInfo> codepoints = detail::decode_codepoints(text);
    std::vector<std::string_view> sentences;
    std::size_t sentence_start = 0U;
    for (std::size_t index = 0U; index < codepoints.size(); ++index) {
        if (!detail::is_sentence_terminator(codepoints[index].value)) {
            continue;
        }
        const bool at_end = index + 1U >= codepoints.size();
        const bool followed_by_whitespace =
            !at_end && detail::is_codepoint_space(codepoints[index + 1U].value);
        if (!at_end && !followed_by_whitespace) {
            continue;
        }
        const std::size_t byte_start =
            sentence_start < codepoints.size() ? codepoints[sentence_start].offset : text.size();
        const std::size_t byte_end = at_end ? text.size() : codepoints[index + 1U].offset;
        const std::string_view sentence =
            detail::trim_ascii_view(text.substr(byte_start, byte_end - byte_start));
        if (!sentence.empty()) {
            sentences.push_back(sentence);
        }
        sentence_start = index + 1U;
    }
    if (sentence_start < codepoints.size()) {
        const std::size_t byte_start = codepoints[sentence_start].offset;
        const std::string_view sentence =
            detail::trim_ascii_view(text.substr(byte_start, text.size() - byte_start));
        if (!sentence.empty()) {
            sentences.push_back(sentence);
        }
    }
    std::vector<std::string> chunks;
    std::string current;
    std::size_t current_count = 0U;
    for (const std::string_view sentence : sentences) {
        const std::size_t sentence_count = utf8_codepoint_count(sentence);
        if (sentence_count <= limit) {
            const std::size_t needed =
                current.empty() ? sentence_count : current_count + 1U + sentence_count;
            if (!current.empty() && needed > limit) {
                chunks.push_back(current);
                current.clear();
                current_count = 0U;
            }
            if (!current.empty()) {
                current.push_back(' ');
                ++current_count;
            }
            current.append(sentence);
            current_count += sentence_count;
            continue;
        }
        if (!current.empty()) {
            chunks.push_back(current);
            current.clear();
            current_count = 0U;
        }
        std::vector<std::string> pieces = detail::split_overlong_sentence(sentence, limit);
        for (std::size_t index = 0U; index < pieces.size(); ++index) {
            if (index + 1U == pieces.size()) {
                current = std::move(pieces[index]);
                current_count = utf8_codepoint_count(current);
            } else {
                chunks.push_back(std::move(pieces[index]));
            }
        }
    }
    if (!current.empty()) {
        chunks.push_back(std::move(current));
    }
    return chunks;
}

}  // namespace phenex

#endif
