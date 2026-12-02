// Feeds received audio into the MicPick virtual microphone driver (micpickvad.sys):
// resamples to 48 kHz, keeps the driver buffer near a latency target by trimming the
// resampling ratio (clock-drift compensation), and reopens the driver when it appears.
#pragma once
#include <windows.h>

#include <cstdint>
#include <mutex>
#include <vector>

#include "resampler.h"

namespace micpick {

enum class VirtualMicState { NotInstalled, Error, Ready, InUse };

struct VirtualMicStatus {
    VirtualMicState state = VirtualMicState::NotInstalled;
    double fill_ms = 0;
    uint32_t underruns = 0;
    uint32_t overruns_bytes = 0;
    double trim_ppm = 0;
};

class VirtualMicSink {
public:
    ~VirtualMicSink();

    // Starts a new stream at `in_rate`; `target_ms` is the buffer level to hold.
    void StartStream(uint32_t in_rate, double target_ms);
    // PCM16 mono samples at the stream rate. `lost_samples` of silence are inserted first.
    void Push(const int16_t* pcm, size_t n, size_t lost_samples);
    // Periodic: (re)opens the driver and refreshes the status. Cheap.
    void Poll();
    VirtualMicStatus Status() const;

private:
    bool OpenLocked();
    void CloseLocked();
    bool WriteLocked(const std::vector<int16_t>& pcm);

    mutable std::mutex mu_;
    HANDLE h_ = INVALID_HANDLE_VALUE;
    ULONGLONG next_open_try_ = 0;
    StreamResampler rs_;
    std::vector<int16_t> out_;
    double target_ms_ = 80;
    double fill_ema_ms_ = -1;
    VirtualMicStatus status_;
    bool was_active_ = false;
};

}  // namespace micpick
