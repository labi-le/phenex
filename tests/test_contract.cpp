#include "audio.hpp"
#include "auth.hpp"
#include "config.hpp"
#include "model.hpp"
#include "protocol.hpp"
#include "sampling.h"
#include "text.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

struct FailureState {
    int count = 0;
};

FailureState& failure_state() {
    static FailureState state;
    return state;
}

std::vector<std::string>& env_entries() {
    static std::vector<std::string> entries = []() {
        std::vector<std::string> initial;
        for (char* const* item = environ; *item != nullptr; ++item) {
            initial.emplace_back(*item);
        }
        return initial;
    }();
    return entries;
}

void sync_environ() {
    static std::vector<char*> pointers;
    pointers.clear();
    auto& entries = env_entries();
    pointers.reserve(entries.size() + 1);
    for (std::string& entry : entries) {
        pointers.push_back(entry.data());
    }
    pointers.push_back(nullptr);
    environ = pointers.data();
}

void env_store(const std::string& name, std::optional<std::string_view> value) {
    auto& entries = env_entries();
    const std::string prefix = name + "=";
    std::erase_if(entries, [&](const std::string& entry) { return entry.starts_with(prefix); });
    if (value.has_value()) {
        entries.push_back(prefix + std::string(value.value()));
    }
    sync_environ();
}

void check(bool condition, std::string_view expression, int line) {
    if (!condition) {
        std::cerr << "FAIL line " << line << ": " << expression << '\n';
        ++failure_state().count;
    }
}

#define CHECK(condition) check(static_cast<bool>(condition), #condition, __LINE__)

std::unique_ptr<phenex::Synthesizer> make_synthesizer() {
    std::unique_ptr<qt_context, phenex::Synthesizer::ContextDeleter> context(nullptr);
    return std::make_unique<phenex::Synthesizer>(std::move(context),
                                                 std::vector<std::string>{"vivian", "ryan"},
                                                 std::vector<std::string>{"auto", "english"});
}

class ScopedEnv {
public:
    explicit ScopedEnv(const char* name)
        : name_(name) {
        const char* current = ::secure_getenv(name_.c_str());
        if (current != nullptr) {
            original_ = std::string(current);
        }
    }

    ~ScopedEnv() {
        if (original_.has_value()) {
            env_store(name_, original_.value());
        } else {
            env_store(name_, std::nullopt);
        }
    }

    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;
    ScopedEnv(ScopedEnv&&) = delete;
    ScopedEnv& operator=(ScopedEnv&&) = delete;

    void set(std::string_view value) {
        env_store(name_, value);
    }

    void unset() {
        env_store(name_, std::nullopt);
    }

private:
    std::string name_;
    std::optional<std::string> original_;
};

void test_protocol_default_voice() {
    std::unique_ptr<qt_context, phenex::Synthesizer::ContextDeleter> context(nullptr);
    phenex::Synthesizer synth(std::move(context),
                              std::vector<std::string>{"ono_anna", "other"},
                              std::vector<std::string>{"auto", "russian"});
    const auto parsed = phenex::parse_speech_request(R"({"input":"hello"})", synth);
    CHECK(parsed.value.has_value());
    if (parsed.value.has_value()) {
        CHECK(parsed.value->voice == "ono_anna");
    }
    const auto explicit_voice =
        phenex::parse_speech_request(R"({"input":"hello","voice":"OTHER"})", synth);
    CHECK(explicit_voice.value.has_value());
    if (explicit_voice.value.has_value()) {
        CHECK(explicit_voice.value->voice == "other");
    }
}

