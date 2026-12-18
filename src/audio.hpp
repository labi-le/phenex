#ifndef PHENEX_AUDIO_HPP
#define PHENEX_AUDIO_HPP

#include <span>
#include <string>

namespace phenex {

[[nodiscard]] std::span<const float> trim_trailing_silence(std::span<const float> samples,
                                                           int sample_rate);
[[nodiscard]] std::string encode_pcm16(std::span<const float> samples);
[[nodiscard]] std::string encode_wav_pcm16(std::span<const float> samples, int sample_rate);

}  // namespace phenex

#endif
