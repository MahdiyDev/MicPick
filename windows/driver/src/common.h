// micpickvad.sys — common declarations.
#pragma once

#include <portcls.h>
#include <ksmedia.h>

#include "../include/micpick_ioctl.h"

#define MICPICK_POOLTAG 'kPcM'

// ---- allocation (C++ in kernel: no default operator new) ---------------------------------
// noexcept: the compiler must null-check the result before running constructors.
void* __cdecl operator new(size_t size, POOL_FLAGS flags, ULONG tag) noexcept;
void __cdecl operator delete(void* p);
void __cdecl operator delete(void* p, size_t);

// ---- capture ring buffer shared by the IOCTL writer and the WaveRT stream ----------------
// All functions are callable at IRQL <= DISPATCH_LEVEL.
NTSTATUS RingInit(ULONG bytes);
void RingFree();
// Appends PCM; drops the OLDEST data on overflow so latency stays bounded.
void RingWrite(_In_reads_bytes_(len) const UCHAR* src, ULONG len);
// Reads up to len bytes; returns the count actually read (caller pads with silence).
ULONG RingRead(_Out_writes_bytes_(len) UCHAR* dst, ULONG len);
void RingGetStatus(_Out_ MICPICK_STATUS* status);
void RingCaptureStarted();
void RingCaptureStopped();
void RingCountUnderrun();

// ---- miniport factories ------------------------------------------------------------------
NTSTATUS CreateMiniportWaveRT(_Out_ PUNKNOWN* unknown);
NTSTATUS CreateMiniportTopology(_Out_ PUNKNOWN* unknown);

// Pin ids shared by the filter descriptors and the physical connection.
enum : ULONG {
    KSPIN_WAVE_HOST = 0,     // capture streaming pin (to the audio engine)
    KSPIN_WAVE_BRIDGE = 1,   // bridge pin from topology
    KSPIN_TOPO_MIC = 0,      // microphone bridge pin (endpoint form factor)
    KSPIN_TOPO_BRIDGE = 1,   // bridge pin to wave
};
