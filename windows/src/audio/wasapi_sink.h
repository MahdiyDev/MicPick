// Plays received audio to a Windows output device (WASAPI shared mode), with the same latency
// control as the MicPick driver sink (buffer level + drift trim). Used for two things:
//  - VB-Audio "CABLE Input", so apps can record it from "CABLE Output" (works with Secure Boot on);
//  - the default speakers/headphones, to listen to the phone ("monitor").
#pragma once
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <cstdint>
#include <mutex>
#include <vector>

#include "resampler.h"
#include "virtual_mic_sink.h"  // VirtualMicStatus

namespace micpick {

class WasapiSink {
public:
    // `device_name`: part of the endpoint name to look for; nullptr = the default output device.
    explicit WasapiSink(const wchar_t* device_name) : name_(device_name) {}
    ~WasapiSink();
    void StartStream(uint32_t in_rate, double target_ms);
    // PCM16 mono at the stream rate; `lost_samples` of silence are inserted first.
    void Push(const int16_t* pcm, size_t n, size_t lost_samples);
    void Poll();  // (re)opens the device when it appears
    VirtualMicStatus Status() const;
    void Close();

private:
    bool OpenLocked();
    void CloseLocked();
    bool WriteLocked(const std::vector<int16_t>& mono);

    const wchar_t* name_;
    mutable std::mutex mu_;
    Microsoft::WRL::ComPtr<IAudioClient> client_;
    Microsoft::WRL::ComPtr<IAudioRenderClient> render_;
    UINT32 buffer_frames_ = 0;
    uint32_t mix_rate_ = 48000;
    uint16_t mix_channels_ = 2;
    bool mix_float_ = true;
    ULONGLONG next_open_try_ = 0;

    StreamResampler rs_;
    uint32_t in_rate_ = 48000;
    double target_ms_ = 80;
    double fill_ema_ms_ = -1;
    std::vector<int16_t> out_;
    VirtualMicStatus status_;
};

}  // namespace micpick
