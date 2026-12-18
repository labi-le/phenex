#ifndef PHENEX_RESULT_HPP
#define PHENEX_RESULT_HPP

#include <optional>
#include <string>
#include <utility>

namespace phenex {

template<typename T>
struct Result {
    std::optional<T> value;
    std::string error;

    static Result success(T item) {
        return Result{std::optional<T>(std::move(item)), std::string{}};
    }

    static Result failure(std::string message) {
        return Result{std::nullopt, std::move(message)};
    }

    explicit operator bool() const noexcept {
        return value.has_value();
    }
};

using Status = std::optional<std::string>;

}  // namespace phenex

#endif
