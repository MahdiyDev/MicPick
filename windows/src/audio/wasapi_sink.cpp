#include "wasapi_sink.h"

#include <ks.h>
#include <ksmedia.h>
#include <propvarutil.h>

#include <algorithm>
#include <cstring>

#include "latency_control.h"

namespace micpick {
namespace {

// PKEY_Device_FriendlyName (defined here to avoid INITGUID in this TU)
constexpr PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

// Callers run on session/accept threads; give each a multithreaded COM apartment once.
void EnsureMta() {
    thread_local bool done = false;
    if (!done) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        done = true;
    }
}

bool NameContains(IMMDevice* dev, const wchar_t* text) {
    Microsoft::WRL::ComPtr<IPropertyStore> props;
    PROPVARIANT name;
    PropVariantInit(&name);
    const bool hit = SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) &&
                     SUCCEEDED(props->GetValue(kFriendlyName, &name)) && name.vt == VT_LPWSTR && wcsstr(name.pwszVal, text);
    PropVariantClear(&name);
    return hit;
}

// The first active render endpoint whose name contains `wanted`, or the default one when `wanted` is null.
Microsoft::WRL::ComPtr<IMMDevice> FindRenderDevice(const wchar_t* wanted) {
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> en;
    Microsoft::WRL::ComPtr<IMMDeviceCollection> col;
    Microsoft::WRL::ComPtr<IMMDevice> dev;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return nullptr;
    if (!wanted) {
        // Never monitor into VB-CABLE (it can become the default output when installed): that would
        // feed the phone back into the virtual microphone.
        if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || NameContains(dev.Get(), L"CABLE Input"))
            return nullptr;
        return dev;
    }
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return nullptr;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n; ++i)
        if (SUCCEEDED(col->Item(i, &dev)) && NameContains(dev.Get(), wanted)) return dev;
    return nullptr;}

}  // namespace

WasapiSink::~WasapiSink() { Close(); }

void WasapiSink::Close() {
    EnsureMta();
    std::lock_guard lk(mu_);
    CloseLocked();
}

void WasapiSink::CloseLocked() {
    if (client_) client_->Stop();
    render_.Reset();
    client_.Reset();
    status_ = {};
}

bool WasapiSink::OpenLocked() {
    if (client_) return true;
    const ULONGLONG now = GetTickCount64();
    if (now < next_open_try_) return false;
    next_open_try_ = now + 2000;
    EnsureMta();
    auto dev = FindRenderDevice(name_);
    if (!dev) {
        status_.state = VirtualMicState::NotInstalled;
        return false;
    }
    WAVEFORMATEX* mix = nullptr;
    Microsoft::WRL::ComPtr<IAudioClient> client;
    HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = client->GetMixFormat(&mix);
    if (SUCCEEDED(hr)) {
        const bool ext = mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE;
        const auto* x = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix);
        mix_float_ = mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || (ext && x->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        const bool pcm16 = mix->wBitsPerSample == 16 &&
                           (mix->wFormatTag == WAVE_FORMAT_PCM || (ext && x->SubFormat == KSDATAFORMAT_SUBTYPE_PCM));
        if (!(mix_float_ && mix->wBitsPerSample == 32) && !pcm16) hr = AUDCLNT_E_UNSUPPORTED_FORMAT;
        mix_rate_ = mix->nSamplesPerSec;
        mix_channels_ = mix->nChannels;
    }
    // 500 ms buffer: room for Bluetooth bursts; the latency control keeps the level near the target.
    if (SUCCEEDED(hr)) hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 5'000'000, 0, mix, nullptr);
    CoTaskMemFree(mix);
    if (SUCCEEDED(hr)) hr = client->GetBufferSize(&buffer_frames_);
    if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&render_));
    if (SUCCEEDED(hr)) hr = client->Start();
    if (FAILED(hr)) {
        render_.Reset();
        status_.state = VirtualMicState::Error;
        return false;
    }
    client_ = client;
    rs_.Reset(in_rate_, mix_rate_);
    fill_ema_ms_ = -1;
    status_.state = VirtualMicState::Ready;
    return true;
}

void WasapiSink::StartStream(uint32_t in_rate, double target_ms) {
    std::lock_guard lk(mu_);
    in_rate_ = in_rate;
    target_ms_ = target_ms;
    rs_.Reset(in_rate, mix_rate_);
    fill_ema_ms_ = -1;
}

bool WasapiSink::WriteLocked(const std::vector<int16_t>& mono) {
    UINT32 padding = 0;
    if (FAILED(client_->GetCurrentPadding(&padding))) {
        CloseLocked();  // device removed / reconfigured: reopen on the next poll
        return false;
    }
    UINT32 frames = std::min<UINT32>(UINT32(mono.size()), buffer_frames_ - padding);
    BYTE* data = nullptr;
    if (frames == 0 || FAILED(render_->GetBuffer(frames, &data))) return frames == 0;
    for (UINT32 i = 0; i < frames; ++i)
        for (uint16_t c = 0; c < mix_channels_; ++c) {
            if (mix_float_) reinterpret_cast<float*>(data)[i * mix_channels_ + c] = mono[i] / 32768.0f;
            else reinterpret_cast<int16_t*>(data)[i * mix_channels_ + c] = mono[i];
        }
    render_->ReleaseBuffer(frames, 0);
    return true;
}

void WasapiSink::Push(const int16_t* pcm, size_t n, size_t lost_samples) {
    EnsureMta();
    std::lock_guard lk(mu_);
    if (!OpenLocked()) return;
    UINT32 padding = 0;
    if (FAILED(client_->GetCurrentPadding(&padding))) {
        CloseLocked();
        return;
    }
    status_.fill_ms = padding * 1000.0 / mix_rate_;

    out_.clear();
    if (padding == 0) out_.assign(size_t(target_ms_ * mix_rate_ / 1000.0), 0);  // empty: pre-fill to the target
    if (lost_samples) {
        std::vector<int16_t> silence(std::min<size_t>(lost_samples, 48000), 0);
        rs_.Process(silence.data(), silence.size(), out_);
    }
    rs_.Process(pcm, n, out_);

    if (ShouldDropForLatency(status_.fill_ms, fill_ema_ms_, target_ms_, out_.size() * 1000.0 / mix_rate_)) return;
    if (!WriteLocked(out_)) return;
    fill_ema_ms_ = fill_ema_ms_ < 0 ? status_.fill_ms : 0.95 * fill_ema_ms_ + 0.05 * status_.fill_ms;
    rs_.SetTrim(LatencyTrim(fill_ema_ms_, target_ms_));
    status_.trim_ppm = (rs_.trim() - 1.0) * 1e6;
}

void WasapiSink::Poll() {
    EnsureMta();
    std::lock_guard lk(mu_);
    if (!OpenLocked()) return;
    UINT32 padding = 0;
    if (FAILED(client_->GetCurrentPadding(&padding))) CloseLocked();
    else status_.fill_ms = padding * 1000.0 / mix_rate_;
}

VirtualMicStatus WasapiSink::Status() const {
    std::lock_guard lk(mu_);
    return status_;
}

}  // namespace micpick
