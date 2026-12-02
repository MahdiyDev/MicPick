// micpickvad.sys — WaveRT miniport: one capture pin, 48 kHz / 16-bit / mono.
// There is no hardware: a 10 ms timer (plus every GetPosition call) advances the capture
// position by real elapsed time and copies PCM from the ring buffer into the WaveRT cyclic
// buffer, padding with silence on underrun.
#include "common.h"

namespace {

// ---- filter descriptor -------------------------------------------------------------------

KSDATARANGE_AUDIO g_StreamRanges[] = {{
    {sizeof(KSDATARANGE_AUDIO), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO), STATICGUIDOF(KSDATAFORMAT_SUBTYPE_PCM),
     STATICGUIDOF(KSDATAFORMAT_SPECIFIER_WAVEFORMATEX)},
    MICPICK_CHANNELS,     // MaximumChannels
    16,                   // MinimumBitsPerSample
    16,                   // MaximumBitsPerSample
    MICPICK_SAMPLE_RATE,  // MinimumSampleFrequency
    MICPICK_SAMPLE_RATE,  // MaximumSampleFrequency
}};
PKSDATARANGE g_StreamRangePtrs[] = {PKSDATARANGE(&g_StreamRanges[0])};

KSDATARANGE g_BridgeRanges[] = {{sizeof(KSDATARANGE), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
                                 STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG), STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE)}};
PKSDATARANGE g_BridgeRangePtrs[] = {&g_BridgeRanges[0]};

PCPIN_DESCRIPTOR g_WavePins[] = {
    // KSPIN_WAVE_HOST: capture stream to the audio engine
    {1, 1, 0, nullptr,
     {0, nullptr, 0, nullptr, SIZEOF_ARRAY(g_StreamRangePtrs), g_StreamRangePtrs, KSPIN_DATAFLOW_OUT,
      KSPIN_COMMUNICATION_SINK, &KSCATEGORY_AUDIO, &KSAUDFNAME_RECORDING_CONTROL, 0}},
    // KSPIN_WAVE_BRIDGE: from the topology filter
    {0, 0, 0, nullptr,
     {0, nullptr, 0, nullptr, SIZEOF_ARRAY(g_BridgeRangePtrs), g_BridgeRangePtrs, KSPIN_DATAFLOW_IN,
      KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, nullptr, 0}},
};

enum { KSNODE_WAVE_ADC = 0 };
PCNODE_DESCRIPTOR g_WaveNodes[] = {{0, nullptr, &KSNODETYPE_ADC, nullptr}};

PCCONNECTION_DESCRIPTOR g_WaveConnections[] = {
    {PCFILTER_NODE, KSPIN_WAVE_BRIDGE, KSNODE_WAVE_ADC, 1 /* node in */},
    {KSNODE_WAVE_ADC, 0 /* node out */, PCFILTER_NODE, KSPIN_WAVE_HOST},
};

PCFILTER_DESCRIPTOR g_WaveFilter = {
    0,
    nullptr,
    sizeof(PCPIN_DESCRIPTOR), SIZEOF_ARRAY(g_WavePins), g_WavePins,
    sizeof(PCNODE_DESCRIPTOR), SIZEOF_ARRAY(g_WaveNodes), g_WaveNodes,
    SIZEOF_ARRAY(g_WaveConnections), g_WaveConnections,
    0, nullptr,
};

