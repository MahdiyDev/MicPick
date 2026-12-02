// Streaming linear-interpolation resampler with an adjustable ratio, used to convert the
// phone's rate (16/24/44.1/48 kHz) to the virtual microphone's 48 kHz and to absorb clock
// drift (the ratio is trimmed by a few tenths of a percent from the driver's buffer level).
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace micpick {

class StreamResampler {
public:
    void Reset(uint32_t in_rate, uint32_t out_rate);
    // Ratio trim: > 1 consumes input faster (fewer output samples), < 1 slower.
    void SetTrim(double trim) { trim_ = trim; }
    double trim() const { return trim_; }
    // Appends resampled output for `n` input samples to `out`.
    void Process(const int16_t* in, size_t n, std::vector<int16_t>& out);

private:
    double step_ = 1.0;   // input samples per output sample (before trim)
    double trim_ = 1.0;
    double t_ = -1.0;     // read position; -1 refers to prev_
    int16_t prev_ = 0;
};

}  // namespace micpick
