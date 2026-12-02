# MicPick — Architecture & Feasibility (Phase 1)

MicPick turns an Android phone into a wireless microphone for a Windows PC, using
**Bluetooth Classic RFCOMM only**. It works fully offline. It uses no Wi-Fi, no cloud and no accounts.

This document covers the first eight deliverables: feasibility, technology stack,
Bluetooth transport, Windows virtual microphone architecture, a pointer to the protocol
spec, repository layout, roadmap and risks. The wire protocol has its own document:
[`protocol/PROTOCOL.md`](../protocol/PROTOCOL.md).

---

## 1. Technical feasibility analysis

| Requirement | Feasible? | Notes |
|---|---|---|
| Phone → PC audio over Bluetooth only | **Yes** | Bluetooth Classic RFCOMM is a reliable, ordered byte stream. Android (`BluetoothSocket`) and Windows (Winsock `AF_BTH`) both support it with public APIs. |
| 48 kHz mono 16-bit PCM | **Marginal** | Raw PCM needs 768 kbit/s plus about 3% framing. RFCOMM on a BR/EDR link in practice gives about 0.7–2 Mbit/s. Wi-Fi coexistence and range can drop it below 500 kbit/s. It works on good links, with no headroom. Opus (Phase 3) makes 48 kHz robust at 64–128 kbit/s. |
| 16/24 kHz PCM | **Yes** | 256/384 kbit/s. This leaves comfortable headroom on any working link. |
| Bluetooth LE for audio | **No (rejected)** | GATT throughput is too low and unpredictable across phones. LE Audio (LC3/ISO channels) is not exposed for app-defined streaming to a Windows app. |
| Genuine Windows recording device | **Yes, only with a kernel-mode audio driver** | WASAPI and MMDevice APIs can *use* endpoints but cannot *create* them. See §4. |
| Third-party apps can select it (Discord, Zoom, Teams, OBS, Meet) | **Yes** | Every endpoint created by a PortCls/ACX driver is a normal MMDevice capture endpoint. |
| Distribution to end users | **Restricted** | 64-bit Windows with Secure Boot loads only Microsoft-signed kernel drivers. This needs an EV certificate plus attestation or WHQL signing through Partner Center. Development uses test signing. See [`DRIVER.md`](DRIVER.md). |
| Low latency | **Yes, with caveats** | Bluetooth ACL scheduling adds bursty jitter of roughly 10–60 ms. The expected total is about 60–150 ms depending on profile. Real numbers are measured by the protocol's clock-sync mechanism, not estimated (§3.5). |
| Bluetooth RSSI on the UI | **Not available** | Neither Windows nor Android has a public API that reports RSSI for an *already connected* Classic device. We show link quality from measured throughput, RTT, sender queue depth and loss instead. |
| Screen-off operation on Android | **Yes** | Foreground service with type `microphone\|connectedDevice` plus a partial wake lock. On Android 14+, the service must be started while the app is visible. |
| Long sessions | **Yes, with drift compensation** | The phone ADC clock and the PC audio clock differ by up to ±100 ppm, which is about ±0.35 s of drift per hour. Phase 3 adds adaptive resampling driven by jitter-buffer fill level. Without it, the buffer eventually under- or overflows. |

**Conclusion:** the full system is feasible. Distribution needs Microsoft driver signing, which is
an organisational requirement rather than a technical one.

---

## 2. Recommended technology stack

### Windows
| Component | Technology |
|---|---|
| Language | C++20 (MSVC v143) |
| Build | CMake ≥ 3.25 + Ninja for user mode; MSBuild + WDK for the driver |
| Bluetooth | Winsock 2 `AF_BTH` / `BTHPROTO_RFCOMM`, `WSASetService` for the SDP record, `BluetoothAPIs` (`bthprops`) for device names |
| Audio monitoring (dev, Phase 3) | WASAPI shared-mode render |
| Virtual microphone (Phase 4) | Kernel-mode **PortCls WaveRT** miniport driver (wave and topology filters), structured after the WDK **SysVAD** sample, fed by the app via a private IOCTL device interface |
| UI (Phase 5) | Win32 + Direct2D/DirectWrite, `Shell_NotifyIcon` for the tray |
| Codec | PCM16 (MVP). Opus via vendored libopus (BSD) in Phase 3. |
| Tests | Self-contained test executables run by CTest. Shared binary test vectors with the Android side. |