bool IsSupportedFormat(PKSDATAFORMAT f) {
    if (!f || f->FormatSize < sizeof(KSDATAFORMAT_WAVEFORMATEX)) return false;
    if (!IsEqualGUIDAligned(f->MajorFormat, KSDATAFORMAT_TYPE_AUDIO) ||
        !IsEqualGUIDAligned(f->Specifier, KSDATAFORMAT_SPECIFIER_WAVEFORMATEX))
        return false;
    const WAVEFORMATEX* w = &reinterpret_cast<PKSDATAFORMAT_WAVEFORMATEX>(f)->WaveFormatEx;
    if (w->nChannels != MICPICK_CHANNELS || w->wBitsPerSample != 16 || w->nSamplesPerSec != MICPICK_SAMPLE_RATE)
        return false;
    if (w->wFormatTag == WAVE_FORMAT_PCM) return true;
    if (w->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->FormatSize >= sizeof(KSDATAFORMAT) + sizeof(WAVEFORMATEXTENSIBLE)) {
        const WAVEFORMATEXTENSIBLE* x = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(w);
        return IsEqualGUIDAligned(x->SubFormat, KSDATAFORMAT_SUBTYPE_PCM) && x->Samples.wValidBitsPerSample == 16;
    }
    return false;
}

// ---- stream --------------------------------------------------------------------------------

class CStream : public IMiniportWaveRTStream {
public:
    explicit CStream(PPORTWAVERTSTREAM port) : m_port(port) {
        m_port->AddRef();
        KeInitializeSpinLock(&m_lock);
        KeInitializeTimerEx(&m_timer, NotificationTimer);
        KeInitializeDpc(&m_dpc, TimerDpc, this);
    }

    STDMETHODIMP_(NTSTATUS) QueryInterface(REFIID riid, PVOID* ppv) override {
        if (IsEqualGUIDAligned(riid, IID_IUnknown) || IsEqualGUIDAligned(riid, IID_IMiniportWaveRTStream)) {
            *ppv = static_cast<IMiniportWaveRTStream*>(this);
            AddRef();
            return STATUS_SUCCESS;
        }
        *ppv = nullptr;
        return STATUS_INVALID_PARAMETER;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return ULONG(r);
    }

    STDMETHODIMP_(NTSTATUS) SetFormat(PKSDATAFORMAT) override { return STATUS_NOT_SUPPORTED; }

    STDMETHODIMP_(NTSTATUS) SetState(KSSTATE state) override {
        if (state == KSSTATE_RUN) {
            KIRQL irql;
            KeAcquireSpinLock(&m_lock, &irql);
            m_lastQpc = KeQueryPerformanceCounter(&m_freq).QuadPart;
            m_carry = 0;
            m_running = true;
            KeReleaseSpinLock(&m_lock, irql);
            if (!m_counted) {
                RingCaptureStarted();
                m_counted = true;
            }
            LARGE_INTEGER due;
            due.QuadPart = -10LL * 10000;  // 10 ms
            KeSetTimerEx(&m_timer, due, 10, &m_dpc);
        } else {
            StopTimer();
            KIRQL irql;
            KeAcquireSpinLock(&m_lock, &irql);
            if (m_running) Advance();  // account for time up to the pause
            m_running = false;
            if (state == KSSTATE_STOP) {
                m_writePos = 0;
                m_linear = 0;
            }
            KeReleaseSpinLock(&m_lock, irql);
            if (m_counted) {
                RingCaptureStopped();
                m_counted = false;
            }
        }
        return STATUS_SUCCESS;
    }

    STDMETHODIMP_(NTSTATUS) GetPosition(PKSAUDIO_POSITION pos) override {
        KIRQL irql;
        KeAcquireSpinLock(&m_lock, &irql);
        if (m_running) Advance();
        pos->PlayOffset = m_writePos;
        pos->WriteOffset = m_writePos;
        KeReleaseSpinLock(&m_lock, irql);
        return STATUS_SUCCESS;
    }

