#include "model.hpp"

#include "audio.hpp"
#include "qwen.h"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace phenex {
namespace {

struct ModelCandidate {
    std::string path;
    std::uintmax_t size = 0;
};

bool ends_with_gguf(std::string_view name) {
    return name.size() >= 5 && lowercase_ascii(name.substr(name.size() - 5)) == ".gguf";
}

std::string pick_largest(const std::vector<ModelCandidate>& candidates) {
    const auto best = std::ranges::max_element(candidates, {}, &ModelCandidate::size);
    return best->path;
}

}  // namespace

void Synthesizer::ContextDeleter::operator()(qt_context* context) const noexcept {
    if (context != nullptr) {
        qt_free(context);
    }
}

Status Synthesizer::create(const ModelPaths& paths, std::unique_ptr<Synthesizer>& output) {
    output.reset();
    struct qt_init_params params{};
    qt_init_default_params(&params);
    params.talker_path = paths.talker.c_str();
    params.codec_path = paths.codec.c_str();
    params.use_fa = true;
    params.max_batch = 1;
    params.codec_chunk_sec = 0.0F;
    params.device = nullptr;

    qt_context* raw = qt_init(&params);
    if (raw == nullptr) {
        std::string message = qt_last_error();
        if (message.empty()) {
            message = "qt_init failed";
        }
        return "failed to load model: " + message;
    }

    std::unique_ptr<qt_context, ContextDeleter> context(raw);
    std::vector<std::string> voices;
    const int speaker_count = qt_n_speakers(raw);
    for (int index = 0; index < speaker_count; ++index) {
        const char* name = qt_speaker_name(raw, index);
        if (name != nullptr) {
            voices.emplace_back(name);
        }
    }
    if (voices.empty()) {
        return "loaded model has no speakers";
    }
    std::ranges::sort(voices);
    voices.erase(std::ranges::unique(voices).begin(), voices.end());

    std::vector<std::string> languages;
    languages.emplace_back("auto");
    const int language_count = qt_n_languages(raw);
    for (int index = 0; index < language_count; ++index) {
        const char* name = qt_language_name(raw, index);
        if (name != nullptr) {
            languages.emplace_back(name);
        }
    }
    std::ranges::sort(languages);
    languages.erase(std::ranges::unique(languages).begin(), languages.end());

    output =
        std::make_unique<Synthesizer>(std::move(context), std::move(voices), std::move(languages));
    return std::nullopt;
}

Synthesizer::Synthesizer(std::unique_ptr<qt_context, ContextDeleter> context,
                         std::vector<std::string> voices,
                         std::vector<std::string> languages)
    : context_(std::move(context)),
      voices_(std::move(voices)),
      languages_(std::move(languages)) {}

Synthesizer::~Synthesizer() = default;

bool Synthesizer::supports_voice(std::string_view voice) const noexcept {
    return std::ranges::any_of(voices_, [voice](const std::string& item) {
        return std::string_view(item) == voice;
    });
}

bool Synthesizer::supports_language(std::string_view language) const noexcept {
    return std::ranges::any_of(languages_, [language](const std::string& item) {
        return std::string_view(item) == language;
    });
}

Status Synthesizer::warmup() {
    SpeechRequest request;
    request.input = "ok";
    request.voice = voices_.front();
    request.language = "auto";
    request.response_format = "pcm";
    request.max_new_tokens = 16;
    auto result = synthesize(request);
    if (!result.value.has_value()) {
        return result.error;
    }
    return std::nullopt;
}

