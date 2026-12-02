#include "demo_phone.h"

#include <array>
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>

#include "../../protocol/micpick_protocol.h"
#include "../../session/clock.h"

namespace micpick::gui {

using namespace proto;

namespace {
struct ProfileFmt {
    uint32_t rate;
    uint16_t frame;
};
constexpr ProfileFmt kProfiles[3] = {{24000, 120}, {24000, 240}, {48000, 480}};
}  // namespace

void RunDemoPhone(std::unique_ptr<Connection> link, const std::atomic<bool>& quit) {
    auto send = [&](const Message& m) { return link->WriteAll(Encode(m)); };
    send(Hello{0xD3A0D3A0D3A0D3A0ull, kCodecMaskPcm16, 0xF, "Demo phone (simulated)", "demo"});

    FrameReader reader;
    std::array<uint8_t, 4096> buf;
    bool micOn = true;
    int profile = 1;
    uint16_t streamId = 0;
    bool streaming = false;
    uint32_t seq = 0;
    uint64_t streamStart = 0, frames = 0;
    double ph440 = 0, phMod = 0;

    auto startStream = [&] {
        const auto f = kProfiles[profile];
        ++streamId;
        send(StreamStart{streamId, 0, 1, f.rate, f.frame, f.rate * 16, uint8_t(profile), 1});
        streaming = true;
        seq = 0;
        frames = 0;
        streamStart = NowNs();
    };
    auto stopStream = [&](uint8_t reason) {
        if (!streaming) return;
        send(StreamStop{streamId, reason});
        streaming = false;
    };

    bool ready = false;
    while (!quit) {
        int n = link->Read(buf, 2);
        if (n < 0) return;
        if (n > 0) reader.Feed({buf.data(), size_t(n)});
        while (auto f = reader.Next()) {
            auto d = DecodePayload(f->type, f->payload);
            auto* m = std::get_if<Message>(&d);
            if (!m) continue;
            if (auto* a = std::get_if<HelloAck>(m)) {
                if (a->status != 0) return;
                ready = true;
                if (micOn) startStream();
            } else if (auto* p = std::get_if<Ping>(m)) {
                const uint64_t t = NowNs();
                send(Pong{p->ping_id, p->t1, t, NowNs()});
            } else if (auto* c = std::get_if<Control>(m)) {
                if (c->command == uint8_t(ControlCommand::StartMic) && !streaming && ready) {
                    micOn = true;
                    startStream();
                } else if (c->command == uint8_t(ControlCommand::StopMic)) {
                    micOn = false;
                    stopStream(3);
                } else if (c->command == uint8_t(ControlCommand::SetProfile) && c->arg <= 2) {
                    profile = c->arg;
                    if (streaming) {
                        stopStream(2);
                        startStream();
                    }
                }
            } else if (std::get_if<Bye>(m)) {
                return;
            }
        }
        if (!streaming) continue;

        // Real-time pacing: emit every packet whose last sample time has passed.
        const auto fmt = kProfiles[profile];
        const uint64_t now = NowNs();
        while (streamStart + (frames + fmt.frame) * 1'000'000'000ull / fmt.rate <= now) {
            Audio a;
            a.stream_id = streamId;
            a.seq = seq++;
            a.capture_time_ns = streamStart + frames * 1'000'000'000ull / fmt.rate;
            a.sample_count = fmt.frame;
            a.data.resize(size_t(fmt.frame) * 2);
            for (uint16_t i = 0; i < fmt.frame; ++i) {
                // 440 Hz tone whose loudness swells like speech (0.35 Hz envelope), plus a 1 kHz
                // beep for 50 ms each second.
                const uint64_t s = frames + i;
                const bool beep = (s % fmt.rate) < fmt.rate / 20;
                const double env = 0.08 + 0.42 * (0.5 + 0.5 * std::sin(phMod));
                const double v = beep ? 0.6 * std::sin(2 * std::numbers::pi * 1000.0 * double(s) / fmt.rate)
                                      : env * std::sin(ph440);
                const auto q = int16_t(std::lround(v * 32767));
                a.data[2 * i] = uint8_t(q);
                a.data[2 * i + 1] = uint8_t(uint16_t(q) >> 8);
                ph440 += 2 * std::numbers::pi * 440.0 / fmt.rate;
                phMod += 2 * std::numbers::pi * 0.35 / fmt.rate;
                if (ph440 > 2 * std::numbers::pi) ph440 -= 2 * std::numbers::pi;
                if (phMod > 2 * std::numbers::pi) phMod -= 2 * std::numbers::pi;
            }
            frames += fmt.frame;
            if (!send(a)) return;
        }
    }
}

}  // namespace micpick::gui