### Android
| Component | Technology |
|---|---|
| Language | Kotlin 2.0 |
| UI | Jetpack Compose (Material 3) |
| Capture | `AudioRecord`, PCM 16-bit, `AudioTimestamp` (monotonic) for capture timing. Phone audio: `AudioPlaybackCapture` (MediaProjection consent, Android 10+); "Both" sends mic (left) and phone audio (right) as 16 kHz stereo; the PC mixes them and can play either to its speakers ("Listen") |
| Transport | `BluetoothSocket` RFCOMM via `createRfcommSocketToServiceRecord(UUID)` |
| Background | Foreground service (`microphone\|connectedDevice`), `PARTIAL_WAKE_LOCK` |
| SDK levels | minSdk 26, target/compile 35 |
| Build | Gradle 8.9 + AGP 8.7 |
| Tests | JVM unit tests (JUnit 4) against the shared protocol test vectors |

**Not used:** Electron, Flutter, React Native, web views, Wi-Fi, network sockets, cloud services.

---

## 3. Bluetooth transport architecture

### 3.1 Why RFCOMM
* It is a reliable, in-order byte stream. L2CAP and baseband ARQ handle retransmission, so
  there are no lost packets *within* a connection. "Loss" happens only when the sender
  drops data deliberately (to bound latency) or across a reconnect.
* It is supported on every Android device since API 5 and on every Windows Bluetooth stack.
* The A2DP/HFP profiles are not options here. A2DP sink on Windows is for media playback.
  HFP gives 8/16 kHz SCO audio, but it only reaches a Windows app as a headset endpoint
  owned by the Bluetooth driver, and Android cannot act as an HFP headset (HF role) for a PC.

### 3.2 Roles
```
 Android phone (RFCOMM client)                  Windows PC (RFCOMM server)
 ┌────────────────────────────┐                ┌──────────────────────────────┐
 │ MicService (foreground)    │                │ BtRfcommServer               │
 │  ├ AudioCapture / Synthetic│                │  ├ socket(AF_BTH) listen     │
 │  ├ Packetizer (PCM16)      │   RFCOMM       │  ├ SDP record (WSASetService) │
 │  ├ SendQueue (bounded)     │ ─────────────▶ │  ├ FrameReader → Session     │
 │  └ RfcommClient + reconnect│ ◀───────────── │  └ Ping/clock sync, STATS    │
 └────────────────────────────┘   control      └──────────────────────────────┘
```
* **The PC is the server.** It registers an SDP record with the MicPick service UUID
  `6d696370-6963-4b70-9c6b-1e2f7a4d8b53` and listens permanently.
* **The phone is the client.** The user picks a paired PC from the bonded-device list.
  The phone connects by UUID, and Android resolves the RFCOMM channel through SDP.
* Why the phone owns the connection: the phone holds the user's intent ("I am the mic now"),
  runs the foreground service, and is the side that loses the link (it moves around, goes to
  sleep). Reconnection logic is simplest where the intent lives. The PC only needs to keep listening.
* Pairing is done once, through the operating systems' own Bluetooth settings. The app does no
  discovery scans, so Android needs only `BLUETOOTH_CONNECT` and not `BLUETOOTH_SCAN` or location.
* The link is opened with the *secure* RFCOMM API (authenticated and encrypted, because the devices are paired).

### 3.3 Bandwidth budget
Per-packet overhead is 10 bytes of frame plus 16 bytes of AUDIO header, so 26 bytes.

| Profile | Codec | Rate | Frame | Payload/pkt | Pkts/s | Wire rate |
|---|---|---|---|---|---|---|
| Low latency | PCM16 | 24 kHz | 5 ms | 240 B | 200 | **426 kbit/s** |
| Balanced | PCM16 | 24 kHz | 10 ms | 480 B | 100 | **405 kbit/s** |
| High quality | PCM16 | 48 kHz | 10 ms | 960 B | 100 | **789 kbit/s** |
| *(Phase 3)* Balanced | Opus | 48 kHz | 10 ms | ~120 B | 100 | ~117 kbit/s |
| *(Phase 3)* High quality | Opus | 48 kHz | 10 ms | ~160 B | 100 | ~149 kbit/s |

The user can override the sample rate (16 / 24 / 44.1 / 48 kHz) for any profile.