void test_split_text_chunks() {
    const auto short_chunks = phenex::split_text_chunks("Привет, мир.");
    CHECK(short_chunks.size() == 1U);
    if (!short_chunks.empty()) {
        CHECK(short_chunks[0] == "Привет, мир.");
    }

    const std::string lighthouse =
        "предста́вь себе́ ста́рый ма́як на скали́стом берегу́, где ве́тер уже́ сто лет "
        "перебира́ет траву́ и гнёт со́сны к мо́рю. ка́ждую ночь смотри́тель поднима́ется по "
        "винтово́й ле́стнице, зажига́ет ла́мпу и са́дится у окна́ с ча́шкой кре́пкого ча́я. "
        "внизу́ шумя́т во́лны, далеко́ переклика́ются корабли́, а над горизо́нтом плыву́т "
        "ни́зкие облака́. он давно́ привы́к к одино́честву и научи́лся различа́ть голоса́ "
        "бу́ри: по одному́ шо́роху понима́ет, что бу́дет што́рм, по друго́му — что у́тро "
        "вы́дастся ти́хим. иногда́ к бе́регу приплыва́ет ло́дка, в до́ме стано́вится шу́мно, "
        "па́хнет ры́бой и ды́мом, а на столе́ появля́ется све́жий хлеб. но го́сти уезжа́ют, "
        "и ма́як сно́ва остаётся оди́н на оди́н с мо́рем.";
    CHECK(phenex::utf8_codepoint_count(lighthouse) == 701U);
    const auto chunks = phenex::split_text_chunks(lighthouse);
    CHECK(chunks.size() > 1U);
    std::string joined_lighthouse;
    for (const std::string& chunk : chunks) {
        CHECK(!chunk.empty());
        CHECK(phenex::utf8_codepoint_count(chunk) <= 220U);
        if (!chunk.empty()) {
            const auto first = phenex::detail::decode_utf8(chunk, 0U);
            CHECK(!phenex::detail::is_combining_mark(first.value));
        }
        if (!joined_lighthouse.empty()) {
            joined_lighthouse.push_back(' ');
        }
        joined_lighthouse += chunk;
    }
    CHECK(joined_lighthouse == lighthouse);

    std::string overlong;
    for (int index = 0; index < 12; ++index) {
        if (!overlong.empty()) {
            overlong.push_back(' ');
        }
        overlong += "длинное";
    }
    const auto overlong_chunks = phenex::split_text_chunks(overlong, 20U);
    CHECK(overlong_chunks.size() > 1U);
    std::string joined_overlong;
    for (const std::string& chunk : overlong_chunks) {
        CHECK(!chunk.empty());
        CHECK(phenex::utf8_codepoint_count(chunk) <= 20U);
        if (!joined_overlong.empty()) {
            joined_overlong.push_back(' ');
        }
        joined_overlong += chunk;
    }
    CHECK(joined_overlong == overlong);

    std::string combining;
    combining.append(19U, 'a');
    combining += "а\u0301";
    combining.append(30U, 'a');
    const auto marked_chunks = phenex::split_text_chunks(combining, 20U);
    CHECK(marked_chunks.size() > 1U);
    std::string joined_marked;
    for (const std::string& chunk : marked_chunks) {
        CHECK(!chunk.empty());
        CHECK(phenex::utf8_codepoint_count(chunk) <= 20U);
        if (!chunk.empty()) {
            const auto first = phenex::detail::decode_utf8(chunk, 0U);
            CHECK(!phenex::detail::is_combining_mark(first.value));
        }
        joined_marked += chunk;
    }
    CHECK(joined_marked == combining);

    const auto packed = phenex::split_text_chunks("One. Two! Three?", 10U);
    CHECK(packed.size() == 2U);
    if (packed.size() == 2U) {
        CHECK(packed[0] == "One. Two!");
        CHECK(packed[1] == "Three?");
    }
}

void test_protocol_defaults() {
    auto synth = make_synthesizer();
    const auto parsed = phenex::parse_speech_request(R"({"input":"hello world"})", *synth);
    CHECK(parsed.value.has_value());
    if (!parsed.value.has_value()) {
        return;
    }
    const auto& request = *parsed.value;
    CHECK(request.input == "hello world");
    CHECK(request.voice == "vivian");
    CHECK(request.language == "auto");
    CHECK(request.response_format == "wav");
    CHECK(!request.instructions.has_value());
    CHECK(!request.temperature.has_value());
    CHECK(!request.top_p.has_value());
    CHECK(!request.repetition_penalty.has_value());
    CHECK(!request.seed.has_value());
    CHECK(request.max_new_tokens == 256);
}

