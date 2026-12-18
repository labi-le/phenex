#ifndef PHENEX_PROTOCOL_HPP
#define PHENEX_PROTOCOL_HPP

#include "model.hpp"
#include "result.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace phenex {

[[nodiscard]] Result<SpeechRequest> parse_speech_request(std::string_view body,
                                                         const Synthesizer& model);
[[nodiscard]] std::string json_error(std::string_view message,
                                     std::string_view type = "invalid_request_error",
                                     std::optional<std::string_view> code = std::nullopt);
[[nodiscard]] std::string health_json();
[[nodiscard]] std::string models_json();

}  // namespace phenex

#endif
