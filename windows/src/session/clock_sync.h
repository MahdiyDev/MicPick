// NTP-style clock offset estimation between phone and PC (PROTOCOL.md §5).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace micpick {

class ClockSync {
public:
    struct Sample {
        int64_t rtt_ns;
        int64_t offset_ns;  // phone_clock - pc_clock
    };

    // t1,t4: PC clock; t2,t3: phone clock. Returns false for impossible samples.
    bool AddSample(uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4);

    // Minimum-RTT sample among the last kWindow samples.
    std::optional<Sample> Best() const;

    // Converts a phone timestamp to PC clock using the best offset.
    std::optional<uint64_t> PhoneToPc(uint64_t phone_ns) const;

    void Reset() { count_ = 0; next_ = 0; }

    static constexpr size_t kWindow = 8;

private:
    std::array<Sample, kWindow> samples_{};
    size_t count_ = 0;
    size_t next_ = 0;
};

}  // namespace micpick
