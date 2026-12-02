// Splits what the phone sends into its two possible parts and mixes them back.
//   STREAM_START.source 0/1: microphone (or test tone), mono
//   source 2: phone playback audio, mono
//   source 3: stereo, left = microphone, right = phone playback audio
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace micpick {

// What the PC plays to its own speakers/headphones ("monitor").
enum class Monitor : int { Off = 0, Mic = 1, Phone = 2, Both = 3 };

inline void SplitPhoneAudio(const int16_t* pcm, size_t samples, uint8_t channels, uint8_t source,
                            std::vector<int16_t>& mic, std::vector<int16_t>& device) {
    mic.clear();
    device.clear();
    if (channels == 2) {
        for (size_t i = 0; i + 1 < samples; i += 2) {
            mic.push_back(pcm[i]);
            device.push_back(pcm[i + 1]);
        }
        return;
    }
    (source == 2 ? device : mic).assign(pcm, pcm + samples);
}

// out = a + b * b_gain, saturated to 16 bits. Either input may be empty.
inline void MixParts(const std::vector<int16_t>& a, const std::vector<int16_t>& b, float b_gain,
                     std::vector<int16_t>& out) {
    const size_t n = std::max(a.size(), b.size());
    out.assign(n, 0);
    for (size_t i = 0; i < n; ++i) {
        const float v = (i < a.size() ? float(a[i]) : 0.f) + (i < b.size() ? b[i] * b_gain : 0.f);
        out[i] = int16_t(std::clamp(v, -32768.f, 32767.f));
    }
}

}  // namespace micpick
