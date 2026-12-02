// micpickvad.sys — topology miniport: a single microphone bridge pin connected straight to
// the bridge pin that leads to the wave filter. KSNODETYPE_MICROPHONE makes Windows present
// the endpoint as a microphone; the pin Name GUID gives it the name "MicPick Microphone"
// (registered under MediaCategories by the INF).
#include "common.h"

// {D7A3C2A1-5B6E-4F1D-8C9A-0E3B7F2A6D41}
static const GUID kMicPickPinName = {0xd7a3c2a1, 0x5b6e, 0x4f1d, {0x8c, 0x9a, 0x0e, 0x3b, 0x7f, 0x2a, 0x6d, 0x41}};

namespace {

KSDATARANGE g_TopoBridgeRanges[] = {{sizeof(KSDATARANGE), 0, 0, 0, STATICGUIDOF(KSDATAFORMAT_TYPE_AUDIO),
                                     STATICGUIDOF(KSDATAFORMAT_SUBTYPE_ANALOG),
                                     STATICGUIDOF(KSDATAFORMAT_SPECIFIER_NONE)}};
PKSDATARANGE g_TopoBridgeRangePtrs[] = {&g_TopoBridgeRanges[0]};

PCPIN_DESCRIPTOR g_TopoPins[] = {
    // KSPIN_TOPO_MIC
    {0, 0, 0, nullptr,
     {0, nullptr, 0, nullptr, SIZEOF_ARRAY(g_TopoBridgeRangePtrs), g_TopoBridgeRangePtrs, KSPIN_DATAFLOW_IN,
      KSPIN_COMMUNICATION_NONE, &KSNODETYPE_MICROPHONE, &kMicPickPinName, 0}},
    // KSPIN_TOPO_BRIDGE (to wave filter)
    {0, 0, 0, nullptr,
     {0, nullptr, 0, nullptr, SIZEOF_ARRAY(g_TopoBridgeRangePtrs), g_TopoBridgeRangePtrs, KSPIN_DATAFLOW_OUT,
      KSPIN_COMMUNICATION_NONE, &KSCATEGORY_AUDIO, nullptr, 0}},
};

PCCONNECTION_DESCRIPTOR g_TopoConnections[] = {
    {PCFILTER_NODE, KSPIN_TOPO_MIC, PCFILTER_NODE, KSPIN_TOPO_BRIDGE},
};

PCFILTER_DESCRIPTOR g_TopoFilter = {
    0,
    nullptr,
    sizeof(PCPIN_DESCRIPTOR), SIZEOF_ARRAY(g_TopoPins), g_TopoPins,
    sizeof(PCNODE_DESCRIPTOR), 0, nullptr,
    SIZEOF_ARRAY(g_TopoConnections), g_TopoConnections,
    0, nullptr,
};

class CMiniportTopology : public IMiniportTopology {
public:
    STDMETHODIMP_(NTSTATUS) QueryInterface(REFIID riid, PVOID* ppv) override {
        if (IsEqualGUIDAligned(riid, IID_IUnknown) || IsEqualGUIDAligned(riid, IID_IMiniport) ||
            IsEqualGUIDAligned(riid, IID_IMiniportTopology)) {
            *ppv = static_cast<IMiniportTopology*>(this);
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
        *d = &g_TopoFilter;
        return STATUS_SUCCESS;
    }
    STDMETHODIMP_(NTSTATUS) DataRangeIntersection(ULONG, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG) override {
        return STATUS_NOT_IMPLEMENTED;
    }
    STDMETHODIMP_(NTSTATUS) Init(PUNKNOWN, PRESOURCELIST, PPORTTOPOLOGY port) override {
        m_port = port;
        m_port->AddRef();
        return STATUS_SUCCESS;
    }

private:
    ~CMiniportTopology() {
        if (m_port) m_port->Release();
    }
    LONG m_ref = 1;
    PPORTTOPOLOGY m_port = nullptr;
};

}  // namespace

NTSTATUS CreateMiniportTopology(PUNKNOWN* unknown) {
    auto* m = new (POOL_FLAG_NON_PAGED, MICPICK_POOLTAG) CMiniportTopology();
    if (!m) return STATUS_INSUFFICIENT_RESOURCES;
    *unknown = static_cast<IMiniportTopology*>(m);
    return STATUS_SUCCESS;
}