Result<SpeechAudio> Synthesizer::synthesize(const SpeechRequest& request) {
    struct qt_tts_params params{};
    qt_tts_default_params(&params);
    params.text = request.input.c_str();
    params.lang = request.language.c_str();
    params.speaker = request.voice.c_str();
    if (request.instructions.has_value() && !request.instructions.value().empty()) {
        params.instruct = request.instructions.value().c_str();
    }
    params.max_new_tokens = request.max_new_tokens;
    params.seed = request.seed.value_or(-1);
    if (request.temperature.has_value()) {
        params.temperature = request.temperature.value();
        if (request.temperature.value() == 0.0F) {
            params.subtalker_temperature = 0.0F;
        }
    }
    if (request.top_p.has_value()) {
        params.top_p = request.top_p.value();
    }
    if (request.repetition_penalty.has_value()) {
        params.repetition_penalty = request.repetition_penalty.value();
    }

    struct qt_audio audio{};
    auto status = QT_STATUS_OK;
    {
        const std::scoped_lock lock(synthesis_mutex_);
        status = qt_synthesize(context_.get(), &params, &audio);
    }

    struct AudioGuard {
        explicit AudioGuard(struct qt_audio* target)
            : audio(target) {}
        struct qt_audio* audio;

        ~AudioGuard() {
            qt_audio_free(audio);
        }

        AudioGuard(const AudioGuard&) = delete;
        AudioGuard& operator=(const AudioGuard&) = delete;
        AudioGuard(AudioGuard&&) = delete;
        AudioGuard& operator=(AudioGuard&&) = delete;
    };

    const AudioGuard guard(&audio);

    if (status != QT_STATUS_OK) {
        std::string message = qt_last_error();
        if (message.empty()) {
            message = "qt_synthesize failed";
        }
        return Result<SpeechAudio>::failure("synthesis failed: " + message);
    }
    if (audio.samples == nullptr || audio.n_samples <= 0) {
        return Result<SpeechAudio>::failure("synthesis failed: no audio produced");
    }
    if (audio.channels != 1) {
        return Result<SpeechAudio>::failure("synthesis failed: unsupported channel count");
    }

    const auto sample_count = static_cast<std::size_t>(audio.n_samples);
    const std::span<const float> samples(audio.samples, sample_count);
    for (const float sample : samples) {
        if (!std::isfinite(sample)) {
            return Result<SpeechAudio>::failure("synthesis failed: audio contains NaN or infinity");
        }
    }

    SpeechAudio result;
    result.sample_rate = audio.sample_rate > 0 ? audio.sample_rate : 24000;
    result.is_pcm = request.response_format == "pcm";
    const std::span<const float> trimmed = trim_trailing_silence(samples, result.sample_rate);
    if (result.is_pcm) {
        result.data = encode_pcm16(trimmed);
        result.content_type = "audio/pcm";
    } else {
        result.data = encode_wav_pcm16(trimmed, result.sample_rate);
        result.content_type = "audio/wav";
    }
    return Result<SpeechAudio>::success(std::move(result));
}

Result<ModelPaths> locate_model(const std::string& model_dir) {
    std::error_code error;
    if (!std::filesystem::is_directory(model_dir, error) || error) {
        return Result<ModelPaths>::failure("model directory does not exist: " + model_dir);
    }

    std::vector<ModelCandidate> talkers;
    std::vector<ModelCandidate> codecs;
    std::vector<ModelCandidate> all;

    std::filesystem::directory_iterator iterator(model_dir, error);
    if (error) {
        return Result<ModelPaths>::failure("cannot read model directory: " + model_dir);
    }
    const std::filesystem::directory_iterator end;
    for (; iterator != end; iterator.increment(error)) {
        if (error) {
            return Result<ModelPaths>::failure("cannot read model directory: " + model_dir);
        }
        const std::filesystem::directory_entry& entry = *iterator;
        const std::string name = entry.path().filename().string();
        if (!ends_with_gguf(name)) {
            continue;
        }
        std::error_code entry_error;
        if (!entry.is_regular_file(entry_error) || entry_error) {
            continue;
        }
        const std::uintmax_t size = entry.file_size(entry_error);
        ModelCandidate candidate{.path = entry.path().string(), .size = entry_error ? 0 : size};
        all.push_back(candidate);
        const std::string lower_name = lowercase_ascii(name);
        if (lower_name.find("tokenizer") != std::string::npos
            || lower_name.find("codec") != std::string::npos) {
            codecs.push_back(std::move(candidate));
        } else if (lower_name.find("talker") != std::string::npos) {
            talkers.push_back(std::move(candidate));
        }
    }

    if ((talkers.empty() || codecs.empty()) && all.size() == 2) {
        if (all[0].size < all[1].size) {
            std::swap(all[0], all[1]);
        }
        talkers.clear();
        codecs.clear();
        talkers.push_back(all[0]);
        codecs.push_back(all[1]);
    }

    if (talkers.empty() || codecs.empty()) {
        return Result<ModelPaths>::failure("could not find talker and codec GGUF files in "
                                           + model_dir);
    }

    ModelPaths paths;
    paths.talker = pick_largest(talkers);
    paths.codec = pick_largest(codecs);
    return Result<ModelPaths>::success(std::move(paths));
}

}  // namespace phenex
