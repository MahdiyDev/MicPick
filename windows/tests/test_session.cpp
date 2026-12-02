// Session-level tests: clock sync, loss accounting, handshake, heartbeat timeout and the
// one-phone policy, all over an in-memory connection with a simulated phone.
#include <atomic>
#include <chrono>
#include <thread>

#include "../src/session/clock.h"
#include "../src/session/clock_sync.h"
#include "../src/session/receiver_session.h"
#include "../src/session/stream_stats.h"
#include "test_framework.h"

using namespace micpick;
using namespace micpick::proto;

namespace {

// Simulated phone whose monotonic clock is offset from the PC clock by `offset_ns`.
class FakePhone {
public:
    FakePhone(std::unique_ptr<Connection> c, int64_t offset_ns, bool answer_pings = true)
        : c_(std::move(c)), offset_(offset_ns), answer_(answer_pings) {}

    uint64_t Now() const { return NowNs() + static_cast<uint64_t>(offset_); }
    bool Send(const Message& m) { return c_->WriteAll(Encode(m)); }

    // Reads until a message of type T arrives (answering PINGs meanwhile).
    template <typename T>
    std::optional<T> Expect(int timeout_ms = 2000) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        uint8_t buf[4096];
        while (std::chrono::steady_clock::now() < deadline) {
            while (auto f = r_.Next()) {
                auto d = DecodePayload(f->type, f->payload);
                if (!std::holds_alternative<Message>(d)) continue;
                auto& m = std::get<Message>(d);
                if (auto* p = std::get_if<Ping>(&m); p && answer_) {
                    uint64_t t = Now();
                    Send(Pong{p->ping_id, p->t1, t, Now()});
                }
                if (auto* t = std::get_if<T>(&m)) return *t;
            }
            int n = c_->Read(buf, 10);
            if (n < 0) return std::nullopt;
            if (n > 0) r_.Feed({buf, size_t(n)});
        }
        return std::nullopt;
    }
    void Pump(int ms) { (void)Expect<Error>(ms); }  // answer pings for a while
    Connection& conn() { return *c_; }

private:
    std::unique_ptr<Connection> c_;
    FrameReader r_;
    int64_t offset_;
    bool answer_;
};

ReceiverConfig FastConfig() {
    ReceiverConfig c;
    c.server_name = "TEST-PC";
    c.ping_interval_ms = 50;
    c.stats_interval_ms = 300;
    c.peer_timeout_ms = 400;
    c.hello_timeout_ms = 1000;
    return c;
}

Hello MakeHello(uint64_t session) { return Hello{session, kCodecMaskPcm16, 0xF, "Fake Phone", "test"}; }

StreamStart MakeStart(uint16_t id, uint32_t rate) {
    return StreamStart{id, 0, 1, rate, static_cast<uint16_t>(rate / 100), rate * 16, 1, 1};
}

Audio MakeAudio(uint16_t id, uint32_t seq, uint64_t t, uint16_t n) {
    return Audio{id, seq, t, n, std::vector<uint8_t>(size_t(n) * 2, 0)};
}

}  // namespace