void test_protocol_valid_request() {
    auto synth = make_synthesizer();
    const auto parsed = phenex::parse_speech_request(
        R"({"input":"Hello","voice":"RYAN","language":"ENGLISH","instructions":"Calm tone","response_format":"pcm","temperature":0,"top_p":0.9,"repetition_penalty":1.15,"seed":42,"max_new_tokens":256})",
        *synth);
    CHECK(parsed.value.has_value());
    if (!parsed.value.has_value()) {
        return;
    }
    const auto& request = *parsed.value;
    CHECK(request.input == "Hello");
    CHECK(request.voice == "ryan");
    CHECK(request.language == "english");
    CHECK(request.instructions.has_value());
    CHECK(request.instructions.value_or("") == "Calm tone");
    CHECK(request.response_format == "pcm");
    CHECK(request.temperature.has_value());
    CHECK(request.temperature.value_or(1.0F) == 0.0F);
    CHECK(request.top_p.has_value());
    CHECK(request.top_p.value_or(0.0F) == 0.9F);
    CHECK(request.repetition_penalty.has_value());
    CHECK(request.repetition_penalty.value_or(0.0F) == 1.15F);
    CHECK(request.seed.has_value());
    CHECK(request.seed.value_or(0) == 42);
    CHECK(request.max_new_tokens == 256);
}

void test_protocol_temperature_greedy_contract() {
    auto synth = make_synthesizer();
    const auto zero = phenex::parse_speech_request(R"({"input":"hi","temperature":0})", *synth);
    CHECK(zero.value.has_value());
    if (zero.value.has_value()) {
        CHECK(zero.value->temperature.has_value());
        CHECK(zero.value->temperature.value_or(1.0F) == 0.0F);
    }
    const auto unset = phenex::parse_speech_request(R"({"input":"hi","temperature":null})", *synth);
    CHECK(unset.value.has_value());
    if (unset.value.has_value()) {
        CHECK(!unset.value->temperature.has_value());
    }
}

void test_cyrillic_normalization() {
    auto synth = make_synthesizer();

    struct NormalizationCase {
        std::string_view input;
        std::string_view expected;
    };

    const std::vector<NormalizationCase> cases = {
        {"ПредстАвь", "Представь"},
        {"берегУ", "берегу"},
        {"КАждую", "Каждую"},
        {"смотрИтель", "смотритель"},
        {"остаЁтся", "остаётся"},
        {"СССР", "СССР"},
        {"МЧС", "МЧС"},
        {"США", "США"},
        {"РФ", "РФ"},
        {"На берегу́ стоя́л ста́рый за́мок, а в двери́ висе́л замо́к.",
         "На берегу́ стоя́л ста́рый за́мок, а в двери́ висе́л замо́к."},
        {"За́мок", "За́мок"},
        {"ПредстА́вь", "Предста́вь"},
        {"КаждУ́Ю", "Кажду́ю"},
        {"Hello ПредстАвь 123!", "Hello Представь 123!"},
        {"HelloПривЕт", "HelloПривет"},
        {"Hello, world! 42", "Hello, world! 42"},
        {"", ""},
        {"   \t\n", "   \t\n"},
    };
    for (const auto& item : cases) {
        const std::string normalized = phenex::normalize_cyrillic_mixed_case(item.input);
        CHECK(normalized == item.expected);
    }
    const auto parsed =
        phenex::parse_speech_request(R"({"input":"ПредстАвь: КАждую берегУ, остаЁтся СССР"})",
                                     *synth);
    CHECK(parsed.value.has_value());
    if (parsed.value.has_value()) {
        CHECK(parsed.value->input == "Представь: Каждую берегу, остаётся СССР");
    }
}

