#include "model.hpp"

#include "audio.hpp"
#include "qwen.h"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace phenex {
namespace {

constexpr int kSampleRate = 24000;
constexpr std::size_t kDefaultChunkChars = 220U;
constexpr std::size_t kChunkGapSamples = 4800U;
constexpr std::size_t kMaxNewTokens = 4096U;
constexpr std::size_t kMinNewTokens = 16U;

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

struct VoiceRefExtraction {
    struct qt_voice_ref value{};
    bool owned = true;
    VoiceRefExtraction() = default;

    ~VoiceRefExtraction() {
        if (owned) {
            qt_voice_ref_free(&value);
        }
    }

    VoiceRefExtraction(const VoiceRefExtraction&) = delete;
    VoiceRefExtraction& operator=(const VoiceRefExtraction&) = delete;
    VoiceRefExtraction(VoiceRefExtraction&&) = delete;
    VoiceRefExtraction& operator=(VoiceRefExtraction&&) = delete;
};

struct AudioGuard {
    explicit AudioGuard(struct qt_audio* target)
        : audio(target) {}

    ~AudioGuard() {
        qt_audio_free(audio);
    }

    AudioGuard(const AudioGuard&) = delete;
    AudioGuard& operator=(const AudioGuard&) = delete;
    AudioGuard(AudioGuard&&) = delete;
    AudioGuard& operator=(AudioGuard&&) = delete;
    struct qt_audio* audio;
};

std::string trim_trailing_whitespace(std::string text) {
    while (!text.empty() && is_ascii_space(text.back())) {
        text.pop_back();
    }
    return text;
}

std::vector<std::string> parse_voice_aliases(std::string_view raw) {
    std::vector<std::string> aliases;
    std::size_t start = 0U;
    while (start <= raw.size()) {
        const std::size_t comma = raw.find(',', start);
        const std::string_view raw_part =
            comma == std::string_view::npos ? raw.substr(start) : raw.substr(start, comma - start);
        std::size_t left = 0U;
        while (left < raw_part.size() && is_ascii_space(raw_part[left])) {
            ++left;
        }
        std::size_t right = raw_part.size();
        while (right > left && is_ascii_space(raw_part[right - 1U])) {
            --right;
        }
        if (right > left) {
            std::string name = lowercase_ascii(raw_part.substr(left, right - left));
            if (std::ranges::find(aliases, name) == aliases.end()) {
                aliases.push_back(std::move(name));
            }
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1U;
    }
    if (aliases.empty()) {
        aliases.emplace_back("default");
    }
    return aliases;
}

Result<std::string> load_reference_text(const ModelPaths& paths) {
    if (paths.ref_text.has_value()) {
        std::string text = trim_trailing_whitespace(paths.ref_text.value());
        if (text.empty()) {
            return Result<std::string>::failure("reference text is empty");
        }
        return Result<std::string>::success(std::move(text));
    }
    const std::filesystem::path text_path = std::filesystem::path(paths.model_dir) / "ref.txt";
    std::ifstream file(text_path, std::ios::binary);
    if (!file) {
        return Result<std::string>::failure("cannot open reference text: " + text_path.string());
    }
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (file.bad()) {
        return Result<std::string>::failure("cannot read reference text: " + text_path.string());
    }
    text = trim_trailing_whitespace(std::move(text));
    if (text.empty()) {
        return Result<std::string>::failure("reference text is empty: " + text_path.string());
    }
    return Result<std::string>::success(std::move(text));
}

std::string reference_audio_path(const ModelPaths& paths) {
    if (paths.ref_audio.has_value()) {
        return paths.ref_audio.value();
    }
    return (std::filesystem::path(paths.model_dir) / "ref.wav").string();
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
    const char* model_type_raw = qt_model_type(raw);
    const std::string_view model_type =
        model_type_raw != nullptr ? std::string_view(model_type_raw) : std::string_view{};
    const bool base_mode = model_type == "base";
    std::vector<std::string> voices;
    std::string ref_text;
    VoiceRefExtraction extracted;
    if (base_mode) {
        auto text_result = load_reference_text(paths);
        if (!text_result.value.has_value()) {
            return text_result.error;
        }
        ref_text = std::move(text_result.value.value());
        const std::string audio_path = reference_audio_path(paths);
        auto audio_result = read_wav_mono_file(audio_path, kSampleRate);
        if (!audio_result.value.has_value()) {
            return "failed to load reference audio: " + audio_result.error;
        }
        const std::vector<float>& reference_audio = audio_result.value.value();
        if (reference_audio.empty()) {
            return "reference audio is empty: " + audio_path;
        }
        if (reference_audio.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            return "reference audio is too long: " + audio_path;
        }
        const qt_status ref_status = qt_extract_voice_ref(raw,
                                                          reference_audio.data(),
                                                          static_cast<int>(reference_audio.size()),
                                                          &extracted.value);
        if (ref_status != QT_STATUS_OK) {
            std::string message = qt_last_error();
            if (message.empty()) {
                message = "qt_extract_voice_ref failed";
            }
            return "failed to extract voice reference: " + message;
        }
        const std::string_view aliases = paths.voice_aliases.has_value()
                                             ? std::string_view(paths.voice_aliases.value())
                                             : std::string_view{};
        voices = parse_voice_aliases(aliases);
    } else {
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
    }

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

    output = std::make_unique<Synthesizer>(std::move(context),
                                           std::move(voices),
                                           std::move(languages),
                                           base_mode,
                                           std::move(ref_text),
                                           base_mode ? &extracted.value : nullptr);
    if (base_mode) {
        extracted.owned = false;
    }
    return std::nullopt;
}

Synthesizer::Synthesizer(std::unique_ptr<qt_context, ContextDeleter> context,
                         std::vector<std::string> voices,
                         std::vector<std::string> languages,
                         bool base_mode,
                         std::string ref_text,
                         const qt_voice_ref* voice_ref)
    : context_(std::move(context)),
      voices_(std::move(voices)),
      languages_(std::move(languages)),
      ref_text_(std::move(ref_text)),
      voice_ref_(voice_ref != nullptr ? VoiceRefState{.spk_emb = voice_ref->ref_spk_emb,
                                                      .spk_dim = voice_ref->ref_spk_dim,
                                                      .codes = voice_ref->ref_codes,
                                                      .ref_T = voice_ref->ref_T}
                                      : VoiceRefState{}),
      base_mode_(base_mode) {}

Synthesizer::~Synthesizer() {
    struct qt_voice_ref ref{};
    ref.ref_spk_emb = voice_ref_.spk_emb;
    ref.ref_spk_dim = voice_ref_.spk_dim;
    ref.ref_codes = voice_ref_.codes;
    ref.ref_T = voice_ref_.ref_T;
    qt_voice_ref_free(&ref);
}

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
    request.voice = voices_.front();
    request.language = "auto";
    request.response_format = "pcm";
    if (base_mode_ && !ref_text_.empty()) {
        const std::vector<std::string> warm_chunks = split_text_chunks(ref_text_, 64U);
        if (!warm_chunks.empty() && !warm_chunks.front().empty()) {
            request.input = warm_chunks.front();
            request.max_new_tokens = 256;
        }
    }
    if (request.input.empty()) {
        request.input = "ok";
        request.max_new_tokens = 16;
    }
    auto result = synthesize(request);
    if (!result.value.has_value()) {
        return result.error;
    }
    return std::nullopt;
}

Result<std::vector<float>> Synthesizer::synthesize_samples(const SpeechRequest& request,
                                                           const std::string& text,
                                                           int max_new_tokens,
                                                           std::optional<std::int64_t> seed,
                                                           int& sample_rate) {
    struct qt_tts_params params{};
    qt_tts_default_params(&params);
    params.text = text.c_str();
    params.lang = request.language.c_str();
    if (base_mode_) {
        if (voice_ref_.spk_emb == nullptr) {
            return Result<std::vector<float>>::failure("base model has no voice reference");
        }
        params.speaker = nullptr;
        params.instruct = nullptr;
        params.ref_spk_emb = voice_ref_.spk_emb;
        params.ref_spk_dim = voice_ref_.spk_dim;
        params.ref_codes = voice_ref_.codes;
        params.ref_T = voice_ref_.ref_T;
        params.ref_text = ref_text_.c_str();
    } else {
        params.speaker = request.voice.c_str();
        if (request.instructions.has_value() && !request.instructions.value().empty()) {
            params.instruct = request.instructions.value().c_str();
        }
    }
    params.max_new_tokens = max_new_tokens;
    params.seed = seed.value_or(-1);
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
    qt_status status = QT_STATUS_OK;
    {
        const std::scoped_lock lock(synthesis_mutex_);
        status = qt_synthesize(context_.get(), &params, &audio);
    }
    const AudioGuard guard(&audio);
    if (status != QT_STATUS_OK) {
        std::string message = qt_last_error();
        if (message.empty()) {
            message = "qt_synthesize failed";
        }
        return Result<std::vector<float>>::failure("synthesis failed: " + message);
    }
    if (audio.samples == nullptr || audio.n_samples <= 0) {
        return Result<std::vector<float>>::failure("synthesis failed: no audio produced");
    }
    if (audio.channels != 1) {
        return Result<std::vector<float>>::failure("synthesis failed: unsupported channel count");
    }
    sample_rate = audio.sample_rate > 0 ? audio.sample_rate : kSampleRate;
    const auto sample_count = static_cast<std::size_t>(audio.n_samples);
    const std::span<const float> samples(audio.samples, sample_count);
    for (const float sample : samples) {
        if (!std::isfinite(sample)) {
            return Result<std::vector<float>>::failure(
                "synthesis failed: audio contains NaN or infinity");
        }
    }
    const std::span<const float> trimmed = trim_trailing_silence(samples, sample_rate);
    return Result<std::vector<float>>::success(std::vector<float>(trimmed.begin(), trimmed.end()));
}

Result<SpeechAudio> Synthesizer::synthesize(const SpeechRequest& request) {
    const std::vector<std::string> chunks = split_text_chunks(request.input, kDefaultChunkChars);
    if (chunks.empty()) {
        return Result<SpeechAudio>::failure("synthesis failed: empty text");
    }
    std::vector<float> combined;
    int sample_rate = kSampleRate;
    for (std::size_t index = 0U; index < chunks.size(); ++index) {
        const std::string& chunk = chunks[index];
        int max_new_tokens = request.max_new_tokens;
        if (chunks.size() > 1U) {
            const std::size_t length = utf8_codepoint_count(chunk);
            const std::size_t estimate = (3U * length) + 128U;
            const int chunk_budget = static_cast<int>(
                std::min<std::size_t>(kMaxNewTokens,
                                      std::max<std::size_t>(kMinNewTokens, estimate)));
            max_new_tokens = std::min(request.max_new_tokens, chunk_budget);
        }
        std::optional<std::int64_t> chunk_seed;
        if (request.seed.has_value()) {
            const auto base_seed = static_cast<std::uint64_t>(request.seed.value());
            const std::uint64_t advanced = base_seed + static_cast<std::uint64_t>(index);
            chunk_seed = static_cast<std::int64_t>(advanced & 0x7FFFFFFFFFFFFFFFULL);
        }
        int chunk_sample_rate = kSampleRate;
        auto result =
            synthesize_samples(request, chunk, max_new_tokens, chunk_seed, chunk_sample_rate);
        if (!result.value.has_value()) {
            return Result<SpeechAudio>::failure(result.error);
        }
        if (index == 0U) {
            sample_rate = chunk_sample_rate;
        } else {
            combined.insert(combined.end(), kChunkGapSamples, 0.0F);
        }
        const std::vector<float>& chunk_samples = result.value.value();
        combined.insert(combined.end(), chunk_samples.begin(), chunk_samples.end());
    }
    const std::span<const float> samples(combined.data(), combined.size());
    SpeechAudio speech;
    speech.sample_rate = sample_rate;
    speech.is_pcm = request.response_format == "pcm";
    if (speech.is_pcm) {
        speech.data = encode_pcm16(samples);
        speech.content_type = "audio/pcm";
    } else {
        speech.data = encode_wav_pcm16(samples, speech.sample_rate);
        speech.content_type = "audio/wav";
    }
    return Result<SpeechAudio>::success(std::move(speech));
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
    paths.model_dir = model_dir;
    paths.talker = pick_largest(talkers);
    paths.codec = pick_largest(codecs);
    return Result<ModelPaths>::success(std::move(paths));
}

}  // namespace phenex
