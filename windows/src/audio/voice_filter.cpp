#include "voice_filter.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace micpick {

void VoiceFilter::Reset(uint32_t sample_rate, double cutoff_hz) {
    // RBJ audio-EQ-cookbook high-pass, Q = 1/sqrt(2) (Butterworth).
    const double w0 = 2.0 * std::numbers::pi * cutoff_hz / double(sample_rate);
    const double alpha = std::sin(w0) / std::numbers::sqrt2;  // sin(w0)/(2Q), 2Q = sqrt(2)
    const double c = std::cos(w0);
    const double a0 = 1.0 + alpha;
    b0_ = (1.0 + c) / 2.0 / a0;
    b1_ = -(1.0 + c) / a0;
    b2_ = (1.0 + c) / 2.0 / a0;
    a1_ = -2.0 * c / a0;
    a2_ = (1.0 - alpha) / a0;
    x1_ = x2_ = y1_ = y2_ = 0;
}

void VoiceFilter::SetGainDb(double db) {
    gain_db_ = std::clamp(db, 0.0, 30.0);
    gain_ = std::pow(10.0, gain_db_ / 20.0);
}

double VoiceFilter::SoftLimit(double x) {
    // Linear up to the knee, then a tanh curve that approaches (but never reaches) full scale.
    constexpr double knee = 0.8;  // -1.9 dBFS
    const double a = std::abs(x);
    if (a <= knee) return x;
    const double y = knee + (1.0 - knee) * std::tanh((a - knee) / (1.0 - knee));
    return x < 0 ? -y : y;
}

void VoiceFilter::Process(int16_t* pcm, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        double v = pcm[i];
        if (enabled_) {
            const double y = b0_ * v + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
            x2_ = x1_;
            x1_ = v;
            y2_ = y1_;
            y1_ = y;
            v = y;
        }
        const double out = SoftLimit(v * gain_ / 32768.0) * 32767.0;
        pcm[i] = int16_t(std::lround(out));
    }
}

}  // namespace micpick