TEST(clock_sync_offset_and_min_rtt) {
    ClockSync cs;
    const int64_t off = 5'000'000'000;  // phone is 5 s ahead
    // Sample 1: 10 ms RTT, symmetric.
    CHECK(cs.AddSample(1000, 1000 + off + 5'000'000, 1000 + off + 5'000'000, 1000 + 10'000'000));
    // Sample 2: 40 ms RTT, asymmetric (worse) -> must not be chosen.
    CHECK(cs.AddSample(100'000'000, 100'000'000 + off + 35'000'000, 100'000'000 + off + 35'000'000, 140'000'000));
    auto b = cs.Best();
    REQUIRE(b.has_value());
    CHECK(b->rtt_ns == 10'000'000);
    CHECK(b->offset_ns == off);
    CHECK(*cs.PhoneToPc(7'000'000'000) == 2'000'000'000);
    CHECK(!cs.AddSample(10, 0, 0, 5));  // t4 < t1: impossible
}

TEST(stream_stats_gaps_and_wraparound) {
    StreamStats s;
    s.Reset(0);
    CHECK(s.OnPacket(0, 100, std::nullopt) == 0);
    CHECK(s.OnPacket(1, 100, std::nullopt) == 0);
    CHECK(s.OnPacket(4, 100, 10) == 2);
    CHECK(s.OnPacket(3, 100, std::nullopt) == 0);  // old packet
    CHECK(s.out_of_order() == 1);
    StreamStats w;
    w.Reset(0);
    w.OnPacket(0xFFFFFFFEu, 1, std::nullopt);  // first seen mid-stream: earlier ones lost
    CHECK(w.total_lost() == 0xFFFFFFFEu);
    CHECK(w.OnPacket(0xFFFFFFFFu, 1, std::nullopt) == 0);
    CHECK(w.OnPacket(0, 1, std::nullopt) == 0);  // wraps
    auto rep = s.TakeWindow(1'000'000'000);
    CHECK(rep.packets == 4 && rep.lost == 2 && rep.wire_bytes == 400);
    REQUIRE(rep.latency.has_value());
    CHECK(rep.latency->samples == 1 && rep.latency->avg_ns == 10);
}

TEST(latency_summary_percentiles) {
    std::vector<int64_t> v;
    for (int i = 1; i <= 100; ++i) v.push_back(i);
    auto s = StreamStats::Summarize(v);
    CHECK(s.min_ns == 1 && s.max_ns == 100 && s.p95_ns == 95 && s.avg_ns == 50);
}

TEST(session_handshake_stream_loss_latency_and_bye) {
    auto [pcEnd, phoneEnd] = CreateMemoryPipe();
    std::atomic<int> audioCount{0};
    std::atomic<uint32_t> lostSeen{0};
    ReceiverEvents ev;
    ev.on_audio = [&](ReceiverSession&, const Audio&, uint32_t lost, std::optional<int64_t>) {
        ++audioCount;
        lostSeen += lost;
    };
    ReceiverSession s(std::move(pcEnd), FastConfig(), ev);
    EndReason result = EndReason::ProtocolError;
    std::thread pc([&] {
        if (s.AwaitHello()) {
            s.SendHelloAck(Status::Ok);
            result = s.Run();
        }
    });

    const int64_t offset = 7'000'000'000;  // phone clock 7 s ahead of PC clock
    FakePhone phone(std::move(phoneEnd), offset);
    phone.Send(MakeHello(42));
    auto ack = phone.Expect<HelloAck>();
    REQUIRE(ack.has_value());
    CHECK(ack->status == 0);
    CHECK(ack->server_name == "TEST-PC");

    phone.Pump(250);  // let several PING/PONG clock-sync rounds happen
    phone.Send(MakeStart(3, 48000));
    auto sack = phone.Expect<StreamStartAck>();
    REQUIRE(sack.has_value());
    CHECK(sack->status == 0 && sack->stream_id == 3);

    for (uint32_t seq : {0u, 1u, 2u, 5u}) phone.Send(MakeAudio(3, seq, phone.Now(), 480));
    phone.Send(MakeAudio(9, 6, phone.Now(), 480));  // wrong stream id: ignored
    phone.Send(Audio{3, 6, phone.Now(), 480, std::vector<uint8_t>(10)});  // wrong size: malformed

    // A STATS window may close before all packets arrived; wait for the one that has them.
    std::optional<Stats> stats;
    for (int i = 0; i < 5; ++i) {
        stats = phone.Expect<Stats>(1500);
        if (!stats || stats->packets_received >= 4) break;
    }
    REQUIRE(stats.has_value());
    CHECK(stats->stream_id == 3);
    CHECK(stats->packets_received == 4);
    CHECK(stats->packets_lost == 2);
    // In-process delivery: measured latency must be tiny even though clocks differ by 7 s.
    CHECK(stats->latency_us >= 0 && stats->latency_us < 50'000);
    CHECK(audioCount == 4);
    CHECK(lostSeen == 2);
    auto info = s.Info();
    CHECK(info.malformed == 1);
    REQUIRE(info.clock.has_value());
    CHECK(std::llabs(info.clock->offset_ns - offset) < 20'000'000);

    phone.Send(Bye{0});
    pc.join();
    CHECK(result == EndReason::PeerBye);
}

TEST(session_rejects_unsupported_format) {
    auto [pcEnd, phoneEnd] = CreateMemoryPipe();
    ReceiverSession s(std::move(pcEnd), FastConfig(), {});
    std::thread pc([&] {
        if (s.AwaitHello()) {
            s.SendHelloAck(Status::Ok);
            s.Run();
        }
    });
    FakePhone phone(std::move(phoneEnd), 0);
    phone.Send(MakeHello(1));
    REQUIRE(phone.Expect<HelloAck>().has_value());
    phone.Send(MakeStart(1, 22050));
    auto sack = phone.Expect<StreamStartAck>();
    REQUIRE(sack.has_value());
    CHECK(sack->status == static_cast<uint8_t>(Status::FormatUnsupported));
    phone.Send(Bye{0});
    pc.join();
}

TEST(session_heartbeat_timeout) {
    auto [pcEnd, phoneEnd] = CreateMemoryPipe();
    ReceiverSession s(std::move(pcEnd), FastConfig(), {});
    EndReason result = EndReason::ProtocolError;
    auto t0 = std::chrono::steady_clock::now();
    std::thread pc([&] {
        if (s.AwaitHello()) {
            s.SendHelloAck(Status::Ok);
            result = s.Run();
        }
    });
    FakePhone phone(std::move(phoneEnd), 0, /*answer_pings=*/false);
    phone.Send(MakeHello(1));
    REQUIRE(phone.Expect<HelloAck>().has_value());
    auto bye = phone.Expect<Bye>(3000);  // phone stays silent
    pc.join();
    auto elapsed = std::chrono::steady_clock::now() - t0;
    CHECK(result == EndReason::Timeout);
    REQUIRE(bye.has_value());
    CHECK(bye->reason == 2);
    CHECK(elapsed < std::chrono::milliseconds(2000));
}

TEST(session_hello_timeout) {
    auto [pcEnd, phoneEnd] = CreateMemoryPipe();
    auto cfg = FastConfig();
    cfg.hello_timeout_ms = 200;
    ReceiverSession s(std::move(pcEnd), cfg, {});
    CHECK(!s.AwaitHello().has_value());
}

TEST(session_accepts_stereo_mic_plus_phone_audio) {
    auto [pcEnd, phoneEnd] = CreateMemoryPipe();
    std::atomic<int> audio{0};
    ReceiverEvents ev;
    ev.on_audio = [&](ReceiverSession&, const Audio&, uint32_t, std::optional<int64_t>) { ++audio; };
    ReceiverSession s(std::move(pcEnd), FastConfig(), ev);
    std::thread pc([&] {
        if (s.AwaitHello()) {
            s.SendHelloAck(Status::Ok);
            s.Run();
        }
    });
    FakePhone phone(std::move(phoneEnd), 0);
    phone.Send(MakeHello(1));
    REQUIRE(phone.Expect<HelloAck>().has_value());
    StreamStart st = MakeStart(2, 16000);
    st.channels = 2;
    st.source = 3;
    phone.Send(st);
    auto sack = phone.Expect<StreamStartAck>();
    REQUIRE(sack.has_value());
    CHECK(sack->status == 0);
    // 160 frames x 2 channels: accepted. A mono-sized payload is malformed for a stereo stream.
    phone.Send(Audio{2, 0, 0, 160, std::vector<uint8_t>(160 * 2 * 2)});
    phone.Send(Audio{2, 1, 0, 160, std::vector<uint8_t>(160 * 2)});
    phone.Pump(150);
    CHECK(audio == 1);
    CHECK(s.Info().malformed == 1);
    phone.Send(Bye{0});
    pc.join();
}

TEST(manager_ends_stream_when_link_drops) {
    std::atomic<int> stops{0};
    ReceiverEvents ev;
    ev.on_stream_stop = [&](ReceiverSession&, const StreamStop& st) {
        if (st.stream_id == 4) ++stops;
    };
    SessionManager mgr(FastConfig(), ev);
    auto [pc, ph] = CreateMemoryPipe();
    {
        FakePhone phone(std::move(ph), 0);
        mgr.Adopt(std::move(pc));
        phone.Send(MakeHello(7));
        REQUIRE(phone.Expect<HelloAck>().has_value());
        phone.Send(MakeStart(4, 48000));
        REQUIRE(phone.Expect<StreamStartAck>().has_value());
        phone.conn().Shutdown();  // link lost: no STREAM_STOP, no BYE
    }
    for (int i = 0; i < 100 && stops == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(stops == 1);
}

TEST(manager_busy_and_same_session_replacement) {
    SessionManager mgr(FastConfig(), {});
    auto [pcA, phA] = CreateMemoryPipe();
    auto [pcB, phB] = CreateMemoryPipe();
    auto [pcC, phC] = CreateMemoryPipe();
    FakePhone a(std::move(phA), 0), b(std::move(phB), 0), c(std::move(phC), 0);

    mgr.Adopt(std::move(pcA));
    a.Send(MakeHello(100));
    auto ackA = a.Expect<HelloAck>();
    REQUIRE(ackA.has_value());
    CHECK(ackA->status == 0);

    mgr.Adopt(std::move(pcB));
    b.Send(MakeHello(200));  // different phone
    auto ackB = b.Expect<HelloAck>();
    REQUIRE(ackB.has_value());
    CHECK(ackB->status == static_cast<uint8_t>(Status::Busy));

    mgr.Adopt(std::move(pcC));
    c.Send(MakeHello(100));  // same phone reconnecting
    auto ackC = c.Expect<HelloAck>();
    REQUIRE(ackC.has_value());
    CHECK(ackC->status == 0);
    auto byeA = a.Expect<Bye>();
    REQUIRE(byeA.has_value());
    CHECK(byeA->reason == 3);
    auto active = mgr.Active();
    REQUIRE(active != nullptr);
    CHECK(active->hello().session_id == 100);
}

