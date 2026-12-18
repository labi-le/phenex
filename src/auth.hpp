#ifndef PHENEX_AUTH_HPP
#define PHENEX_AUTH_HPP

#include <string_view>

namespace phenex {

[[nodiscard]] bool constant_time_equals(std::string_view left, std::string_view right) noexcept;
[[nodiscard]] bool authorization_matches(std::string_view authorization,
                                         std::string_view api_key) noexcept;

}  // namespace phenex

#endif