### 3.4 Backpressure and latency bounding
`OutputStream.write()` on an RFCOMM socket blocks when the controller's buffers are full.
The capture thread must never block, so the Android pipeline is:

`AudioRecord thread → bounded SendQueue (≤ 200 ms of audio) → sender thread → socket`

When the queue is full, the **oldest** packet is dropped and counted. Latency therefore stays
bounded, and the PC sees a sequence gap. That gap is reported as loss and is filled with
silence or concealment by the jitter buffer (Phase 3).

### 3.5 Latency measurement (measured, not estimated)
* Every AUDIO packet carries `capture_time_ns`: the phone's `CLOCK_MONOTONIC` time at which the
  packet's first sample reached the ADC. It is derived from `AudioRecord.getTimestamp()`.
* The PC sends a PING every second. The phone answers with a PONG that carries its receive and send
  times. The PC computes the round-trip time and the clock offset θ NTP-style, using the
  minimum-RTT sample of the last 8.
* **capture→arrival latency** = `arrival_pc − (capture_phone − θ)`. Its error bound is ±RTT/2.
  The Phase 2 receiver reports min/avg/p95/max.
* Phase 3 adds jitter-buffer depth and WASAPI/driver buffer latency. Phase 6 adds an acoustic
  loop test: the PC plays a click, the phone mic hears it, and the PC detects the click in the
  stream. That is a true physical end-to-end number.

### 3.6 Connection lifecycle and reconnection
Full state machines are in `PROTOCOL.md` §6. In summary:
* Each side sends a PING at least every 1 s. If no valid frame arrives for 4 s, the link is
  considered dead, the socket is closed and both sides re-enter their waiting state.
* The phone reconnects with backoff of 0.5 → 1 → 2 → 4 → 5 s (capped), for as long as the user
  has not pressed Disconnect.
* The phone sends the same `session_id` on every reconnect. The PC recognises the returning phone,
  replaces any stale socket and keeps its settings. Audio captured during the outage is
  discarded, because this is real-time audio and nothing is backfilled.
* During an outage, the virtual microphone (Phase 4) stays present and outputs silence, so
  Discord/OBS never lose their selected device.

---

## 4. Windows virtual microphone architecture

### 4.1 What does *not* work
* **WASAPI / MMDevice API.** These are client APIs. They enumerate and open endpoints that
  already exist. No public user-mode API registers a new audio endpoint.
* **Audio Processing Objects (APOs).** APOs are DSP plug-ins loaded into the audio engine for an
  endpoint that *already exists*, owned by some driver. They cannot create a device. An APO on
  an existing mic would also replace that hardware mic's signal, which is unacceptable.
* **Loopback / "play to speakers and record the mix".** This is explicitly disallowed by the requirements,
  and it would also leak the audio to the speakers.
* **UMDF.** User-mode drivers cannot be PortCls/ACX audio miniports.

### 4.2 How endpoints are created
The Windows Audio Endpoint Builder creates an MMDevice endpoint for each **kernel streaming
(KS) filter** that an audio driver registers with the right pin categories and a physical
connection between a wave filter and a topology filter. The only ways to get a genuine
capture endpoint are therefore kernel-mode audio drivers:

