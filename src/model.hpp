#ifndef PHENEX_MODEL_HPP
#define PHENEX_MODEL_HPP

#include "result.hpp"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct qt_context;

namespace phenex {

struct ModelPaths {
    std::string talker;
    std::string codec;
};

struct SpeechRequest {
    std::string input;
    std::string voice;
    std::string language;
    std::optional<std::string> instructions;
    std::string response_format;
    std::optional<float> temperature;
    std::optional<float> top_p;
    std::optional<float> repetition_penalty;
    std::optional<std::int64_t> seed;
    int max_new_tokens = 2048;
};

struct SpeechAudio {
    std::string data;
    std::string content_type;
    int sample_rate = 24000;
    bool is_pcm = false;
};

class Synthesizer {
public:
    struct ContextDeleter {
        void operator()(qt_context* context) const noexcept;
    };

    [[nodiscard]] static Status create(const ModelPaths& paths,
                                       std::unique_ptr<Synthesizer>& output);

    Synthesizer(std::unique_ptr<qt_context, ContextDeleter> context,
                std::vector<std::string> voices,
                std::vector<std::string> languages);
    ~Synthesizer();

    Synthesizer(const Synthesizer&) = delete;
    Synthesizer& operator=(const Synthesizer&) = delete;
    Synthesizer(Synthesizer&&) = delete;
    Synthesizer& operator=(Synthesizer&&) = delete;

    [[nodiscard]] const std::vector<std::string>& voices() const noexcept {
        return voices_;
    }

    [[nodiscard]] const std::vector<std::string>& languages() const noexcept {
        return languages_;
    }

    [[nodiscard]] bool supports_voice(std::string_view voice) const noexcept;
    [[nodiscard]] bool supports_language(std::string_view language) const noexcept;
    [[nodiscard]] Status warmup();
    [[nodiscard]] Result<SpeechAudio> synthesize(const SpeechRequest& request);

private:
    std::unique_ptr<qt_context, ContextDeleter> context_;
    std::vector<std::string> voices_;
    std::vector<std::string> languages_;
    std::mutex synthesis_mutex_;
};

[[nodiscard]] Result<ModelPaths> locate_model(const std::string& model_dir);

}  // namespace phenex

#endif
