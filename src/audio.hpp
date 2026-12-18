#ifndef PHENEX_AUDIO_HPP
#define PHENEX_AUDIO_HPP

#include "result.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace phenex {

[[nodiscard]] std::span<const float> trim_trailing_silence(std::span<const float> samples,
                                                           int sample_rate);
[[nodiscard]] std::string encode_pcm16(std::span<const float> samples);
[[nodiscard]] std::string encode_wav_pcm16(std::span<const float> samples, int sample_rate);
[[nodiscard]] Result<std::vector<float>> decode_wav_mono(std::span<const std::uint8_t> data,
                                                         int target_sample_rate = 24000);
[[nodiscard]] Result<std::vector<float>> read_wav_mono_file(const std::string& path,
                                                            int target_sample_rate = 24000);

}  // namespace phenex

#endif
