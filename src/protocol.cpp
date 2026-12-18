#include "protocol.hpp"

#include "text.hpp"
#include "yyjson.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phenex {
namespace {

struct DocDeleter {
    void operator()(yyjson_doc* doc) const noexcept {
        yyjson_doc_free(doc);
    }
};

using DocPtr = std::unique_ptr<yyjson_doc, DocDeleter>;

std::string join_values(const std::vector<std::string>& values) {
    std::string output;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index > 0) {
            output += ", ";
        }
        output += values[index];
    }
    return output;
}

std::string json_string_value(yyjson_val* value) {
    const char* data = yyjson_get_str(value);
    if (data == nullptr) {
        return {};
    }
    return {data, yyjson_get_len(value)};
}

void append_json_quoted(std::string& output, std::string_view value) {
    output.push_back('"');
    for (const char raw : value) {
        const auto ch = static_cast<unsigned char>(raw);
        switch (ch) {
        case '"':
            output += "\\\"";
            break;
        case '\\':
            output += "\\\\";
            break;
        case '\b':
            output += "\\b";
            break;
        case '\f':
            output += "\\f";
            break;
        case '\n':
            output += "\\n";
            break;
        case '\r':
            output += "\\r";
            break;
        case '\t':
            output += "\\t";
            break;
        default:
            if (ch < 0x20U) {
                constexpr std::string_view digits = "0123456789abcdef";
                output += "\\u00";
                output.push_back(digits[static_cast<std::size_t>((ch >> 4U) & 0x0FU)]);
                output.push_back(digits[static_cast<std::size_t>(ch & 0x0FU)]);
            } else {
                output.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    output.push_back('"');
}

bool parse_number(yyjson_val* value, double& output) {
    if (!yyjson_is_num(value)) {
        return false;
    }
    output = yyjson_get_num(value);
    return std::isfinite(output);
}

Status parse_input_value(yyjson_val* root, std::string& input) {
    yyjson_val* input_value = yyjson_obj_get(root, "input");
    if (!yyjson_is_str(input_value)) {
        return "input must be a non-empty string";
    }
    const std::string value = json_string_value(input_value);
    if (value.empty() || is_blank(value)) {
        return "input must be a non-empty string";
    }
    input = normalize_cyrillic_mixed_case(value);
    return std::nullopt;
}

Status parse_voice_value(yyjson_val* root, const Synthesizer& model, std::string& voice) {
    voice = model.voices().empty() ? std::string("vivian") : model.voices().front();
    yyjson_val* voice_value = yyjson_obj_get(root, "voice");
    if (voice_value != nullptr && !yyjson_is_null(voice_value)) {
        if (!yyjson_is_str(voice_value)) {
            return "voice must be a string";
        }
        const std::string raw_voice = json_string_value(voice_value);
        if (!raw_voice.empty()) {
            voice = lowercase_ascii(raw_voice);
        }
    }
    if (!model.supports_voice(voice)) {
        return "unsupported voice: " + voice + "; supported: " + join_values(model.voices());
    }
    return std::nullopt;
}

Status parse_language_value(yyjson_val* root, const Synthesizer& model, std::string& language) {
    language = "auto";
    yyjson_val* language_value = yyjson_obj_get(root, "language");
    if (language_value != nullptr && !yyjson_is_null(language_value)) {
        if (!yyjson_is_str(language_value)) {
            return "language must be a string";
        }
        const std::string raw_language = json_string_value(language_value);
        if (!raw_language.empty()) {
            language = lowercase_ascii(raw_language);
        }
    }
    if (!model.supports_language(language)) {
        return "unsupported language: " + language
               + "; supported: " + join_values(model.languages());
    }
    return std::nullopt;
}

Status parse_instructions_value(yyjson_val* root, std::optional<std::string>& instructions) {
    instructions.reset();
    yyjson_val* instructions_value = yyjson_obj_get(root, "instructions");
    if (instructions_value == nullptr || yyjson_is_null(instructions_value)) {
        return std::nullopt;
    }
    if (!yyjson_is_str(instructions_value)) {
        return "instructions must be a string";
    }
    std::string value = json_string_value(instructions_value);
    if (!value.empty()) {
        instructions = std::move(value);
    }
    return std::nullopt;
}

Status parse_format_value(yyjson_val* root, std::string& response_format) {
    response_format = "wav";
    yyjson_val* format_value = yyjson_obj_get(root, "response_format");
    if (format_value != nullptr && !yyjson_is_null(format_value)) {
        if (!yyjson_is_str(format_value)) {
            return "unsupported response_format; supported: wav, pcm";
        }
        std::string value = json_string_value(format_value);
        if (!value.empty()) {
            response_format = std::move(value);
        }
    }
    if (response_format != "wav" && response_format != "pcm") {
        return "unsupported response_format; supported: wav, pcm";
    }
    return std::nullopt;
}

Status parse_temperature_value(yyjson_val* root, std::optional<float>& temperature) {
    temperature.reset();
    yyjson_val* temperature_value = yyjson_obj_get(root, "temperature");
    if (temperature_value == nullptr || yyjson_is_null(temperature_value)) {
        return std::nullopt;
    }
    double value = 0.0;
    if (!parse_number(temperature_value, value) || value < 0.0 || value > 2.0) {
        return "temperature must be a number between 0 and 2";
    }
    temperature = static_cast<float>(value);
    return std::nullopt;
}

Status parse_top_p_value(yyjson_val* root, std::optional<float>& top_p) {
    top_p.reset();
    yyjson_val* top_p_value = yyjson_obj_get(root, "top_p");
    if (top_p_value == nullptr || yyjson_is_null(top_p_value)) {
        return std::nullopt;
    }
    double value = 0.0;
    if (!parse_number(top_p_value, value) || value <= 0.0 || value > 1.0) {
        return "top_p must be a number greater than 0 and at most 1";
    }
    top_p = static_cast<float>(value);
    return std::nullopt;
}

Status parse_repetition_penalty_value(yyjson_val* root, std::optional<float>& repetition_penalty) {
    repetition_penalty.reset();
    yyjson_val* penalty_value = yyjson_obj_get(root, "repetition_penalty");
    if (penalty_value == nullptr || yyjson_is_null(penalty_value)) {
        return std::nullopt;
    }
    double value = 0.0;
    if (!parse_number(penalty_value, value) || value <= 0.0 || value > 10.0) {
        return "repetition_penalty must be a number greater than 0 and at most 10";
    }
    repetition_penalty = static_cast<float>(value);
    return std::nullopt;
}

Status parse_seed_value(yyjson_val* root, std::optional<std::int64_t>& seed) {
    seed.reset();
    const yyjson_val* seed_value = yyjson_obj_get(root, "seed");
    if (seed_value == nullptr || yyjson_is_null(seed_value)) {
        return std::nullopt;
    }
    if (!yyjson_is_sint(seed_value) && !yyjson_is_uint(seed_value)) {
        return "seed must be an integer";
    }
    std::uint64_t bits = 0;
    if (yyjson_is_uint(seed_value)) {
        bits = yyjson_get_uint(seed_value);
    } else {
        bits = static_cast<std::uint64_t>(yyjson_get_sint(seed_value));
    }
    seed = static_cast<std::int64_t>(bits & 0x7FFFFFFFFFFFFFFFULL);
    return std::nullopt;
}

Status parse_max_tokens_value(yyjson_val* root, const SpeechRequest& request, int& max_new_tokens) {
    const yyjson_val* max_tokens_value = yyjson_obj_get(root, "max_new_tokens");
    if (max_tokens_value == nullptr || yyjson_is_null(max_tokens_value)) {
        const std::size_t input_len = utf8_codepoint_count(request.input);
        const std::size_t instructions_len =
            request.instructions.has_value() ? utf8_codepoint_count(request.instructions.value())
                                             : 0;
        const std::size_t estimate = (3U * input_len) + (instructions_len / 2U) + 128U;
        max_new_tokens =
            static_cast<int>(std::min<std::size_t>(4096, std::max<std::size_t>(256, estimate)));
        return std::nullopt;
    }
    if (!yyjson_is_sint(max_tokens_value) && !yyjson_is_uint(max_tokens_value)) {
        return "max_new_tokens must be an integer";
    }
    if (yyjson_is_uint(max_tokens_value)) {
        const std::uint64_t value = yyjson_get_uint(max_tokens_value);
        if (value < 16) {
            max_new_tokens = 16;
        } else if (value > 4096) {
            max_new_tokens = 4096;
        } else {
            max_new_tokens = static_cast<int>(value);
        }
    } else {
        const std::int64_t value = yyjson_get_sint(max_tokens_value);
        if (value < 16) {
            max_new_tokens = 16;
        } else if (value > 4096) {
            max_new_tokens = 4096;
        } else {
            max_new_tokens = static_cast<int>(value);
        }
    }
    return std::nullopt;
}

}  // namespace

std::string
json_error(std::string_view message, std::string_view type, std::optional<std::string_view> code) {
    std::string output;
    output.reserve(128 + message.size() + type.size());
    output += R"({"error":{"message":)";
    append_json_quoted(output, message);
    output += R"(,"type":)";
    append_json_quoted(output, type);
    output += R"(,"param":null,"code":)";
    if (code.has_value()) {
        append_json_quoted(output, code.value());
    } else {
        output += "null";
    }
    output += "}}";
    return output;
}

std::string health_json() {
    return R"({"status":"ok"})";
}

std::string models_json() {
    return R"({"object":"list","data":[{"id":"tts","object":"model","created":0,"owned_by":"tts"}]})";
}

Result<SpeechRequest> parse_speech_request(std::string_view body, const Synthesizer& model) {
    const DocPtr document(yyjson_read(body.data(), body.size(), YYJSON_READ_NOFLAG));
    if (!document) {
        return Result<SpeechRequest>::failure("request body must be valid JSON");
    }
    yyjson_val* root = yyjson_doc_get_root(document.get());
    if (!yyjson_is_obj(root)) {
        return Result<SpeechRequest>::failure("request body must be a JSON object");
    }

    SpeechRequest request;
    if (auto status = parse_input_value(root, request.input); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_voice_value(root, model, request.voice); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_language_value(root, model, request.language); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_instructions_value(root, request.instructions); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_format_value(root, request.response_format); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_temperature_value(root, request.temperature); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_top_p_value(root, request.top_p); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_repetition_penalty_value(root, request.repetition_penalty);
        status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_seed_value(root, request.seed); status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    if (auto status = parse_max_tokens_value(root, request, request.max_new_tokens);
        status.has_value()) {
        return Result<SpeechRequest>::failure(status.value());
    }
    return Result<SpeechRequest>::success(std::move(request));
}

}  // namespace phenex
