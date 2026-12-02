# MicPick Wire Protocol — version 1

This document is the single source of truth for the protocol between the Android sender
("**A**", the phone) and the Windows receiver ("**W**", the PC). It does not depend on the
transport, but it is designed for an RFCOMM byte stream, which is reliable and in-order.

Two implementations exist. Both must stay byte-for-byte compatible with this document and with the
vectors in [`test-vectors/`](test-vectors/):
* C++: `windows/src/protocol/`
* Kotlin: `android/app/src/main/java/dev/micpick/protocol/`

## 1. Conventions
* All integers are **little-endian**, unsigned unless marked `i`.
* `str` = `u8 length` followed by `length` bytes of UTF-8 (0–255 bytes, no terminator).
* Times are nanoseconds on the sender's **monotonic** clock (Android `System.nanoTime()` /
  `CLOCK_MONOTONIC`; Windows `QueryPerformanceCounter` scaled to ns). Each side has its own
  epoch. Times are only ever compared through the clock-offset estimate (§5).
* Bluetooth service UUID (SDP): **`6d696370-6963-4b70-9c6b-1e2f7a4d8b53`**.

## 2. Frame format
```
 offset  size  field
 0       1     magic0      = 0x4D ('M')
 1       1     magic1      = 0x50 ('P')
 2       1     version     = 0x01
 3       1     type        (see §3)
 4       2     payload_len (0 … 4096)
 6       N     payload
 6+N     4     crc32       CRC-32/ISO-HDLC over bytes [0, 6+N)
```
* Overhead is 10 bytes per frame. The maximum frame is 4106 bytes.
* CRC-32/ISO-HDLC: polynomial 0x04C11DB7 reflected (0xEDB88320), init 0xFFFFFFFF, xorout
  0xFFFFFFFF. Check value: `crc32("123456789") = 0xCBF43926`.
* **Receiver parsing rules**
  1. Search for `4D 50`. Skip (and count) any bytes before the magic.
  2. If `payload_len > 4096`, the header is bogus: drop one byte and go back to step 1.
  3. Wait until the whole frame is buffered. If the CRC does not match, drop one byte and go back to step 1.
  4. If `version ≠ 1`, see §6.4.
  5. Ignore unknown `type` values (forward compatibility).
* **Payload rules:** a payload that is *shorter* than the fields listed for its type is malformed
  and is ignored and counted. *Extra* trailing bytes are ignored, which lets future versions append fields.

## 3. Message types

| Type | Name | Direction | Purpose |
|---|---|---|---|
| 0x01 | HELLO | A→W | Start of handshake, capabilities |
| 0x02 | HELLO_ACK | W→A | Handshake answer |
| 0x03 | STREAM_START | A→W | Announce audio format of a new stream |
| 0x04 | STREAM_START_ACK | W→A | Accept/reject the format |
| 0x05 | STREAM_STOP | A→W | Stream ended |
| 0x06 | CONTROL | W→A | Remote commands from the PC UI |
| 0x10 | AUDIO | A→W | Audio payload |
| 0x20 | PING | both | Heartbeat + clock sync request |
| 0x21 | PONG | both | Heartbeat + clock sync reply |
| 0x30 | STATS | W→A | Receiver statistics for the phone UI |
| 0x7E | BYE | both | Orderly disconnect |
| 0x7F | ERROR | both | Error report |

