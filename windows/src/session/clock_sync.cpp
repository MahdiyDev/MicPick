#include "clock_sync.h"

namespace micpick {

bool ClockSync::AddSample(uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4) {
    // Differences are computed modulo 2^64 and interpreted as signed: valid while the two
    // clocks' epochs differ by less than ~292 years.
    const int64_t pcElapsed = static_cast<int64_t>(t4 - t1);
    const int64_t phoneHold = static_cast<int64_t>(t3 - t2);
    if (pcElapsed < 0 || phoneHold < 0) return false;
    const int64_t rtt = pcElapsed - phoneHold;
    if (rtt < 0) return false;
    const int64_t offset = (static_cast<int64_t>(t2 - t1) + static_cast<int64_t>(t3 - t4)) / 2;
    samples_[next_] = {rtt, offset};
    next_ = (next_ + 1) % kWindow;
    if (count_ < kWindow) ++count_;
    return true;
}

std::optional<ClockSync::Sample> ClockSync::Best() const {
    if (count_ == 0) return std::nullopt;
    Sample best = samples_[0];
    for (size_t i = 1; i < count_; ++i)
        if (samples_[i].rtt_ns < best.rtt_ns) best = samples_[i];
    return best;
}

std::optional<uint64_t> ClockSync::PhoneToPc(uint64_t phone_ns) const {
    auto b = Best();
    if (!b) return std::nullopt;
    return phone_ns - static_cast<uint64_t>(b->offset_ns);
}

}  // namespace micpick
