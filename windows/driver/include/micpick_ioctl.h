// Shared between micpickvad.sys (kernel) and micpick.exe (user mode).
// The app writes 48 kHz / 16-bit / mono PCM into the driver; the driver exposes it as the
// "MicPick Microphone" capture endpoint.
#pragma once

// Control device interface. Opened by the app via CM_Get_Device_Interface_List.
// {9B3C6F4E-2D1A-4E7B-9C5D-6A8F1E2B3C4D}
#define MICPICK_CONTROL_GUID_INIT \
    { 0x9b3c6f4e, 0x2d1a, 0x4e7b, { 0x9c, 0x5d, 0x6a, 0x8f, 0x1e, 0x2b, 0x3c, 0x4d } }
#define MICPICK_CONTROL_REFSTRING L"MicPickControl"

#define MICPICK_DRIVER_VERSION 1
#define MICPICK_SAMPLE_RATE 48000
#define MICPICK_CHANNELS 1
#define MICPICK_BYTES_PER_FRAME 2
#define MICPICK_MAX_WRITE_BYTES (MICPICK_SAMPLE_RATE * MICPICK_BYTES_PER_FRAME)  // 1 s per call

// Input: PCM bytes (even length, <= MICPICK_MAX_WRITE_BYTES). Optional output: MICPICK_STATUS.
#define IOCTL_MICPICK_WRITE CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_WRITE_ACCESS)
// Output: MICPICK_STATUS.
#define IOCTL_MICPICK_GET_STATUS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_READ_ACCESS)

typedef struct _MICPICK_STATUS {
    unsigned long Version;
    unsigned long SampleRate;
    unsigned long RingBytes;      // ring capacity
    unsigned long FillBytes;      // bytes waiting to be captured
    unsigned long Underruns;      // capture periods padded with silence
    unsigned long Overruns;       // bytes dropped because the ring was full
    unsigned long CaptureActive;  // number of running capture streams (an app is recording)
    unsigned long Reserved;
} MICPICK_STATUS;
