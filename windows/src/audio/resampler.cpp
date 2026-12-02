#include "resampler.h"

#include <cmath>

namespace micpick {

void StreamResampler::Reset(uint32_t in_rate, uint32_t out_rate) {
    step_ = double(in_rate) / double(out_rate);
    trim_ = 1.0;
    t_ = -1.0;
    prev_ = 0;
}

void StreamResampler::Process(const int16_t* in, size_t n, std::vector<int16_t>& out) {
    if (n == 0) return;
    const double step = step_ * trim_;
    const double end = double(n) - 1.0;
    double t = t_;
    out.reserve(out.size() + size_t((end - t) / step) + 2);
    while (t < end) {
        const double fl = std::floor(t);
        const long i = long(fl);
        const double f = t - fl;
        const double a = i < 0 ? prev_ : in[i];
        const double b = in[i + 1];
        out.push_back(int16_t(std::lround(a + (b - a) * f)));
        t += step;
    }
    t_ = t - double(n);  // re-base so that -1 is the last sample of this block
    prev_ = in[n - 1];
}

}  // namespace micpick