void test_protocol_invalid_values() {
    auto synth = make_synthesizer();
    const std::vector<std::pair<std::string_view, std::string_view>> invalid_cases = {
        {R"({"input":"hi","temperature":-0.1})", "temperature"},
        {R"({"input":"hi","temperature":2.1})", "temperature"},
        {R"({"input":"hi","temperature":"0.5"})", "temperature"},
        {R"({"input":"hi","temperature":true})", "temperature"},
        {R"({"input":"hi","top_p":0})", "top_p"},
        {R"({"input":"hi","top_p":1.1})", "top_p"},
        {R"({"input":"hi","top_p":-0.1})", "top_p"},
        {R"({"input":"hi","top_p":"0.5"})", "top_p"},
        {R"({"input":"hi","repetition_penalty":0})", "repetition_penalty"},
        {R"({"input":"hi","repetition_penalty":-1})", "repetition_penalty"},
        {R"({"input":"hi","repetition_penalty":11})", "repetition_penalty"},
        {R"({"input":"hi","repetition_penalty":"1.1"})", "repetition_penalty"},
        {R"({"input":"hi","repetition_penalty":true})", "repetition_penalty"},
        {R"({"input":"hi","seed":1.5})", "seed"},
        {R"({"input":"hi","seed":true})", "seed"},
        {R"({"input":"hi","seed":"42"})", "seed"},
        {R"({"input":"hi","response_format":"mp3"})", "response_format"},
        {R"({"input":"hi","response_format":1})", "response_format"},
        {R"({"input":"hi","max_new_tokens":1.5})", "max_new_tokens"},
        {R"({"input":"hi","max_new_tokens":true})", "max_new_tokens"},
        {R"({"input":"hi","max_new_tokens":"16"})", "max_new_tokens"},
        {"{}", "input"},
        {R"({"input":""})", "input"},
        {R"({"input":"   \t\n"})", "input"},
        {R"({"input":42})", "input"},
        {R"({"input":"hi","voice":"nobody"})", "unsupported voice"},
        {R"({"input":"hi","language":"klingon"})", "unsupported language"},
    };
    for (const auto& [body, expected_error] : invalid_cases) {
        const auto parsed = phenex::parse_speech_request(body, *synth);
        CHECK(!parsed.value.has_value());
        CHECK(parsed.error.find(expected_error) != std::string::npos);
    }
    const auto malformed = phenex::parse_speech_request("{", *synth);
    CHECK(!malformed.value.has_value());
    CHECK(malformed.error == "request body must be valid JSON");
}

void test_protocol_max_new_tokens() {
    auto synth = make_synthesizer();
    const std::string input50(50, 'a');
    const std::string instructions20(20, 'b');
    std::string cyrillic;
    for (int index = 0; index < 100; ++index) {
        cyrillic += "\xD1\x8F";
    }
    const std::string long_input(2000, 'a');

    struct MaxTokensCase {
        std::string body;
        int expected = 0;
    };

    const std::vector<MaxTokensCase> cases = {
        {R"({"input":"hello world"})", 256},
        {R"({"input":")" + input50 + R"(","instructions":")" + instructions20 + R"("})", 288},
        {R"({"input":")" + cyrillic + R"("})", 428},
        {R"({"input":")" + long_input + R"("})", 4096},
        {R"({"input":"hi","max_new_tokens":0})", 16},
        {R"({"input":"hi","max_new_tokens":1})", 16},
        {R"({"input":"hi","max_new_tokens":-5})", 16},
        {R"({"input":"hi","max_new_tokens":16})", 16},
        {R"({"input":"hi","max_new_tokens":32})", 32},
        {R"({"input":"hi","max_new_tokens":4096})", 4096},
        {R"({"input":"hi","max_new_tokens":5000})", 4096},
    };
    for (const auto& item : cases) {
        const auto parsed = phenex::parse_speech_request(item.body, *synth);
        CHECK(parsed.value.has_value());
        if (parsed.value.has_value()) {
            CHECK(parsed.value->max_new_tokens == item.expected);
        }
    }
}

void test_protocol_json_contracts() {
    CHECK(phenex::health_json() == R"({"status":"ok"})");
    CHECK(
        phenex::models_json()
        == R"({"object":"list","data":[{"id":"tts","object":"model","created":0,"owned_by":"tts"}]})");
    CHECK(
        phenex::json_error("bad request")
        == R"({"error":{"message":"bad request","type":"invalid_request_error","param":null,"code":null}})");
    CHECK(
        phenex::json_error("Invalid API key", "invalid_request_error", "invalid_api_key")
        == R"({"error":{"message":"Invalid API key","type":"invalid_request_error","param":null,"code":"invalid_api_key"}})");
    CHECK(phenex::json_error("oops", "server_error")
          == R"({"error":{"message":"oops","type":"server_error","param":null,"code":null}})");
    CHECK(
        phenex::json_error("bad \"quote\"\nline")
        == R"({"error":{"message":"bad \"quote\"\nline","type":"invalid_request_error","param":null,"code":null}})");
}

