#include "virtual_mic_sink.h"

#include <cfgmgr32.h>
#include <winioctl.h>

#include <algorithm>
#include <string>

#include "../../driver/include/micpick_ioctl.h"
#include "latency_control.h"

namespace micpick {
namespace {


constexpr double kBytesPerMs = MICPICK_SAMPLE_RATE * MICPICK_BYTES_PER_FRAME / 1000.0;

std::wstring FindControlInterface() {
    static const GUID guid = MICPICK_CONTROL_GUID_INIT;
    ULONG len = 0;
    if (CM_Get_Device_Interface_List_SizeW(&len, const_cast<GUID*>(&guid), nullptr,
                                           CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || len <= 1)
        return {};
    std::wstring list(len, L'\0');
    if (CM_Get_Device_Interface_ListW(const_cast<GUID*>(&guid), nullptr, list.data(), len,
                                      CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS)
        return {};
    return std::wstring(list.c_str());  // first entry of the multi-sz
}

}  // namespace

VirtualMicSink::~VirtualMicSink() {
    std::lock_guard lk(mu_);
    CloseLocked();
}

bool VirtualMicSink::OpenLocked() {
    if (h_ != INVALID_HANDLE_VALUE) return true;
    const ULONGLONG now = GetTickCount64();
    if (now < next_open_try_) return false;
    next_open_try_ = now + 2000;
    const std::wstring path = FindControlInterface();
    if (path.empty()) {
        status_.state = VirtualMicState::NotInstalled;
        return false;
    }
    h_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                     OPEN_EXISTING, 0, nullptr);
    if (h_ == INVALID_HANDLE_VALUE) {
        status_.state = VirtualMicState::Error;  // installed but cannot be opened (e.g. access denied)
        return false;
    }
    status_.state = VirtualMicState::Ready;
    return true;
}

void VirtualMicSink::CloseLocked() {
    if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    h_ = INVALID_HANDLE_VALUE;
    status_ = {};
}

void VirtualMicSink::StartStream(uint32_t in_rate, double target_ms) {
    std::lock_guard lk(mu_);
    rs_.Reset(in_rate, MICPICK_SAMPLE_RATE);
    target_ms_ = target_ms;
    fill_ema_ms_ = -1;
}

bool VirtualMicSink::WriteLocked(const std::vector<int16_t>& pcm) {
    size_t off = 0;
    while (off < pcm.size()) {
        const size_t n = std::min<size_t>(pcm.size() - off, MICPICK_MAX_WRITE_BYTES / 2);
        MICPICK_STATUS st{};
        DWORD ret = 0;
        if (!DeviceIoControl(h_, IOCTL_MICPICK_WRITE, const_cast<int16_t*>(pcm.data() + off), DWORD(n * 2), &st,
                             sizeof st, &ret, nullptr)) {
            CloseLocked();  // driver removed/disabled: reopen later
            return false;
        }
        if (ret >= sizeof st) {
            status_.fill_ms = st.FillBytes / kBytesPerMs;
            status_.underruns = st.Underruns;
            status_.overruns_bytes = st.Overruns;
            status_.state = st.CaptureActive ? VirtualMicState::InUse : VirtualMicState::Ready;
        }
        off += n;
    }
    return true;
}

void VirtualMicSink::Push(const int16_t* pcm, size_t n, size_t lost_samples) {
    std::lock_guard lk(mu_);
    if (!OpenLocked()) return;
    out_.clear();
    if (lost_samples) {
        std::vector<int16_t> silence(std::min<size_t>(lost_samples, 48000), 0);
        rs_.Process(silence.data(), silence.size(), out_);
    }
    rs_.Process(pcm, n, out_);

    const bool active = status_.state == VirtualMicState::InUse;
    if (active && !was_active_) fill_ema_ms_ = -1;  // an app just started recording
    was_active_ = active;

    if (active && ShouldDropForLatency(status_.fill_ms, fill_ema_ms_, target_ms_, out_.size() / (MICPICK_SAMPLE_RATE / 1000.0)))
        return;
    if (!WriteLocked(out_)) return;

    if (status_.state == VirtualMicState::InUse) {
        // Smooth the (bursty) level and trim the ratio towards the target.
        fill_ema_ms_ = fill_ema_ms_ < 0 ? status_.fill_ms : 0.95 * fill_ema_ms_ + 0.05 * status_.fill_ms;
        rs_.SetTrim(LatencyTrim(fill_ema_ms_, target_ms_));
    } else {
        rs_.SetTrim(1.0);
    }
    status_.trim_ppm = (rs_.trim() - 1.0) * 1e6;
}

void VirtualMicSink::Poll() {
    std::lock_guard lk(mu_);
    if (!OpenLocked()) return;
    MICPICK_STATUS st{};
    DWORD ret = 0;
    if (!DeviceIoControl(h_, IOCTL_MICPICK_GET_STATUS, nullptr, 0, &st, sizeof st, &ret, nullptr) || ret < sizeof st) {
        CloseLocked();
        return;
    }
    status_.fill_ms = st.FillBytes / kBytesPerMs;
    status_.underruns = st.Underruns;
    status_.overruns_bytes = st.Overruns;
    status_.state = st.CaptureActive ? VirtualMicState::InUse : VirtualMicState::Ready;
}

VirtualMicStatus VirtualMicSink::Status() const {
    std::lock_guard lk(mu_);
    return status_;
}

}  // namespace micpick
