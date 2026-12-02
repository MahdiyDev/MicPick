// micpickvad.sys — adapter: DriverEntry, AddDevice, StartDevice, the private control
// interface (IOCTL) and the capture ring buffer.
//
// INITGUID here instantiates the DEFINE_GUID GUIDs (CLSID_Port*, IID_*) used by the driver.
#include <initguid.h>

#include "common.h"

// ---- globals -------------------------------------------------------------------------------

static const GUID kControlGuid = MICPICK_CONTROL_GUID_INIT;
static UNICODE_STRING g_ControlSymlink = {};
static PDRIVER_DISPATCH g_PcCreate = nullptr;
static PDRIVER_DISPATCH g_PcClose = nullptr;
static PDRIVER_DISPATCH g_PcCleanup = nullptr;
static PDRIVER_DISPATCH g_PcDeviceControl = nullptr;
static PDRIVER_UNLOAD g_PcUnload = nullptr;
static ULONG g_ControlTag = 'lrtC';  // FsContext marker for our control handles

// ---- allocation ----------------------------------------------------------------------------

void* __cdecl operator new(size_t size, POOL_FLAGS flags, ULONG tag) noexcept {
    return ExAllocatePool2(flags, size, tag);  // zero-initialised, non-executable
}
void __cdecl operator delete(void* p) {
    if (p) ExFreePoolWithTag(p, MICPICK_POOLTAG);
}
void __cdecl operator delete(void* p, size_t) {
    if (p) ExFreePoolWithTag(p, MICPICK_POOLTAG);
}

// ---- ring buffer ---------------------------------------------------------------------------

namespace {
struct Ring {
    KSPIN_LOCK lock;
    UCHAR* data;
    ULONG size;
    ULONG read;
    ULONG fill;
    ULONG underruns;
    ULONG overruns;
    LONG captureActive;
} g_Ring;

// While nobody is recording, keep at most 100 ms so capture starts with low latency.
constexpr ULONG kIdleMaxBytes = MICPICK_SAMPLE_RATE * MICPICK_BYTES_PER_FRAME / 10;

void DropOldestLocked(ULONG bytes) {
    if (bytes > g_Ring.fill) bytes = g_Ring.fill;
    g_Ring.read = (g_Ring.read + bytes) % g_Ring.size;
    g_Ring.fill -= bytes;
    g_Ring.overruns += bytes;
}
}  // namespace

NTSTATUS RingInit(ULONG bytes) {
    KeInitializeSpinLock(&g_Ring.lock);
    g_Ring.data = static_cast<UCHAR*>(ExAllocatePool2(POOL_FLAG_NON_PAGED, bytes, MICPICK_POOLTAG));
    if (!g_Ring.data) return STATUS_INSUFFICIENT_RESOURCES;
    g_Ring.size = bytes;
    return STATUS_SUCCESS;
}

void RingFree() {
    if (g_Ring.data) ExFreePoolWithTag(g_Ring.data, MICPICK_POOLTAG);
    g_Ring.data = nullptr;
}

void RingWrite(const UCHAR* src, ULONG len) {
    KIRQL irql;
    KeAcquireSpinLock(&g_Ring.lock, &irql);
    if (len > g_Ring.size) {  // keep only the newest ring-full
        g_Ring.overruns += len - g_Ring.size;
        src += len - g_Ring.size;
        len = g_Ring.size;
    }
    if (g_Ring.fill + len > g_Ring.size) DropOldestLocked(g_Ring.fill + len - g_Ring.size);
    ULONG wpos = (g_Ring.read + g_Ring.fill) % g_Ring.size;
    ULONG first = min(len, g_Ring.size - wpos);
    RtlCopyMemory(g_Ring.data + wpos, src, first);
    RtlCopyMemory(g_Ring.data, src + first, len - first);
    g_Ring.fill += len;
    if (g_Ring.captureActive == 0 && g_Ring.fill > kIdleMaxBytes) DropOldestLocked(g_Ring.fill - kIdleMaxBytes);
    KeReleaseSpinLock(&g_Ring.lock, irql);
}

ULONG RingRead(UCHAR* dst, ULONG len) {
    KIRQL irql;
    KeAcquireSpinLock(&g_Ring.lock, &irql);
    ULONG n = min(len, g_Ring.fill);
    n &= ~1UL;  // whole 16-bit samples only
    ULONG first = min(n, g_Ring.size - g_Ring.read);
    RtlCopyMemory(dst, g_Ring.data + g_Ring.read, first);
    RtlCopyMemory(dst + first, g_Ring.data, n - first);
    g_Ring.read = (g_Ring.read + n) % g_Ring.size;
    g_Ring.fill -= n;
    KeReleaseSpinLock(&g_Ring.lock, irql);
    return n;
}