void test_config() {
    ScopedEnv api_key("TTS_API_KEY");
    ScopedEnv model_dir("PHENEX_MODEL_DIR");
    ScopedEnv tts_model_dir("TTS_MODEL_DIR");
    ScopedEnv host("TTS_HOST");
    ScopedEnv port("TTS_PORT");
    ScopedEnv ref_audio("PHENEX_REF_AUDIO");
    ScopedEnv ref_text("PHENEX_REF_TEXT");
    ScopedEnv voice_aliases("PHENEX_VOICE_ALIASES");

    api_key.unset();
    model_dir.unset();
    tts_model_dir.unset();
    host.unset();
    port.unset();
    ref_audio.unset();
    ref_text.unset();
    voice_aliases.unset();

    {
        const auto missing = phenex::load_config();
        CHECK(!missing.value.has_value());
        CHECK(missing.error.find("TTS_API_KEY") != std::string::npos);
    }

    api_key.set("test-key");
    {
        const auto defaults = phenex::load_config();
        CHECK(defaults.value.has_value());
        if (defaults.value.has_value()) {
            CHECK(defaults.value->api_key == "test-key");
            CHECK(defaults.value->model_dir == "/var/lib/tts/model");
            CHECK(defaults.value->host == "0.0.0.0");
            CHECK(defaults.value->port == 8099);
            CHECK(!defaults.value->ref_audio.has_value());
            CHECK(!defaults.value->ref_text.has_value());
            CHECK(!defaults.value->voice_aliases.has_value());
        }
    }

    model_dir.set("/opt/phenex");
    tts_model_dir.set("/var/lib/legacy");
    {
        const auto preferred = phenex::load_config();
        CHECK(preferred.value.has_value());
        if (preferred.value.has_value()) {
            CHECK(preferred.value->model_dir == "/opt/phenex");
        }
    }

    model_dir.unset();
    {
        const auto fallback = phenex::load_config();
        CHECK(fallback.value.has_value());
        if (fallback.value.has_value()) {
            CHECK(fallback.value->model_dir == "/var/lib/legacy");
        }
    }

    tts_model_dir.unset();
    host.set("127.0.0.1");
    port.set("9001");
    {
        const auto overridden = phenex::load_config();
        CHECK(overridden.value.has_value());
        if (overridden.value.has_value()) {
            CHECK(overridden.value->host == "127.0.0.1");
            CHECK(overridden.value->port == 9001);
        }
    }

    ref_audio.set("/opt/phenex/ref.wav");
    ref_text.set("Спокойный вечер опустился на тихий город.");
    voice_aliases.set("ono_anna,vivian");
    {
        const auto with_refs = phenex::load_config();
        CHECK(with_refs.value.has_value());
        if (with_refs.value.has_value()) {
            CHECK(with_refs.value->ref_audio.value_or("") == "/opt/phenex/ref.wav");
            CHECK(with_refs.value->ref_text.value_or("")
                  == "Спокойный вечер опустился на тихий город.");
            CHECK(with_refs.value->voice_aliases.value_or("") == "ono_anna,vivian");
        }
    }
    ref_audio.unset();
    ref_text.unset();
    voice_aliases.unset();
    {
        const auto without_refs = phenex::load_config();
        CHECK(without_refs.value.has_value());
        if (without_refs.value.has_value()) {
            CHECK(!without_refs.value->ref_audio.has_value());
            CHECK(!without_refs.value->ref_text.has_value());
            CHECK(!without_refs.value->voice_aliases.has_value());
        }
    }

    const std::array<std::string_view, 4> invalid_ports = {"0", "65536", "abc", "80x"};
    for (const std::string_view invalid_port : invalid_ports) {
        port.set(invalid_port);
        const auto parsed = phenex::load_config();
        CHECK(!parsed.value.has_value());
        CHECK(parsed.error.find("TTS_PORT") != std::string::npos);
    }
}