    STDMETHODIMP_(NTSTATUS) AllocateAudioBuffer(ULONG requested, PMDL* mdl, ULONG* actual, ULONG* offset,
                                                MEMORY_CACHING_TYPE* cache) override {
        if (requested == 0) return STATUS_INVALID_PARAMETER;
        ULONG size = requested - requested % MICPICK_BYTES_PER_FRAME;
        if (size > 4 * 1024 * 1024) return STATUS_INVALID_PARAMETER;
        PHYSICAL_ADDRESS high;
        high.QuadPart = MAXLONGLONG;
        PMDL m = m_port->AllocatePagesForMdl(high, size);
        if (!m) return STATUS_INSUFFICIENT_RESOURCES;
        auto* va = static_cast<UCHAR*>(m_port->MapAllocatedPages(m, MmCached));
        if (!va) {
            m_port->FreePagesFromMdl(m);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlZeroMemory(va, size);
        KIRQL irql;
        KeAcquireSpinLock(&m_lock, &irql);
        m_mdl = m;
        m_buffer = va;
        m_bufferSize = size;
        m_writePos = 0;
        KeReleaseSpinLock(&m_lock, irql);
        *mdl = m;
        *actual = size;
        *offset = 0;
        *cache = MmCached;
        return STATUS_SUCCESS;
    }

    STDMETHODIMP_(VOID) FreeAudioBuffer(PMDL mdl, ULONG) override {
        StopTimer();
        KIRQL irql;
        KeAcquireSpinLock(&m_lock, &irql);
        UCHAR* va = m_buffer;
        m_buffer = nullptr;
        m_bufferSize = 0;
        m_mdl = nullptr;
        KeReleaseSpinLock(&m_lock, irql);
        if (mdl) {
            if (va) m_port->UnmapAllocatedPages(va, mdl);
            m_port->FreePagesFromMdl(mdl);
        }
    }

    STDMETHODIMP_(VOID) GetHWLatency(KSRTAUDIO_HWLATENCY* l) override {
        l->FifoSize = 0;
        l->ChipsetDelay = 0;
        l->CodecDelay = 0;
    }
    STDMETHODIMP_(NTSTATUS) GetPositionRegister(KSRTAUDIO_HWREGISTER*) override { return STATUS_NOT_SUPPORTED; }
    STDMETHODIMP_(NTSTATUS) GetClockRegister(KSRTAUDIO_HWREGISTER*) override { return STATUS_NOT_SUPPORTED; }

private:
    ~CStream() {
        StopTimer();
        if (m_counted) RingCaptureStopped();
        if (m_mdl) {
            if (m_buffer) m_port->UnmapAllocatedPages(m_buffer, m_mdl);
            m_port->FreePagesFromMdl(m_mdl);
        }
        m_port->Release();
    }

    void StopTimer() {
        KeCancelTimer(&m_timer);
        if (KeGetCurrentIrql() == PASSIVE_LEVEL) KeFlushQueuedDpcs();
    }

    static VOID TimerDpc(PKDPC, PVOID ctx, PVOID, PVOID) {
        auto* self = static_cast<CStream*>(ctx);
        KeAcquireSpinLockAtDpcLevel(&self->m_lock);
        if (self->m_running) self->Advance();
        KeReleaseSpinLockFromDpcLevel(&self->m_lock);
    }

    // m_lock held. Produces exactly the frames corresponding to elapsed QPC time.
    void Advance() {
        const LONGLONG now = KeQueryPerformanceCounter(nullptr).QuadPart;
        const LONGLONG ticks = now - m_lastQpc;
        m_lastQpc = now;
        if (ticks <= 0 || !m_buffer || m_bufferSize == 0) return;
        const ULONGLONG num = ULONGLONG(ticks) * MICPICK_SAMPLE_RATE + m_carry;
        ULONGLONG frames = num / ULONGLONG(m_freq.QuadPart);
        m_carry = num % ULONGLONG(m_freq.QuadPart);
        ULONGLONG bytes = frames * MICPICK_BYTES_PER_FRAME;
        if (bytes > m_bufferSize) {  // stalled for longer than the buffer: skip ahead
            m_writePos = ULONG((m_writePos + bytes) % m_bufferSize);
            m_linear += bytes;
            return;
        }
        bool short_ = false;
        ULONG left = ULONG(bytes);
        while (left > 0) {
            ULONG chunk = min(left, m_bufferSize - m_writePos);
            ULONG got = RingRead(m_buffer + m_writePos, chunk);
            if (got < chunk) {
                RtlZeroMemory(m_buffer + m_writePos + got, chunk - got);
                short_ = true;
            }
            m_writePos = (m_writePos + chunk) % m_bufferSize;
            left -= chunk;
        }
        m_linear += bytes;
        if (short_) RingCountUnderrun();
    }

    LONG m_ref = 1;
    PPORTWAVERTSTREAM m_port;
    KSPIN_LOCK m_lock;
    KTIMER m_timer;
    KDPC m_dpc;
    LARGE_INTEGER m_freq = {};
    LONGLONG m_lastQpc = 0;
    ULONGLONG m_carry = 0;
    PMDL m_mdl = nullptr;
    UCHAR* m_buffer = nullptr;
    ULONG m_bufferSize = 0;
    ULONG m_writePos = 0;
    ULONGLONG m_linear = 0;
    bool m_running = false;
    bool m_counted = false;
};

// ---- miniport ------------------------------------------------------------------------------

class CMiniportWaveRT : public IMiniportWaveRT {
public:
    STDMETHODIMP_(NTSTATUS) QueryInterface(REFIID riid, PVOID* ppv) override {
        if (IsEqualGUIDAligned(riid, IID_IUnknown) || IsEqualGUIDAligned(riid, IID_IMiniport) ||
            IsEqualGUIDAligned(riid, IID_IMiniportWaveRT)) {
            *ppv = static_cast<IMiniportWaveRT*>(this);
            AddRef();
            return STATUS_SUCCESS;
        }
        *ppv = nullptr;
        return STATUS_INVALID_PARAMETER;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return ULONG(r);
    }

