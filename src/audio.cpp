#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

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

}  // namespace

std::string encode_pcm16(std::span<const float> samples) {
    std::string output;
    output.reserve(samples.size() * 2U);
    append_samples_pcm16(output, samples);
    return output;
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