std::uint16_t read_u16(std::string_view data, std::size_t offset) {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(static_cast<unsigned char>(data[offset]))
        | static_cast<std::uint16_t>(static_cast<unsigned char>(data[offset + 1]) << 8U));
}

std::uint32_t read_u32(std::string_view data, std::size_t offset) {
    return static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset]))
           | (static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset + 1])) << 8U)
           | (static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset + 2])) << 16U)
           | (static_cast<std::uint32_t>(static_cast<unsigned char>(data[offset + 3])) << 24U);
}

void test_audio() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const std::vector<float> samples = {0.0F, 1.0F, -1.0F, 2.0F, -2.0F, 0.5F, nan, inf, -inf};
    const std::vector<std::uint16_t> expected = {
        0U,
        32767U,
        32769U,
        32767U,
        32769U,
        16383U,
        0U,
        0U,
        0U,
    };

    const std::string pcm = phenex::encode_pcm16(samples);
    CHECK(pcm.size() == samples.size() * 2U);
    if (pcm.size() == samples.size() * 2U) {
        for (std::size_t index = 0; index < samples.size(); ++index) {
            CHECK(read_u16(pcm, index * 2U) == expected[index]);
        }
    }

    const std::string wav = phenex::encode_wav_pcm16(samples, 24000);
    const auto data_size = static_cast<std::uint32_t>(samples.size() * 2U);
    CHECK(wav.size() == 44U + data_size);
    if (wav.size() == 44U + data_size) {
        CHECK(wav.substr(0U, 4U) == "RIFF");
        CHECK(read_u32(wav, 4U) == 36U + data_size);
        CHECK(wav.substr(8U, 4U) == "WAVE");
        CHECK(wav.substr(12U, 4U) == "fmt ");
        CHECK(read_u32(wav, 16U) == 16U);
        CHECK(read_u16(wav, 20U) == 1U);
        CHECK(read_u16(wav, 22U) == 1U);
        CHECK(read_u32(wav, 24U) == 24000U);
        CHECK(read_u32(wav, 28U) == 48000U);
        CHECK(read_u16(wav, 32U) == 2U);
        CHECK(read_u16(wav, 34U) == 16U);
        CHECK(wav.substr(36U, 4U) == "data");
        CHECK(read_u32(wav, 40U) == data_size);
        CHECK(wav.substr(44U) == pcm);
    }

    const std::string empty_wav = phenex::encode_wav_pcm16({}, 24000);
    CHECK(empty_wav.size() == 44U);
    CHECK(read_u32(empty_wav, 4U) == 36U);
    CHECK(read_u32(empty_wav, 40U) == 0U);
}

void append_u16_le(std::vector<std::uint8_t>& output, std::uint16_t value) {
    output.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    output.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
}

void append_u32_le(std::vector<std::uint8_t>& output, std::uint32_t value) {
    output.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    output.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    output.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    output.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
}

void append_text(std::vector<std::uint8_t>& output, std::string_view text) {
    for (const char ch : text) {
        output.push_back(static_cast<std::uint8_t>(ch));
    }
}

void append_f32_le(std::vector<std::uint8_t>& output, float value) {
    std::uint32_t bits = 0U;
    std::memcpy(&bits, &value, sizeof(bits));
    append_u32_le(output, bits);
}

std::vector<std::uint8_t> make_wav(std::uint16_t format,
                                   std::uint16_t channels,
                                   std::uint32_t sample_rate,
                                   std::uint16_t bits_per_sample,
                                   const std::vector<std::uint8_t>& data) {
    const std::uint32_t bytes_per_sample = static_cast<std::uint32_t>(bits_per_sample / 8U);
    const std::uint32_t block_align = static_cast<std::uint32_t>(channels) * bytes_per_sample;
    const std::uint32_t byte_rate = sample_rate * block_align;
    const std::uint32_t data_size = static_cast<std::uint32_t>(data.size());
    std::vector<std::uint8_t> output;
    append_text(output, "RIFF");
    append_u32_le(output, 36U + data_size);
    append_text(output, "WAVE");
    append_text(output, "fmt ");
    append_u32_le(output, 16U);
    append_u16_le(output, format);
    append_u16_le(output, channels);
    append_u32_le(output, sample_rate);
    append_u32_le(output, byte_rate);
    append_u16_le(output, static_cast<std::uint16_t>(block_align));
    append_u16_le(output, bits_per_sample);
    append_text(output, "data");
    append_u32_le(output, data_size);
    output.insert(output.end(), data.begin(), data.end());
    return output;
}

