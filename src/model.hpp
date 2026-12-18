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
struct qt_voice_ref;

namespace phenex {

struct ModelPaths {
    std::string model_dir;
    std::string talker;
    std::string codec;
    std::optional<std::string> ref_audio;
    std::optional<std::string> ref_text;
    std::optional<std::string> voice_aliases;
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
                std::vector<std::string> languages,
                bool base_mode = false,
                std::string ref_text = {},
                const qt_voice_ref* voice_ref = nullptr);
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
    [[nodiscard]] Result<std::vector<float>> synthesize_samples(const SpeechRequest& request,
                                                                const std::string& text,
                                                                int max_new_tokens,
                                                                std::optional<std::int64_t> seed,
                                                                int& sample_rate);

    std::unique_ptr<qt_context, ContextDeleter> context_;
    std::vector<std::string> voices_;
    std::vector<std::string> languages_;

    struct VoiceRefState {
        float* spk_emb = nullptr;
        int spk_dim = 0;
        std::int32_t* codes = nullptr;
        int ref_T = 0;
    };

    std::string ref_text_;
    VoiceRefState voice_ref_;
    bool base_mode_ = false;
    std::mutex synthesis_mutex_;
};

[[nodiscard]] Result<ModelPaths> locate_model(const std::string& model_dir);

}  // namespace phenex

#endif
