// Latency control for the virtual microphone feed (pure logic, unit-tested).
#pragma once
#include <algorithm>

namespace micpick {

// Drops a packet when far too much audio is buffered (e.g. after a Bluetooth burst).
// fill_ms is the last driver level we know; it is only refreshed by writes or a periodic poll,
// so a dropped packet is subtracted here — otherwise every packet until the next poll is dropped.
inline bool ShouldDropForLatency(double& fill_ms, double& ema_ms, double target_ms, double packet_ms) {
    if (ema_ms > 3 * target_ms && fill_ms > 3 * target_ms) {
        ema_ms = fill_ms;
        fill_ms -= packet_ms;
        return true;
    }
    return false;
}

// Resampling-ratio trim that steers the smoothed buffer level towards the target
// (±0.4 %: inaudible, corrects up to 4 ms per second of clock drift).
inline double LatencyTrim(double ema_ms, double target_ms) {
    constexpr double kMaxTrim = 0.004, kGain = 0.004;
    return 1.0 + std::clamp(kGain * (ema_ms - target_ms) / target_ms, -kMaxTrim, kMaxTrim);
}

}  // namespace micpick