std::span<const std::uint8_t> byte_view(const std::vector<std::uint8_t>& data) {
    return std::span<const std::uint8_t>(data.data(), data.size());
}

void test_wav_decoder() {
    const std::vector<float> source = {0.5F, -0.25F, 1.0F};
    const std::string wav = phenex::encode_wav_pcm16(source, 24000);
    const auto pcm16_view =
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(wav.data()),
                                      wav.size());
    const auto pcm16_decoded = phenex::decode_wav_mono(pcm16_view, 24000);
    CHECK(pcm16_decoded.value.has_value());
    if (pcm16_decoded.value.has_value()) {
        const auto& decoded_samples = pcm16_decoded.value.value();
        CHECK(decoded_samples.size() == source.size());
        if (decoded_samples.size() == source.size()) {
            for (std::size_t index = 0U; index < source.size(); ++index) {
                CHECK(std::abs(decoded_samples[index] - source[index]) < 1e-3F);
            }
        }
    }

    std::vector<std::uint8_t> pcm32_data;
    append_u32_le(pcm32_data, 0x40000000U);
    append_u32_le(pcm32_data, 0xC0000000U);
    append_u32_le(pcm32_data, 0x7FFFFFFFU);
    append_u32_le(pcm32_data, 0x7FFFFFFFU);
    const auto pcm32_wav = make_wav(1U, 2U, 24000U, 32U, pcm32_data);
    const auto pcm32_decoded = phenex::decode_wav_mono(byte_view(pcm32_wav), 24000);
    CHECK(pcm32_decoded.value.has_value());
    if (pcm32_decoded.value.has_value()) {
        const auto& decoded_samples = pcm32_decoded.value.value();
        CHECK(decoded_samples.size() == 2U);
        if (decoded_samples.size() == 2U) {
            CHECK(std::abs(decoded_samples[0]) < 1e-4F);
            CHECK(std::abs(decoded_samples[1] - 1.0F) < 1e-4F);
        }
    }

    std::vector<std::uint8_t> float_data;
    append_f32_le(float_data, 0.0F);
    append_f32_le(float_data, 0.5F);
    append_f32_le(float_data, 1.0F);
    append_f32_le(float_data, -0.5F);
    const auto float_wav = make_wav(3U, 1U, 48000U, 32U, float_data);
    const auto float_decoded = phenex::decode_wav_mono(byte_view(float_wav), 48000);
    CHECK(float_decoded.value.has_value());
    if (float_decoded.value.has_value()) {
        const auto& decoded_samples = float_decoded.value.value();
        CHECK(decoded_samples.size() == 4U);
        if (decoded_samples.size() == 4U) {
            CHECK(decoded_samples[0] == 0.0F);
            CHECK(decoded_samples[1] == 0.5F);
            CHECK(decoded_samples[2] == 1.0F);
            CHECK(decoded_samples[3] == -0.5F);
        }
    }
    const auto resampled = phenex::decode_wav_mono(byte_view(float_wav), 24000);
    CHECK(resampled.value.has_value());
    if (resampled.value.has_value()) {
        const auto& decoded_samples = resampled.value.value();
        CHECK(decoded_samples.size() == 2U);
        if (decoded_samples.size() == 2U) {
            CHECK(std::abs(decoded_samples[0]) < 1e-5F);
            CHECK(std::abs(decoded_samples[1] - 1.0F) < 1e-5F);
        }
    }

    const std::vector<std::uint8_t> garbage = {'n', 'o', 't'};
    CHECK(!phenex::decode_wav_mono(byte_view(garbage), 24000).value.has_value());
    std::vector<std::uint8_t> truncated = make_wav(1U, 1U, 24000U, 16U, {0U, 0U});
    truncated.pop_back();
    CHECK(!phenex::decode_wav_mono(byte_view(truncated), 24000).value.has_value());

    const std::filesystem::path temp_path =
        std::filesystem::temp_directory_path()
        / ("phenex-test-" + std::to_string(static_cast<long long>(::getpid())) + ".wav");
    {
        std::ofstream file(temp_path, std::ios::binary);
        file.write(wav.data(), static_cast<std::streamsize>(wav.size()));
    }
    const auto file_decoded = phenex::read_wav_mono_file(temp_path.string(), 24000);
    CHECK(file_decoded.value.has_value());
    if (file_decoded.value.has_value()) {
        CHECK(file_decoded.value.value().size() == source.size());
    }
    std::error_code remove_error;
    std::filesystem::remove(temp_path, remove_error);
    CHECK(!phenex::read_wav_mono_file(temp_path.string(), 24000).value.has_value());
}

