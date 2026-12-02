// Minimal PCM16 WAV file writer (used by the Phase 2 receiver to capture received streams).
#pragma once
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>

namespace micpick {

class WavWriter {
public:
    WavWriter() = default;
    ~WavWriter() { Close(); }
    WavWriter(const WavWriter&) = delete;
    WavWriter& operator=(const WavWriter&) = delete;

    bool Open(const std::wstring& path, uint32_t sample_rate, uint16_t channels);
    void WritePcm16(std::span<const uint8_t> pcm_le);
    void WriteSilence(uint64_t frames);
    void Close();  // patches RIFF sizes

    bool is_open() const { return f_ != nullptr; }
    uint64_t frames_written() const { return channels_ ? data_bytes_ / (2ull * channels_) : 0; }

private:
    std::FILE* f_ = nullptr;
    uint16_t channels_ = 0;
    uint64_t data_bytes_ = 0;
};

}  // namespace micpick
