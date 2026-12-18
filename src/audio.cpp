#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace phenex {
namespace {

void append_u16(std::string& output, std::uint16_t value) {
    output.push_back(static_cast<char>(value & 0xFFU));
    output.push_back(static_cast<char>((value >> 8U) & 0xFFU));
}

void append_u32(std::string& output, std::uint32_t value) {
    output.push_back(static_cast<char>(value & 0xFFU));
    output.push_back(static_cast<char>((value >> 8U) & 0xFFU));
    output.push_back(static_cast<char>((value >> 16U) & 0xFFU));
    output.push_back(static_cast<char>((value >> 24U) & 0xFFU));
}

std::int16_t sample_to_s16(float sample) {
    const float finite = std::isfinite(sample) ? sample : 0.0F;
    const float clamped = std::min(1.0F, std::max(-1.0F, finite));
    return static_cast<std::int16_t>(clamped * 32767.0F);
}

void append_samples_pcm16(std::string& output, std::span<const float> samples) {
    for (const float sample : samples) {
        const auto value = static_cast<std::uint16_t>(sample_to_s16(sample));
        append_u16(output, value);
    }
}

std::uint16_t read_u16(std::span<const std::uint8_t> data, std::size_t offset) noexcept {
    const auto low = static_cast<std::uint16_t>(data[offset]);
    const auto high = static_cast<std::uint16_t>(data[offset + 1U]);
    return static_cast<std::uint16_t>(low | static_cast<std::uint16_t>(high << 8U));
}

std::uint32_t read_u32(std::span<const std::uint8_t> data, std::size_t offset) noexcept {
    std::uint32_t value = 0U;
    for (std::size_t index = 0U; index < 4U; ++index) {
        value |= static_cast<std::uint32_t>(data[offset + index]) << (8U * index);
    }
    return value;
}

std::int32_t read_s24(std::span<const std::uint8_t> data, std::size_t offset) noexcept {
    std::uint32_t value = 0U;
    for (std::size_t index = 0U; index < 3U; ++index) {
        value |= static_cast<std::uint32_t>(data[offset + index]) << (8U * index);
    }
    if ((value & 0x800000U) != 0U) {
        value |= 0xFF000000U;
    }
    return static_cast<std::int32_t>(value);
}

float read_f32(std::span<const std::uint8_t> data, std::size_t offset) noexcept {
    const std::uint32_t bits = read_u32(data, offset);
    float value = 0.0F;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

}  // namespace

std::span<const float> trim_trailing_silence(std::span<const float> samples, int sample_rate) {
    if (samples.empty() || sample_rate <= 0) {
        return samples;
    }
    const auto rate = static_cast<std::size_t>(sample_rate);
    const std::size_t window = std::max<std::size_t>(1U, rate / 20U);
    const std::size_t tail = std::max<std::size_t>(1U, rate / 4U);
    const float threshold = 0.003F;
    const std::size_t silence_limit = 10U;

    std::size_t end = samples.size();
    std::size_t silent_windows = 0U;
    bool found_speech = false;
    while (end > 0U) {
        const std::size_t start = end > window ? end - window : 0U;
        const std::size_t count = end - start;
        double sum = 0.0;
        for (std::size_t index = start; index < end; ++index) {
            const auto value = static_cast<double>(samples[index]);
            sum += value * value;
        }
        const double rms = std::sqrt(sum / static_cast<double>(count));
        if (rms >= static_cast<double>(threshold)) {
            found_speech = true;
            break;
        }
        ++silent_windows;
        end = start;
    }
    if (!found_speech || silent_windows <= silence_limit) {
        return samples;
    }
    std::size_t keep = end + tail;
    if (keep > samples.size()) {
        keep = samples.size();
    }
    return samples.first(keep);
}

std::string encode_pcm16(std::span<const float> samples) {
    std::string output;
    output.reserve(samples.size() * 2U);
    append_samples_pcm16(output, samples);
    return output;
}

Result<std::vector<float>> decode_wav_mono(std::span<const std::uint8_t> data,
                                           int target_sample_rate) {
    if (data.size() < 12U || std::memcmp(data.data(), "RIFF", 4U) != 0
        || std::memcmp(data.data() + 8U, "WAVE", 4U) != 0) {
        return Result<std::vector<float>>::failure("invalid WAV header");
    }
    std::uint16_t audio_format = 0U;
    std::uint16_t channel_field = 0U;
    std::uint32_t sample_rate = 0U;
    std::uint16_t bits_per_sample = 0U;
    std::size_t data_offset = 0U;
    std::size_t data_size = 0U;
    bool have_fmt = false;
    bool have_data = false;
    std::size_t position = 12U;
    while (position + 8U <= data.size()) {
        const auto chunk_size = static_cast<std::size_t>(read_u32(data, position + 4U));
        const std::size_t payload = position + 8U;
        if (chunk_size > data.size() - payload) {
            return Result<std::vector<float>>::failure("WAV chunk exceeds file size");
        }
        if (std::memcmp(data.data() + position, "fmt ", 4U) == 0) {
            if (chunk_size < 16U) {
                return Result<std::vector<float>>::failure("WAV fmt chunk is too short");
            }
            audio_format = read_u16(data, payload);
            channel_field = read_u16(data, payload + 2U);
            sample_rate = read_u32(data, payload + 4U);
            bits_per_sample = read_u16(data, payload + 14U);
            if (audio_format == 0xFFFEU) {
                if (chunk_size < 40U) {
                    return Result<std::vector<float>>::failure(
                        "WAV extensible fmt chunk is too short");
                }
                audio_format = read_u16(data, payload + 24U);
            }
            have_fmt = true;
        } else if (std::memcmp(data.data() + position, "data", 4U) == 0) {
            data_offset = payload;
            data_size = chunk_size;
            have_data = true;
        }
        const std::size_t padded = chunk_size + (chunk_size % 2U);
        if (padded > data.size() - payload) {
            position = data.size();
        } else {
            position = payload + padded;
        }
    }
    if (!have_fmt || !have_data) {
        return Result<std::vector<float>>::failure("WAV is missing fmt or data chunk");
    }
    if (channel_field == 0U || sample_rate == 0U) {
        return Result<std::vector<float>>::failure("WAV has an invalid format field");
    }
    const std::size_t channels = channel_field;
    const bool is_float = audio_format == 3U;
    const bool is_pcm = audio_format == 1U;
    if ((!is_float || bits_per_sample != 32U)
        && (!is_pcm
            || (bits_per_sample != 16U && bits_per_sample != 24U && bits_per_sample != 32U))) {
        return Result<std::vector<float>>::failure("unsupported WAV sample format");
    }
    const auto bytes_per_sample = static_cast<std::size_t>(bits_per_sample / 8U);
    const std::size_t block_align = channels * bytes_per_sample;
    if (block_align == 0U || data_size % block_align != 0U) {
        return Result<std::vector<float>>::failure("WAV data is not aligned to frames");
    }
    const std::size_t frame_count = data_size / block_align;
    std::vector<float> samples;
    samples.reserve(frame_count);
    for (std::size_t frame = 0U; frame < frame_count; ++frame) {
        const std::size_t frame_offset = data_offset + (frame * block_align);
        double sum = 0.0;
        for (std::size_t channel = 0U; channel < channels; ++channel) {
            const std::size_t sample_offset = frame_offset + (channel * bytes_per_sample);
            float value = 0.0F;
            if (is_float) {
                value = read_f32(data, sample_offset);
                if (!std::isfinite(value)) {
                    return Result<std::vector<float>>::failure("WAV contains non-finite audio");
                }
            } else if (bits_per_sample == 16U) {
                const auto raw = static_cast<std::int16_t>(read_u16(data, sample_offset));
                value = static_cast<float>(raw) / 32768.0F;
            } else if (bits_per_sample == 24U) {
                value = static_cast<float>(read_s24(data, sample_offset)) / 8388608.0F;
            } else {
                const auto raw = static_cast<std::int32_t>(read_u32(data, sample_offset));
                value = static_cast<float>(raw) / 2147483648.0F;
            }
            sum += static_cast<double>(value);
        }
        samples.push_back(static_cast<float>(sum / static_cast<double>(channels)));
    }
    if (target_sample_rate <= 0 || std::cmp_equal(sample_rate, target_sample_rate)
        || samples.empty()) {
        return Result<std::vector<float>>::success(std::move(samples));
    }
    const double step = static_cast<double>(sample_rate) / static_cast<double>(target_sample_rate);
    const double output_count = static_cast<double>(samples.size()) / step;
    auto output_size = static_cast<std::size_t>(std::llround(output_count));
    if (output_size == 0U) {
        output_size = 1U;
    }
    std::vector<float> resampled;
    resampled.reserve(output_size);
    for (std::size_t index = 0U; index < output_size; ++index) {
        const double source_position = static_cast<double>(index) * step;
        const std::size_t left =
            std::min(static_cast<std::size_t>(source_position), samples.size() - 1U);
        const std::size_t right = std::min(left + 1U, samples.size() - 1U);
        const auto fraction = static_cast<float>(source_position - static_cast<double>(left));
        const float first = samples[left];
        const float second = samples[right];
        resampled.push_back(first + ((second - first) * fraction));
    }
    return Result<std::vector<float>>::success(std::move(resampled));
}

Result<std::vector<float>> read_wav_mono_file(const std::string& path, int target_sample_rate) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return Result<std::vector<float>>::failure("cannot open WAV file: " + path);
    }
    std::vector<std::uint8_t> bytes;
    char byte = 0;
    while (file.get(byte)) {
        bytes.push_back(static_cast<std::uint8_t>(byte));
    }
    if (file.bad()) {
        return Result<std::vector<float>>::failure("cannot read WAV file: " + path);
    }
    return decode_wav_mono(std::span<const std::uint8_t>(bytes.data(), bytes.size()),
                           target_sample_rate);
}

std::string encode_wav_pcm16(std::span<const float> samples, int sample_rate) {
    const auto data_size = static_cast<std::uint32_t>(samples.size() * 2U);
    const auto sample_rate_u32 = static_cast<std::uint32_t>(sample_rate);
    std::string output;
    output.reserve(44U + (samples.size() * 2U));
    output += "RIFF";
    append_u32(output, 36U + data_size);
    output += "WAVE";
    output += "fmt ";
    append_u32(output, 16U);
    append_u16(output, 1U);
    append_u16(output, 1U);
    append_u32(output, sample_rate_u32);
    append_u32(output, sample_rate_u32 * 2U);
    append_u16(output, 2U);
    append_u16(output, 16U);
    output += "data";
    append_u32(output, data_size);
    append_samples_pcm16(output, samples);
    return output;
}

}  // namespace phenex