void RingGetStatus(MICPICK_STATUS* s) {
    KIRQL irql;
    KeAcquireSpinLock(&g_Ring.lock, &irql);
    s->Version = MICPICK_DRIVER_VERSION;
    s->SampleRate = MICPICK_SAMPLE_RATE;
    s->RingBytes = g_Ring.size;
    s->FillBytes = g_Ring.fill;
    s->Underruns = g_Ring.underruns;
    s->Overruns = g_Ring.overruns;
    s->CaptureActive = static_cast<ULONG>(g_Ring.captureActive);
    s->Reserved = 0;
    KeReleaseSpinLock(&g_Ring.lock, irql);
}

void RingCaptureStarted() {
    KIRQL irql;
    KeAcquireSpinLock(&g_Ring.lock, &irql);
    ++g_Ring.captureActive;
    KeReleaseSpinLock(&g_Ring.lock, irql);
}

void RingCaptureStopped() {
    KIRQL irql;
    KeAcquireSpinLock(&g_Ring.lock, &irql);
    if (g_Ring.captureActive > 0) --g_Ring.captureActive;
    KeReleaseSpinLock(&g_Ring.lock, irql);
}

void RingCountUnderrun() {
    KIRQL irql;
    KeAcquireSpinLock(&g_Ring.lock, &irql);
    ++g_Ring.underruns;
    KeReleaseSpinLock(&g_Ring.lock, irql);
}

// ---- control interface IRP handling ---------------------------------------------------------
// PortCls owns the dispatch table. We intercept CREATE/CLEANUP/CLOSE/DEVICE_CONTROL: opens of
// our interface (reference string "\MicPickControl") are handled here and tagged via FsContext;
// everything else (kernel streaming) is forwarded to PortCls unchanged.

static bool IsControlFile(PFILE_OBJECT fo) { return fo && fo->FsContext == &g_ControlTag; }

