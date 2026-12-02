// Virtual-mic latency control: burst recovery drops only the excess, trim steers to target.
#include "../src/audio/latency_control.h"
#include "test_framework.h"

using namespace micpick;

TEST(latency_burst_drops_only_the_excess) {
    // Balanced: target 80 ms. A Bluetooth burst left 280 ms buffered (> 3x target).
    // The level is not re-read between packets (poll runs every 500 ms), exactly as in the sink.
    double fill = 280, ema = 250;
    int dropped = 0;
    for (int i = 0; i < 50; ++i)  // 50 x 10 ms packets = one poll interval
        if (ShouldDropForLatency(fill, ema, 80, 10)) ++dropped;
    CHECK(dropped == 4);  // 280 -> 240 ms: drop 40 ms, not 500 ms
    CHECK(fill == 240);
}

TEST(latency_no_drop_at_normal_level) {
    double fill = 100, ema = 90;
    CHECK(!ShouldDropForLatency(fill, ema, 80, 10));
    CHECK(fill == 100 && ema == 90);
}

TEST(latency_trim_direction_and_limits) {
    CHECK(LatencyTrim(80, 80) == 1.0);
    CHECK(LatencyTrim(120, 80) > 1.0);    // too full -> consume faster
    CHECK(LatencyTrim(40, 80) < 1.0);     // too empty -> consume slower
    CHECK(LatencyTrim(10000, 80) == 1.004);  // never beyond +0.4 %
    CHECK(LatencyTrim(0, 80) > 0.9959);
}
