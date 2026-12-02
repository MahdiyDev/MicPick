// Resampler tests: output rate, block-boundary continuity, signal fidelity, ratio trim.
#include <cmath>
#include <numbers>

#include "../src/audio/resampler.h"
#include "test_framework.h"

using namespace micpick;

namespace {
std::vector<int16_t> Sine(double freq, uint32_t rate, size_t n, size_t offset = 0) {
    std::vector<int16_t> v(n);
    for (size_t i = 0; i < n; ++i)
        v[i] = int16_t(std::lround(16000 * std::sin(2 * std::numbers::pi * freq * double(i + offset) / rate)));
    return v;
}
}  // namespace

TEST(resampler_rate_conversion_counts) {
    for (uint32_t in : {16000u, 24000u, 44100u, 48000u}) {
        StreamResampler r;
        r.Reset(in, 48000);
        std::vector<int16_t> out;
        const size_t block = in / 100;  // 10 ms blocks
        for (int b = 0; b < 100; ++b) {  // 1 second
            auto x = Sine(440, in, block, size_t(b) * block);
            r.Process(x.data(), x.size(), out);
        }
        // 1 s of input -> 48000 output samples (within one sample of interpolation delay)
        CHECK(std::llabs(static_cast<long long>(out.size()) - 48000) <= 2);
    }
}

TEST(resampler_matches_reference_sine_across_blocks) {
    // 24 kHz 440 Hz sine in odd-sized blocks must equal a 48 kHz sine (delayed by one input sample).
    StreamResampler r;
    r.Reset(24000, 48000);
    std::vector<int16_t> out;
    size_t pos = 0;
    const size_t sizes[] = {240, 7, 113, 240, 1, 239};
    for (int rep = 0; rep < 20; ++rep)
        for (size_t s : sizes) {
            auto x = Sine(440, 24000, s, pos);
            pos += s;
            r.Process(x.data(), x.size(), out);
        }
    double maxErr = 0;
    for (size_t k = 100; k < out.size(); ++k) {
        // output k corresponds to input position (k/2 - 1)
        double tIn = double(k) / 2.0 - 1.0;
        double ref = 16000 * std::sin(2 * std::numbers::pi * 440 * tIn / 24000);
        maxErr = std::max(maxErr, std::abs(out[k] - ref));
    }
    // Linear interpolation error bound for 440 Hz at 24 kHz: A*(w*T)^2/8 ~ 26 LSB
    CHECK(maxErr < 40);
}

TEST(resampler_trim_changes_output_amount) {
    StreamResampler fast, slow;
    fast.Reset(48000, 48000);
    slow.Reset(48000, 48000);
    fast.SetTrim(1.004);
    slow.SetTrim(0.996);
    std::vector<int16_t> a, b;
    auto x = Sine(1000, 48000, 48000);
    fast.Process(x.data(), x.size(), a);
    slow.Process(x.data(), x.size(), b);
    CHECK(a.size() < 48000 && a.size() > 47750);  // ~0.4 % fewer samples
    CHECK(b.size() > 48000 && b.size() < 48250);  // ~0.4 % more samples
}
