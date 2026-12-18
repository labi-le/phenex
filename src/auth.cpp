#include "auth.hpp"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace phenex {

bool constant_time_equals(std::string_view left, std::string_view right) noexcept {
    const std::size_t length = std::max(left.size(), right.size());
    unsigned int difference = left.size() == right.size() ? 0U : 1U;
    for (std::size_t index = 0; index < length; ++index) {
        const auto left_byte = index < left.size() ? static_cast<unsigned char>(left[index]) : 0U;
        const auto right_byte =
            index < right.size() ? static_cast<unsigned char>(right[index]) : 0U;
        difference |= static_cast<unsigned int>(left_byte ^ right_byte);
    }
    return difference == 0U;
}

bool authorization_matches(std::string_view authorization, std::string_view api_key) noexcept {
    constexpr std::string_view scheme = "Bearer ";
    const std::size_t expected_size = scheme.size() + api_key.size();
    const std::size_t length = std::max(authorization.size(), expected_size);
    unsigned int difference = authorization.size() == expected_size ? 0U : 1U;
    for (std::size_t index = 0; index < length; ++index) {
        const auto actual =
            index < authorization.size() ? static_cast<unsigned char>(authorization[index]) : 0U;
        unsigned char expected = 0U;
        if (index < scheme.size()) {
            expected = static_cast<unsigned char>(scheme[index]);
        } else if (index < expected_size) {
            expected = static_cast<unsigned char>(api_key[index - scheme.size()]);
        }
        difference |= static_cast<unsigned int>(actual ^ expected);
    }
    return difference == 0U;
}

}  // namespace phenex