### 3.1 HELLO (0x01) A→W
| Field | Type | Notes |
|---|---|---|
| session_id | u64 | Random, generated once per *user-initiated* connect. Reused on every automatic reconnect. |
| codec_mask | u32 | bit0 = PCM16, bit1 = OPUS |
| rate_mask | u32 | bit0 = 16000, bit1 = 24000, bit2 = 44100, bit3 = 48000 (rates the phone's mic supports) |
| device_name | str | e.g. "Pixel 8" |
| app_version | str | e.g. "0.2.0" |

### 3.2 HELLO_ACK (0x02) W→A
| Field | Type | Notes |
|---|---|---|
| status | u8 | §3.13 |
| codec_mask | u32 | Codecs W can decode |
| rate_mask | u32 | Rates W accepts |
| server_name | str | PC name |
| app_version | str | |

### 3.3 STREAM_START (0x03) A→W
| Field | Type | Notes |
|---|---|---|
| stream_id | u16 | Increments with every new stream (wraps) |
| codec | u8 | 0 = PCM16LE, 1 = OPUS |
| channels | u8 | 1 (mono), or 2 when source = 3. Stereo samples are interleaved (left, right). |
| sample_rate | u32 | One of the rates in both masks |
| frame_samples | u16 | Samples per channel per AUDIO packet (nominal) |
| bitrate | u32 | bit/s of payload (PCM: rate·16·channels) |
| profile | u8 | 0 = low latency, 1 = balanced, 2 = high quality, 3 = custom |
| source | u8 | 0 = microphone, 1 = synthetic test signal, 2 = phone playback audio, 3 = microphone + playback as stereo: left = microphone, right = playback (A caps the rate at 16 kHz to fit the link). W applies voice processing to the microphone part only, mixes the parts to mono for its outputs, and can monitor either part. |

### 3.4 STREAM_START_ACK (0x04) W→A
| Field | Type |
|---|---|
| stream_id | u16 |
| status | u8 |

### 3.5 STREAM_STOP (0x05) A→W
| Field | Type | Notes |
|---|---|---|
| stream_id | u16 | |
| reason | u8 | 0 = user, 1 = error, 2 = reconfigure, 3 = remote request |

### 3.6 CONTROL (0x06) W→A
| Field | Type | Notes |
|---|---|---|
| command | u8 | 1 = START_MIC, 2 = STOP_MIC, 3 = SET_PROFILE |
| arg | u8 | Profile id for SET_PROFILE, otherwise 0 |

### 3.7 AUDIO (0x10) A→W
| Field | Type | Notes |
|---|---|---|
| stream_id | u16 | Must match the active stream. Otherwise the packet is dropped. |
| seq | u32 | 0 for the first packet of a stream, +1 per packet (wraps) |
| capture_time_ns | u64 | Phone monotonic time of the first sample at the ADC. 0 = unknown. |
| sample_count | u16 | Samples per channel in this packet |
| data | bytes | PCM16LE: `sample_count·channels·2` bytes. OPUS: one Opus packet. |

The AUDIO header is 16 bytes.

### 3.8 PING (0x20) / 3.9 PONG (0x21)
PING: `ping_id u32, t1 u64` (t1 = sender time at send).
PONG: `ping_id u32, t1 u64 (echoed), t2 u64 (responder time at PING receipt), t3 u64 (responder time at PONG send)`.

### 3.10 STATS (0x30) W→A
| Field | Type | Notes |
|---|---|---|
| stream_id | u16 | |
| packets_received | u32 | In this stream |
| packets_lost | u32 | Sum of sequence gaps |
| bytes_per_sec | u32 | Measured wire throughput, last second |
| latency_us | i32 | Mean capture→arrival over the last second. −1 = not yet known. |
| rtt_us | u32 | Best RTT of the current clock-sync window |
| buffer_ms | u16 | Receiver buffer depth (0 in Phase 2) |

### 3.11 BYE (0x7E)
`reason u8`: 0 = user, 1 = shutdown, 2 = timeout, 3 = replaced by a newer connection.

### 3.12 ERROR (0x7F)
`code u16` (status codes below), `message str`.

### 3.13 Status codes
| Code | Name |
|---|---|
| 0 | OK |
| 1 | VERSION_UNSUPPORTED |
| 2 | BUSY (another phone with a different session is connected) |
| 3 | FORMAT_UNSUPPORTED |
| 4 | BAD_STATE (message not valid in the current state) |
| 5 | MALFORMED |

## 4. Timing rules
| Rule | Value |
|---|---|
| A must send HELLO after connecting within | 3 s (otherwise W closes) |
| Heartbeat: each side sends PING at least every | 1 s |
| Peer considered dead after no valid frame for | 4 s |
| A reconnect backoff | 0.5, 1, 2, 4, 5, 5, … s (reset after a successful HELLO_ACK) |
| W sends STATS every | 1 s while streaming |

## 5. Clock synchronisation & latency
For each PONG answering one of W's PINGs (t1, t4 = W clock; t2, t3 = A clock):
```
rtt    = (t4 − t1) − (t3 − t2)
offset = ((t2 − t1) + (t3 − t4)) / 2        # A_clock − W_clock
```
W keeps the last 8 samples and uses the one with the **smallest RTT** (the least queueing delay).
For an AUDIO packet arriving at W time `ta` with `capture_time_ns = tc ≠ 0`:
```
latency = ta − (tc − offset)               # capture→arrival, error ≤ ±rtt/2
```
A runs the same computation on its own PINGs to show RTT on the phone.

## 6. State machines

### 6.1 Android (sender)
```
           user Connect                     socket connected
 IDLE ───────────────────▶ CONNECTING ─────────────────────▶ HANDSHAKING
  ▲                           ▲   │ connect failed                │ HELLO_ACK OK
  │ user Disconnect           │   ▼                               ▼
  │ (any state: BYE,     RECONNECT_WAIT ◀── link lost ────── READY  (connected, mic off)
  │  close, stop svc)    (backoff timer)       ▲               │  ▲
  │                                            │   user/CONTROL│  │ STREAM_STOP sent
  │                                            │   Start mic   ▼  │
  └──────────────────────────────────── link lost ◀──── STREAMING
```
* HELLO_ACK with status ≠ OK: VERSION_UNSUPPORTED → IDLE with an error shown. BUSY → RECONNECT_WAIT.
* Entering STREAMING: send STREAM_START, start capture immediately (audio may flow before
  the ACK arrives). On STREAM_START_ACK ≠ OK: stop the stream, back to READY, show the error.
* If the mic was on when the link dropped, it is restarted automatically after reconnecting.

### 6.2 Windows (receiver)
```
 LISTENING ── accept ──▶ HANDSHAKING ── valid HELLO ──▶ READY ── STREAM_START OK ──▶ STREAMING
     ▲                       │ 3 s timeout / bad version   ▲ ◀── STREAM_STOP ───────────┘
     └────── socket closed / 4 s silence / BYE ────────────┴──────────────────────────────┘
```
* While a client is connected, W keeps accepting. A new connection whose HELLO carries the
  **same session_id** replaces the old one (W sends BYE(3) on the old socket and closes it).
  A different session_id gets HELLO_ACK(BUSY) and is closed.

### 6.3 Reconnection protocol
1. Either side detects loss (socket error, or 4 s without a frame).
2. W closes the socket, returns to LISTENING and keeps the virtual mic outputting silence.
3. A enters RECONNECT_WAIT and retries with backoff, reusing `session_id`.
4. After HELLO_ACK, A sends a fresh STREAM_START (new `stream_id`, `seq` restarts at 0) if the mic was on.
5. W resets per-stream state (jitter buffer, sequence tracking) on every STREAM_START.

### 6.4 Version handling
W answers a frame with `version ≠ 1` with HELLO_ACK(status = VERSION_UNSUPPORTED) encoded as version 1,
then closes. Future versions negotiate by sending HELLO with the highest version they support.

## 7. Buffer management
* **A:** a bounded send queue holds at most 200 ms of audio. When full, drop the oldest packet. The PC sees the gap.
* **W (Phase 2):** stats only. **W (Phase 3+):** jitter buffer with a per-profile target
  (low latency 30 ms, balanced 60 ms, HQ 100 ms), silence/PLC on gaps, and adaptive resampling
  (±500 ppm max) that holds the fill level at the target.

## 8. Profiles (defaults)
| Profile | Codec | Rate | frame_samples | Jitter target |
|---|---|---|---|---|
| 0 Low latency | PCM16 | 24000 | 120 (5 ms) | 30 ms |
| 1 Balanced | PCM16 | 24000 | 240 (10 ms) | 60 ms |
| 2 High quality | PCM16 | 48000 | 480 (10 ms) | 100 ms |

When the preferred rate is not in both masks, A uses the highest common rate at or below it,
then the lowest common rate above it.

## 9. Test vectors
`test-vectors/` contains one `.bin` file per frame plus `vectors.txt`, which lists each vector's
fields. `scripts/gen-test-vectors.ps1` generates them using a third, independent implementation.
Both the C++ and Kotlin test suites must (a) decode each vector to the listed field values and
(b) re-encode those values to exactly the same bytes.