void test_trim_trailing_silence() {
    constexpr int sample_rate = 24000;
    constexpr std::size_t speech_samples = 24000;
    constexpr std::size_t tail_samples = 6000;

    std::vector<float> short_silence(speech_samples, 0.1F);
    short_silence.insert(short_silence.end(), 9600, 0.0F);
    const auto short_trimmed = phenex::trim_trailing_silence(short_silence, sample_rate);
    CHECK(short_trimmed.size() == short_silence.size());

    std::vector<float> long_silence(speech_samples, 0.1F);
    long_silence.insert(long_silence.end(), 48000, 0.0F);
    const auto long_trimmed = phenex::trim_trailing_silence(long_silence, sample_rate);
    CHECK(long_trimmed.size() == speech_samples + tail_samples);
    if (long_trimmed.size() == speech_samples + tail_samples) {
        CHECK(long_trimmed[speech_samples - 1U] == 0.1F);
        CHECK(long_trimmed[speech_samples] == 0.0F);
    }

    const std::vector<float> silent(24000, 0.0F);
    const auto silent_trimmed = phenex::trim_trailing_silence(silent, sample_rate);
    CHECK(!silent_trimmed.empty());
    CHECK(silent_trimmed.size() == silent.size());
}

void test_greedy_repetition_penalty() {
    std::array<float, 3> logits = {2.0F, 1.5F, 0.5F};
    const std::array<int32_t, 1> history = {0};
    const int token =
        sample_top_k_p(logits.data(), 3, 0.0F, 50, 1.0F, 2.0F, history.data(), 1, 42, 0, nullptr);
    CHECK(token == 1);
}

void test_auth() {
    CHECK(phenex::constant_time_equals("Bearer secret", "Bearer secret"));
    CHECK(!phenex::constant_time_equals("Bearer secret", "Bearer secrat"));
    CHECK(!phenex::constant_time_equals("Bearer secret", "Bearer secre"));
    CHECK(!phenex::constant_time_equals("Bearer secret", "Bearer secret!"));
    CHECK(phenex::constant_time_equals("", ""));
    CHECK(!phenex::constant_time_equals("", "x"));

    CHECK(phenex::authorization_matches("Bearer secret", "secret"));
    CHECK(!phenex::authorization_matches("Bearer other", "secret"));
    CHECK(!phenex::authorization_matches("secret", "secret"));
    CHECK(!phenex::authorization_matches("Basic secret", "secret"));
    CHECK(!phenex::authorization_matches("bearer secret", "secret"));
    CHECK(!phenex::authorization_matches("Bearer secret ", "secret"));
    CHECK(!phenex::authorization_matches("Bearer secret", "secret2"));
    CHECK(!phenex::authorization_matches("", "secret"));
    CHECK(phenex::authorization_matches("Bearer key", "key"));
}

}  // namespace

int main() {
    test_protocol_defaults();
    test_protocol_default_voice();
    test_protocol_valid_request();
    test_split_text_chunks();
    test_protocol_temperature_greedy_contract();
    test_cyrillic_normalization();
    test_protocol_invalid_values();
    test_protocol_max_new_tokens();
    test_protocol_json_contracts();
    test_config();
    test_audio();
    test_wav_decoder();
    test_trim_trailing_silence();
    test_greedy_repetition_penalty();
    test_auth();
    if (failure_state().count != 0) {
        std::cerr << failure_state().count << " checks failed\n";
        return 1;
    }
    std::cout << "contract tests passed\n";
    return 0;
}