    STDMETHODIMP_(NTSTATUS) GetDescription(PPCFILTER_DESCRIPTOR* d) override {
        *d = &g_WaveFilter;
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG) override {
        return STATUS_NOT_IMPLEMENTED;  // PortCls default handler covers KSDATARANGE_AUDIO
    }

    STDMETHODIMP_(NTSTATUS) Init(PUNKNOWN, PRESOURCELIST, PPORTWAVERT port) override {
        m_port = port;
        m_port->AddRef();
        return STATUS_SUCCESS;
    }

    STDMETHODIMP_(NTSTATUS) NewStream(PMINIPORTWAVERTSTREAM* stream, PPORTWAVERTSTREAM portStream, ULONG pin,
                                      BOOLEAN capture, PKSDATAFORMAT format) override {
        *stream = nullptr;
        if (pin != KSPIN_WAVE_HOST || !capture) return STATUS_INVALID_PARAMETER;
        if (!IsSupportedFormat(format)) return STATUS_NO_MATCH;
        auto* s = new (POOL_FLAG_NON_PAGED, MICPICK_POOLTAG) CStream(portStream);
        if (!s) return STATUS_INSUFFICIENT_RESOURCES;
        *stream = s;  // reference from construction transfers to the caller
        return STATUS_SUCCESS;
    }

    STDMETHODIMP_(NTSTATUS) GetDeviceDescription(PDEVICE_DESCRIPTION d) override {
        RtlZeroMemory(d, sizeof(DEVICE_DESCRIPTION));
        d->Master = TRUE;
        d->ScatterGather = TRUE;
        d->Dma32BitAddresses = TRUE;
        d->InterfaceType = PCIBus;
        d->MaximumLength = 0xFFFFFFFF;
        return STATUS_SUCCESS;
    }

private:
    ~CMiniportWaveRT() {
        if (m_port) m_port->Release();
    }
    LONG m_ref = 1;
    PPORTWAVERT m_port = nullptr;
};

}  // namespace

NTSTATUS CreateMiniportWaveRT(PUNKNOWN* unknown) {
    auto* m = new (POOL_FLAG_NON_PAGED, MICPICK_POOLTAG) CMiniportWaveRT();
    if (!m) return STATUS_INSUFFICIENT_RESOURCES;
    *unknown = static_cast<IMiniportWaveRT*>(m);
    return STATUS_SUCCESS;
}
