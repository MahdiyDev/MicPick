// High-pass voice filter: removes DC/rumble, leaves the speech band untouched.
#include <cmath>
#include <numbers>
#include <vector>

#include "../src/audio/voice_filter.h"
#include "test_framework.h"

using namespace micpick;

namespace {
// Steady-state gain (dB) of the filter for a sine at `freq`.
double GainDb(uint32_t rate, double freq) {
    VoiceFilter f;
    f.Reset(rate, 80.0);
    const size_t n = rate;  // 1 s; measure the last half (transient gone)
    std::vector<int16_t> x(n);
    for (size_t i = 0; i < n; ++i) x[i] = int16_t(std::lround(10000 * std::sin(2 * std::numbers::pi * freq * double(i) / rate)));
    double inSq = 0;
    for (size_t i = n / 2; i < n; ++i) inSq += double(x[i]) * x[i];
    f.Process(x.data(), x.size());
    double outSq = 0;
    for (size_t i = n / 2; i < n; ++i) outSq += double(x[i]) * x[i];
    return 10 * std::log10(outSq / inSq);
}
}  // namespace

TEST(voice_filter_frequency_response) {
    for (uint32_t rate : {16000u, 24000u, 48000u}) {
        CHECK(std::abs(GainDb(rate, 80) - (-3.01)) < 0.3);  // -3 dB at cutoff (Butterworth)
        CHECK(GainDb(rate, 40) < -11.0);                      // ~-12 dB one octave below
        CHECK(GainDb(rate, 20) < -23.0);                      // ~-24 dB two octaves below
        CHECK(std::abs(GainDb(rate, 300)) < 0.15);            // speech band untouched
        CHECK(std::abs(GainDb(rate, 3000)) < 0.05);
    }
}

TEST(voice_filter_removes_dc_and_can_be_disabled) {
    VoiceFilter f;
    f.Reset(48000);
    std::vector<int16_t> dc(48000, 5000);
    f.Process(dc.data(), dc.size());
    CHECK(std::abs(dc.back()) < 5);

    VoiceFilter off;
    off.Reset(48000);
    off.SetEnabled(false);
    std::vector<int16_t> y(100, 1234);
    off.Process(y.data(), y.size());
    CHECK(y[50] == 1234);
}

TEST(voice_filter_gain_and_soft_limiter) {
    VoiceFilter f;
    f.Reset(48000);
    f.SetEnabled(false);
    f.SetGainDb(12.0);  // x3.98
    std::vector<int16_t> quiet(10, 1000);
    f.Process(quiet.data(), quiet.size());
    CHECK(std::abs(quiet[5] - 3981) <= 1);  // linear region: exact gain

    std::vector<int16_t> loud = {30000, -30000, 32767, -32768};
    f.Process(loud.data(), loud.size());
    for (int16_t v : loud) CHECK(std::abs(int(v)) <= 32767 && std::abs(int(v)) > 30000);  // limited, not wrapped

    // Limiter is monotonic and continuous at the knee.
    CHECK(VoiceFilter::SoftLimit(0.5) == 0.5);
    CHECK(std::abs(VoiceFilter::SoftLimit(0.8) - 0.8) < 1e-12);
    CHECK(VoiceFilter::SoftLimit(1.2) > VoiceFilter::SoftLimit(1.0));
    CHECK(VoiceFilter::SoftLimit(100.0) <= 1.0);   // never exceeds full scale
    CHECK(VoiceFilter::SoftLimit(1.0) < 0.97);     // full-scale input is compressed, not clipped
}