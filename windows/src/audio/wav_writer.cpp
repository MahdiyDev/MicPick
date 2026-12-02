#include "wav_writer.h"

#include <vector>

namespace micpick {
namespace {
void Put16(std::FILE* f, uint16_t v) {
    uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)};
    std::fwrite(b, 1, 2, f);
}
void Put32(std::FILE* f, uint32_t v) {
    uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
    std::fwrite(b, 1, 4, f);
}
}  // namespace

bool WavWriter::Open(const std::wstring& path, uint32_t sample_rate, uint16_t channels) {
    Close();
    if (_wfopen_s(&f_, path.c_str(), L"wb") != 0 || !f_) {
        f_ = nullptr;
        return false;
    }
    channels_ = channels;
    data_bytes_ = 0;
    std::fwrite("RIFF", 1, 4, f_);
    Put32(f_, 0);  // patched on close
    std::fwrite("WAVEfmt ", 1, 8, f_);
    Put32(f_, 16);
    Put16(f_, 1);  // PCM
    Put16(f_, channels);
    Put32(f_, sample_rate);
    Put32(f_, sample_rate * channels * 2u);
    Put16(f_, static_cast<uint16_t>(channels * 2u));
    Put16(f_, 16);
    std::fwrite("data", 1, 4, f_);
    Put32(f_, 0);  // patched on close
    return true;
}

void WavWriter::WritePcm16(std::span<const uint8_t> pcm) {
    if (!f_) return;
    std::fwrite(pcm.data(), 1, pcm.size(), f_);
    data_bytes_ += pcm.size();
}

void WavWriter::WriteSilence(uint64_t frames) {
    if (!f_ || frames == 0) return;
    static const std::vector<uint8_t> zeros(8192, 0);
    uint64_t bytes = frames * 2ull * channels_;
    while (bytes > 0) {
        size_t n = static_cast<size_t>(bytes < zeros.size() ? bytes : zeros.size());
        std::fwrite(zeros.data(), 1, n, f_);
        bytes -= n;
        data_bytes_ += n;
    }
}

void WavWriter::Close() {
    if (!f_) return;
    // RIFF sizes are 32-bit; files over 4 GiB (~12 h at 48 kHz mono) are clamped.
    const uint32_t data = data_bytes_ > 0xFFFFFFF0ull ? 0xFFFFFFF0u : static_cast<uint32_t>(data_bytes_);
    std::fseek(f_, 4, SEEK_SET);
    Put32(f_, 36 + data);
    std::fseek(f_, 40, SEEK_SET);
    Put32(f_, data);
    std::fclose(f_);
    f_ = nullptr;
}

}  // namespace micpick
