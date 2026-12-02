# Measurements (real hardware)

Numbers in ARCHITECTURE.md are design budgets. This table holds real measurements, read from the
`micpick.exe` UI or `micpick-receiver --csv` output (see BUILD_AND_TEST.md). They are short spot checks, not yet long-run tests.

Latency here means **capture→arrival**: the time from the phone's ADC timestamp to arrival at the PC.
It is computed through PING/PONG clock sync, with an error bound of ±RTT/2. It does not yet include the jitter buffer
or the virtual-mic buffering (Phase 3/4).

| Date | Phone (Android ver.) | PC BT radio | Profile | Rate | Wire kbit/s | Loss % | Latency avg / p95 (ms) | RTT (ms) | Distance / notes |
|---|---|---|---|---|---|---|---|---|---|
| 2026-11-29 | Galaxy S25 SM-S931B (Android 17) | Intel Wireless Bluetooth (USB 8087:0033) | Balanced | 24 kHz | 401 (nominal 405) | 0.0 | 37 / 67 | 5 | Same desk. ~10 s window, mic source. |
| 2026-11-29 | Galaxy S25 SM-S931B (Android 17) | Intel Wireless Bluetooth (USB 8087:0033) | High quality | 48 kHz | **740** (needs 789) | 0.0 | 60 / 147 | 6 | Link below required rate: 94 pkt/s instead of 100. The phone's send queue grows towards its 200 ms cap, after which it drops oldest packets. Confirms risk R2: 48 kHz PCM is marginal on this link → Opus (Phase 3). |