| Option | Assessment |
|---|---|
| **PortCls + WaveRT miniport** (SysVAD pattern) | **Chosen.** This is the mature model, supported on Windows 10 and 11. The SysVAD sample (MIT-licensed, in Microsoft's Windows-driver-samples) shows a fully virtual capture endpoint driven by a timer instead of DMA hardware. |
| ACX (Audio Class eXtension, KMDF) | The newer model, Windows 11 only, with fewer virtual-device references. A reasonable future migration. Not needed now. |
| AVStream | Legacy-style, more boilerplate, no advantage here. |
| Third-party virtual cable (VB-Cable etc.) | Not ours, has licensing restrictions, and is still a "cable" with a stray render device. Rejected. |

### 4.3 Chosen design: `micpick-vad.sys`
```
 micpick.exe (user mode)                          micpick-vad.sys (kernel, PortCls)
 ┌──────────────────────┐   DeviceIoControl      ┌────────────────────────────────────────┐
 │ Bluetooth receiver   │   IOCTL_MICPICK_WRITE  │ Control device interface               │
 │ Jitter buffer +      │ ─────────────────────▶ │  (custom GUID, admin/SYSTEM + users RW) │
 │ drift resampler      │   48 kHz s16 mono      │        │                               │
 │ → 10 ms chunks       │   IOCTL_GET_STATUS     │        ▼                               │
 └──────────────────────┘ ◀───────────────────── │  Lock-free ring buffer (~500 ms)       │
                                                 │        │  timer DPC every 1 ms          │
                                                 │        ▼                               │
                                                 │  WaveRT capture stream (cyclic buffer) │──▶ Audio engine ──▶ Discord/OBS/…
                                                 │  Topology filter: bridge pin           │
                                                 │  KSNODETYPE_MICROPHONE                 │
                                                 └────────────────────────────────────────┘
```
* **A single capture endpoint**, "MicPick Microphone", appears under *Settings → System → Sound → Input*.
  There is no companion render device, so users cannot accidentally select a "cable" as speakers.
* **Formats:** 48 kHz, 16-bit, mono (plus 44.1 kHz). The app converts whatever the phone sends
  to the driver's format, so the driver contains no codec or resampling logic. Kernel code stays minimal.
* **Data path:** the app writes PCM chunks through a private IOCTL on a device interface that the
  driver registers alongside the PortCls interfaces. The driver hooks `IRP_MJ_CREATE`,
  `IRP_MJ_CLOSE` and `IRP_MJ_DEVICE_CONTROL`, handles its own interface, and forwards everything
  else to `PcDispatchIrp`. The capture stream's timer DPC copies from the ring into the WaveRT
  buffer and advances the position. On underrun it writes silence.
* **Root-enumerated** device (`ROOT\MicPickVAD`), installed by INF. No hardware is needed.
* **Security:** the control interface ACL allows only interactive users plus SYSTEM. Every IOCTL is
  `METHOD_BUFFERED` and bounds-checked, and the driver never parses untrusted Bluetooth data.

Driver installation, signing and the development procedure are in [`DRIVER.md`](DRIVER.md).

---

## 5. Audio protocol

Specified in [`protocol/PROTOCOL.md`](../protocol/PROTOCOL.md). Key points:
* Binary little-endian frames: `'M' 'P' ver type len16 payload crc32`.
* Handshake HELLO / HELLO_ACK with capability masks, then STREAM_START with the negotiated format.
* AUDIO packets carry stream id, sequence number, capture timestamp and sample count.
* PING/PONG serves as both heartbeat and clock sync. The PC sends STATS back to the phone.
* Both implementations (C++ and Kotlin) are verified against the **same binary test vectors** in
  `protocol/test-vectors/`. A third, independent PowerShell implementation
  (`scripts/gen-test-vectors.ps1`) generates those vectors.

### Codec evaluation
| | PCM 16-bit | Opus |
|---|---|---|
| Bandwidth (48 kHz mono) | 768 kbit/s | 32–128 kbit/s (transparent for voice at ≥ 64) |
| Algorithmic latency | 0 (frame size only) | frame + 2.5–6.5 ms lookahead (≈ 12.5–16.5 ms at 10 ms frames) |
| CPU | ~0 | Encode on phone ≈ 1–3% of one core. Decode on PC negligible. |
| Quality | Lossless | Perceptually transparent at 96–128 kbit/s. Built-in PLC/FEC. |
| Robustness on weak links | Poor at 48 kHz | Excellent |
| Implementation complexity | Trivial | Native libopus on both sides (NDK + CMake) |

**Decision:** the MVP ships **PCM16**, which is simplest and has no dependencies, so the transport,
timing and driver can be validated with nothing in the way. 48 kHz PCM is offered as "High quality"
for good links. Opus is already reserved in the protocol (codec id 1) and becomes the default for
Balanced/High quality in Phase 3.

---

## 6. Repository structure
```
MicPick/
├── protocol/                 # Transport-independent protocol spec + shared test vectors
│   ├── PROTOCOL.md
│   └── test-vectors/         # *.bin frames + vectors.txt manifest
├── windows/
│   ├── CMakeLists.txt
│   ├── src/
│   │   ├── protocol/         # C++ protocol codec (frame, messages, CRC32, stream reader)
│   │   ├── transport/        # Winsock RFCOMM server + SDP registration
│   │   ├── session/          # Handshake, heartbeat, clock sync, stats
│   │   ├── audio/            # WAV writer (P2); jitter buffer, resampler, WASAPI (P3)
│   │   └── apps/receiver/    # Phase 2 console receiver
│   ├── tests/                # Protocol + session unit tests (CTest)
│   └── driver/               # (Phase 4) micpick-vad PortCls driver, WDK/MSBuild
├── android/
│   ├── settings.gradle.kts, build.gradle.kts, gradlew(.bat)
│   └── app/src/main/java/dev/micpick/
│       ├── protocol/         # Kotlin protocol codec (mirror of C++)
│       ├── audio/            # AudioRecord capture, synthetic generator, level meter
│       ├── transport/        # RFCOMM client
│       ├── session/          # Connection manager, state machine, reconnection
│       ├── service/          # Foreground MicService
│       └── ui/               # Compose screens
├── docs/                     # Architecture, driver, build, testing docs
└── scripts/                  # Toolchain setup, test vector generation, build helpers
```

---

## 7. Development roadmap

| Phase | Scope | Exit criteria |
|---|---|---|
| **1 Research & architecture** | This document, PROTOCOL.md, DRIVER.md | Docs reviewed; risks identified |
| **2 Bluetooth prototype** | Android: capture/synthetic → PCM16 → RFCOMM, foreground service, minimal Compose UI. Windows: RFCOMM server + SDP, handshake, clock sync, stats, WAV dump. Shared protocol tests. | Builds cleanly; protocol tests pass on both sides; on real hardware, stream received offline, with throughput and latency measured and recorded in `docs/MEASUREMENTS.md` |
| **3 Audio pipeline** | Jitter buffer with concealment, adaptive drift resampler, WASAPI monitor output, Opus encode/decode | 1 h session without buffer under/overflow; loss tests pass |
| **4 Virtual microphone** | `micpick-vad.sys` (PortCls WaveRT), IOCTL feed from app, test-signed install | Appears in Settings → Input; works in Discord and OBS |
| **5 Complete apps** | Win32/Direct2D UI + tray; full Compose UI (Settings, Permissions, About); profiles; auto start | Feature list in the spec complete |
| **6 Testing & packaging** | Long-run, sleep/resume, screen-off tests; MSI/installer with driver; signed APK; acoustic latency test | Install docs; real-hardware test report |

---

## 8. Major technical risks

| # | Risk | Impact | Mitigation |
|---|---|---|---|
| R1 | **Kernel driver signing** for distribution (Secure Boot) | Users cannot install without Microsoft signing | Test signing for development. EV certificate plus attestation signing for release. Documented in DRIVER.md. |
| R2 | RFCOMM throughput too low for 48 kHz PCM on some links (Wi-Fi 2.4 GHz coexistence, distance, cheap radios) | Dropouts in HQ | Measure throughput, sender-queue drops trigger a UI warning, 24 kHz default, Opus in Phase 3 |
| R3 | Bluetooth jitter bursts (sniff mode, page scans, coexistence) | Glitches with a small jitter buffer | Per-profile jitter target, adaptive buffer, PLC |
| R4 | Clock drift phone vs PC (±100 ppm) | Under/overflow in long sessions | Adaptive resampler controlled by buffer fill (Phase 3) |
| R5 | Android OEM battery killers (Xiaomi, Samsung, Huawei) stopping the service | Stream stops with screen off | Foreground service + wake lock + battery-optimisation exemption prompt, documented per OEM |
| R6 | Android 14+ FGS restrictions: a microphone FGS cannot start from the background | PC "Start mic" fails when the phone app is backgrounded | The service is started with the microphone type when the user taps Connect (foreground). Mic capture is then allowed for the life of the service. |
| R7 | Windows SDP record cached by Android from pairing time | First connect fails with "service discovery failed" | `createRfcommSocketToServiceRecord` performs a fresh SDP query. Fallback: `fetchUuidsWithSdp()` + retry. Documented. |
| R8 | Kernel driver bugs → bug checks | System crashes | Minimal driver (no parsing, no codec), Driver Verifier + static analysis (CodeQL/SDV) in Phase 4, test on a VM first |
| R9 | Windows sleep/resume kills the Bluetooth socket | Session stops | Treated as a normal disconnect. The phone reconnects. The receiver re-registers SDP on radio power events (Phase 5). |
| R10 | No public RSSI API for connected Classic devices | "Signal strength" cannot be shown | Show link quality from throughput/RTT/drops. Documented as a platform limitation. |
