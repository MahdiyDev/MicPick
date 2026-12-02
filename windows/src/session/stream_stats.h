// Per-stream receive statistics: sequence-gap loss, throughput and latency windows.
#pragma once
#include <cstdint>
#include <optional>
#include <vector>

namespace micpick {

struct LatencySummary {
    int64_t min_ns = 0, avg_ns = 0, p95_ns = 0, max_ns = 0;
    size_t samples = 0;
};

struct WindowReport {
    double seconds = 0;
    uint64_t packets = 0;
    uint64_t wire_bytes = 0;
    uint64_t lost = 0;
    std::optional<LatencySummary> latency;
};

class StreamStats {
public:
    void Reset(uint64_t now_ns);

    // Returns the number of packets missing immediately before this one (0 normally).
    uint32_t OnPacket(uint32_t seq, size_t wire_bytes, std::optional<int64_t> latency_ns);
    // Bytes of non-audio frames (counted in throughput only).
    void OnOtherBytes(size_t wire_bytes) { win_bytes_ += wire_bytes; }

    // Closes the current window and starts a new one.
    WindowReport TakeWindow(uint64_t now_ns);

    uint64_t total_packets() const { return total_packets_; }
    uint64_t total_lost() const { return total_lost_; }
    uint64_t out_of_order() const { return out_of_order_; }

    static LatencySummary Summarize(std::vector<int64_t> samples);

private:
    bool have_seq_ = false;
    uint32_t expected_seq_ = 0;
    uint64_t total_packets_ = 0, total_lost_ = 0, out_of_order_ = 0;
    uint64_t win_start_ns_ = 0, win_packets_ = 0, win_bytes_ = 0, win_lost_ = 0;
    std::vector<int64_t> win_latency_;
};

}  // namespace micpick
