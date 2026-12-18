#include "config.hpp"

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace phenex {
namespace {

std::optional<std::string> env_value(const char* name) {
    const char* value = ::secure_getenv(name);
    if (value == nullptr) {
        return std::nullopt;
    }
    const std::string_view view(value);
    if (view.empty()) {
        return std::nullopt;
    }
    return std::string(view);
}

bool parse_port(const std::string& text, int& port) {
    if (text.empty()) {
        return false;
    }
    int value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        const int digit = ch - '0';
        if (value > (65535 - digit) / 10) {
            return false;
        }
        value = (value * 10) + digit;
    }
    if (value < 1) {
        return false;
    }
    port = value;
    return true;
}

}  // namespace

Result<Config> load_config() {
    Config config;

    auto api_key = env_value("TTS_API_KEY");
    if (!api_key.has_value()) {
        return Result<Config>::failure("TTS_API_KEY is not set");
    }
    config.api_key = std::move(api_key.value());

    auto model_dir = env_value("PHENEX_MODEL_DIR");
    if (!model_dir.has_value()) {
        model_dir = env_value("TTS_MODEL_DIR");
    }
    config.model_dir =
        model_dir.has_value() ? std::move(model_dir.value()) : std::string("/var/lib/tts/model");

    auto host = env_value("TTS_HOST");
    config.host = host.has_value() ? std::move(host.value()) : std::string("0.0.0.0");

    config.ref_audio = env_value("PHENEX_REF_AUDIO");
    config.ref_text = env_value("PHENEX_REF_TEXT");
    config.voice_aliases = env_value("PHENEX_VOICE_ALIASES");

    auto port_text = env_value("TTS_PORT");
    if (port_text.has_value()) {
        int port = 0;
        if (!parse_port(port_text.value(), port)) {
            return Result<Config>::failure("TTS_PORT must be an integer between 1 and 65535");
        }
        config.port = port;
    }

    return Result<Config>::success(std::move(config));
}

}  // namespace phenex