static NTSTATUS Complete(PIRP irp, NTSTATUS status, ULONG_PTR info) {
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = info;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

_Dispatch_type_(IRP_MJ_CREATE) static DRIVER_DISPATCH DispatchCreate;
static NTSTATUS DispatchCreate(PDEVICE_OBJECT dev, PIRP irp) {
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT fo = sp->FileObject;
    if (fo && fo->RelatedFileObject == nullptr && fo->FileName.Length > sizeof(WCHAR)) {
        UNICODE_STRING name = fo->FileName;
        if (name.Buffer[0] == L'\\') {  // strip the leading separator
            name.Buffer++;
            name.Length -= sizeof(WCHAR);
            name.MaximumLength -= sizeof(WCHAR);
        }
        UNICODE_STRING ref;
        RtlInitUnicodeString(&ref, MICPICK_CONTROL_REFSTRING);
        if (RtlEqualUnicodeString(&name, &ref, TRUE)) {
            fo->FsContext = &g_ControlTag;
            fo->FsContext2 = nullptr;
            return Complete(irp, STATUS_SUCCESS, 0);
        }
    }
    return g_PcCreate(dev, irp);
}

_Dispatch_type_(IRP_MJ_CLEANUP) static DRIVER_DISPATCH DispatchCleanup;
static NTSTATUS DispatchCleanup(PDEVICE_OBJECT dev, PIRP irp) {
    if (IsControlFile(IoGetCurrentIrpStackLocation(irp)->FileObject)) return Complete(irp, STATUS_SUCCESS, 0);
    return g_PcCleanup(dev, irp);
}

_Dispatch_type_(IRP_MJ_CLOSE) static DRIVER_DISPATCH DispatchClose;
static NTSTATUS DispatchClose(PDEVICE_OBJECT dev, PIRP irp) {
    if (IsControlFile(IoGetCurrentIrpStackLocation(irp)->FileObject)) return Complete(irp, STATUS_SUCCESS, 0);
    return g_PcClose(dev, irp);
}

_Dispatch_type_(IRP_MJ_DEVICE_CONTROL) static DRIVER_DISPATCH DispatchDeviceControl;
static NTSTATUS DispatchDeviceControl(PDEVICE_OBJECT dev, PIRP irp) {
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (!IsControlFile(sp->FileObject)) return g_PcDeviceControl(dev, irp);

    const ULONG code = sp->Parameters.DeviceIoControl.IoControlCode;
    const ULONG inLen = sp->Parameters.DeviceIoControl.InputBufferLength;
    const ULONG outLen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID buf = irp->AssociatedIrp.SystemBuffer;  // METHOD_BUFFERED: validated copy

    switch (code) {
        case IOCTL_MICPICK_WRITE: {
            if (!buf || inLen == 0 || (inLen & 1) || inLen > MICPICK_MAX_WRITE_BYTES)
                return Complete(irp, STATUS_INVALID_PARAMETER, 0);
            RingWrite(static_cast<const UCHAR*>(buf), inLen);
            if (outLen >= sizeof(MICPICK_STATUS)) {
                RingGetStatus(static_cast<MICPICK_STATUS*>(buf));
                return Complete(irp, STATUS_SUCCESS, sizeof(MICPICK_STATUS));
            }
            return Complete(irp, STATUS_SUCCESS, 0);
        }
        case IOCTL_MICPICK_GET_STATUS:
            if (!buf || outLen < sizeof(MICPICK_STATUS)) return Complete(irp, STATUS_BUFFER_TOO_SMALL, 0);
            RingGetStatus(static_cast<MICPICK_STATUS*>(buf));
            return Complete(irp, STATUS_SUCCESS, sizeof(MICPICK_STATUS));
    }
    return Complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

// ---- PnP -----------------------------------------------------------------------------------

static NTSTATUS StartDevice(PDEVICE_OBJECT DeviceObject, PIRP Irp, PRESOURCELIST ResourceList) {
    PPORT topoPort = nullptr, wavePort = nullptr;
    PUNKNOWN topoMiniport = nullptr, waveMiniport = nullptr;

    NTSTATUS status = PcNewPort(&topoPort, CLSID_PortTopology);
    if (NT_SUCCESS(status)) status = CreateMiniportTopology(&topoMiniport);
    if (NT_SUCCESS(status)) status = topoPort->Init(DeviceObject, Irp, topoMiniport, nullptr, ResourceList);
    if (NT_SUCCESS(status)) status = PcRegisterSubdevice(DeviceObject, L"Topology", topoPort);

    if (NT_SUCCESS(status)) status = PcNewPort(&wavePort, CLSID_PortWaveRT);
    if (NT_SUCCESS(status)) status = CreateMiniportWaveRT(&waveMiniport);
    if (NT_SUCCESS(status)) status = wavePort->Init(DeviceObject, Irp, waveMiniport, nullptr, ResourceList);
    if (NT_SUCCESS(status)) status = PcRegisterSubdevice(DeviceObject, L"Wave", wavePort);

    // Topology "out" bridge -> wave "in" bridge: lets the endpoint builder see one microphone endpoint.
    if (NT_SUCCESS(status))
        status = PcRegisterPhysicalConnection(DeviceObject, topoPort, KSPIN_TOPO_BRIDGE, wavePort, KSPIN_WAVE_BRIDGE);

    if (NT_SUCCESS(status) && g_ControlSymlink.Buffer) IoSetDeviceInterfaceState(&g_ControlSymlink, TRUE);

    // Registered subdevices hold their own references.
    if (topoMiniport) topoMiniport->Release();
    if (waveMiniport) waveMiniport->Release();
    if (topoPort) topoPort->Release();
    if (wavePort) wavePort->Release();
    return status;
}

static NTSTATUS AddDevice(PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT PhysicalDeviceObject) {
    NTSTATUS status = PcAddAdapterDevice(DriverObject, PhysicalDeviceObject, PCPFNSTARTDEVICE(StartDevice),
                                         4 /* max subdevices */, 0);
    if (!NT_SUCCESS(status)) return status;
    UNICODE_STRING ref;
    RtlInitUnicodeString(&ref, MICPICK_CONTROL_REFSTRING);
    if (!g_ControlSymlink.Buffer) {
        // Failure here only disables the app feed; the endpoint still works (outputs silence).
        IoRegisterDeviceInterface(PhysicalDeviceObject, &kControlGuid, &ref, &g_ControlSymlink);
    }
    return STATUS_SUCCESS;
}

static VOID DriverUnload(PDRIVER_OBJECT DriverObject) {
    if (g_ControlSymlink.Buffer) {
        RtlFreeUnicodeString(&g_ControlSymlink);
        g_ControlSymlink = {};
    }
    if (g_PcUnload) g_PcUnload(DriverObject);
    RingFree();
}

extern "C" DRIVER_INITIALIZE DriverEntry;
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath) {
    // 500 ms ring: absorbs Bluetooth jitter; the app's rate controller keeps it near its target.
    NTSTATUS status = RingInit(MICPICK_SAMPLE_RATE * MICPICK_BYTES_PER_FRAME / 2);
    if (!NT_SUCCESS(status)) return status;

    status = PcInitializeAdapterDriver(DriverObject, RegistryPath, PDRIVER_ADD_DEVICE(AddDevice));
    if (!NT_SUCCESS(status)) {
        RingFree();
        return status;
    }
    g_PcCreate = DriverObject->MajorFunction[IRP_MJ_CREATE];
    g_PcCleanup = DriverObject->MajorFunction[IRP_MJ_CLEANUP];
    g_PcClose = DriverObject->MajorFunction[IRP_MJ_CLOSE];
    g_PcDeviceControl = DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL];
    DriverObject->MajorFunction[IRP_MJ_CREATE] = DispatchCreate;
    DriverObject->MajorFunction[IRP_MJ_CLEANUP] = DispatchCleanup;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DispatchClose;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchDeviceControl;
    g_PcUnload = DriverObject->DriverUnload;
    DriverObject->DriverUnload = DriverUnload;
    return STATUS_SUCCESS;
}
