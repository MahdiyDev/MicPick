#include "stream_stats.h"

#include <algorithm>
#include <numeric>

namespace micpick {

void StreamStats::Reset(uint64_t now_ns) {
    *this = StreamStats{};
    win_start_ns_ = now_ns;
}

uint32_t StreamStats::OnPacket(uint32_t seq, size_t wire_bytes, std::optional<int64_t> latency_ns) {
    uint32_t gap = 0;
    if (!have_seq_) {
        have_seq_ = true;
        // A stream starts at seq 0; anything before the first packet we saw was lost.
        gap = seq;
        expected_seq_ = seq + 1;
    } else {
        const uint32_t delta = seq - expected_seq_;  // modulo 2^32
        if (delta == 0) {
            expected_seq_ = seq + 1;
        } else if (delta < 0x80000000u) {
            gap = delta;
            expected_seq_ = seq + 1;
        } else {
            ++out_of_order_;  // older than expected: duplicate/reordered (not expected on RFCOMM)
        }
    }
    total_lost_ += gap;
    win_lost_ += gap;
    ++total_packets_;
    ++win_packets_;
    win_bytes_ += wire_bytes;
    if (latency_ns) win_latency_.push_back(*latency_ns);
    return gap;
}

LatencySummary StreamStats::Summarize(std::vector<int64_t> s) {
    LatencySummary r;
    if (s.empty()) return r;
    std::sort(s.begin(), s.end());
    r.samples = s.size();
    r.min_ns = s.front();
    r.max_ns = s.back();
    r.avg_ns = std::accumulate(s.begin(), s.end(), int64_t{0}) / static_cast<int64_t>(s.size());
    size_t idx = (s.size() * 95 + 99) / 100;  // nearest-rank p95
    r.p95_ns = s[std::clamp<size_t>(idx, 1, s.size()) - 1];
    return r;
}

WindowReport StreamStats::TakeWindow(uint64_t now_ns) {
    WindowReport r;
    r.seconds = static_cast<double>(now_ns - win_start_ns_) / 1e9;
    r.packets = win_packets_;
    r.wire_bytes = win_bytes_;
    r.lost = win_lost_;
    if (!win_latency_.empty()) r.latency = Summarize(std::move(win_latency_));
    win_latency_.clear();
    win_start_ns_ = now_ns;
    win_packets_ = win_bytes_ = win_lost_ = 0;
    return r;
}

}  // namespace micpick
