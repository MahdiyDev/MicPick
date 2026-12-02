#include "receiver_session.h"

#include <algorithm>
#include <array>

#include "clock.h"

namespace micpick {

using namespace proto;

const char* EndReasonName(EndReason r) {
    switch (r) {
        case EndReason::PeerClosed: return "peer closed connection";
        case EndReason::Timeout: return "heartbeat timeout";
        case EndReason::PeerBye: return "peer said BYE";
        case EndReason::LocalStop: return "stopped locally";
        case EndReason::ProtocolError: return "protocol error";
    }
    return "?";
}

ReceiverSession::ReceiverSession(std::unique_ptr<Connection> conn, ReceiverConfig cfg, ReceiverEvents ev)
    : conn_(std::move(conn)), cfg_(std::move(cfg)), ev_(std::move(ev)) {}

ReceiverSession::~ReceiverSession() { conn_->Shutdown(); }

void ReceiverSession::Log(const std::string& s) const {
    if (ev_.on_log) ev_.on_log("[" + conn_->PeerName() + "] " + s);
}

bool ReceiverSession::Send(const Message& m) {
    auto bytes = Encode(m);
    return !bytes.empty() && conn_->WriteAll(bytes);
}

bool ReceiverSession::SendControl(const Control& c) { return Send(c); }

bool ReceiverSession::SendHelloAck(Status status) {
    HelloAck a;
    a.status = static_cast<uint8_t>(status);
    a.codec_mask = cfg_.codec_mask;
    a.rate_mask = cfg_.rate_mask;
    a.server_name = cfg_.server_name;
    a.app_version = cfg_.app_version;
    return Send(a);
}

void ReceiverSession::RequestStop(uint8_t bye_reason) {
    if (stop_.exchange(true)) return;
    Send(Bye{bye_reason});
    conn_->Shutdown();
}

SessionInfo ReceiverSession::Info() const {
    std::lock_guard lk(state_mu_);
    SessionInfo i;
    i.peer_name = conn_->PeerName();
    i.hello = hello_;
    i.streaming = streaming_;
    i.stream = stream_;
    i.clock = clock_.Best();
    i.total_packets = stats_.total_packets();
    i.total_lost = stats_.total_lost();
    i.malformed = malformed_;
    i.crc_errors = crc_errors_;
    return i;
}

std::optional<Hello> ReceiverSession::AwaitHello() {
    std::array<uint8_t, 4096> buf;
    const uint64_t deadline = NowNs() + uint64_t(cfg_.hello_timeout_ms) * 1'000'000ull;
    while (!stop_.load()) {
        const uint64_t now = NowNs();
        if (now >= deadline) {
            Log("no HELLO within timeout");
            return std::nullopt;
        }
        int n = conn_->Read(buf, static_cast<int>(std::min<uint64_t>((deadline - now) / 1'000'000ull + 1, 100)));
        if (n < 0) return std::nullopt;
        if (n == 0) continue;
        reader_.Feed({buf.data(), static_cast<size_t>(n)});
        while (auto f = reader_.Next()) {
            if (f->version != kVersion) {
                Log("unsupported protocol version " + std::to_string(f->version));
                SendHelloAck(Status::VersionUnsupported);
                return std::nullopt;
            }
            if (f->type != static_cast<uint8_t>(MsgType::Hello)) continue;  // ignore anything before HELLO
            auto d = DecodePayload(f->type, f->payload);
            if (auto* m = std::get_if<Message>(&d)) {
                hello_ = std::get<Hello>(*m);
                return hello_;
            }
            Log("malformed HELLO");
            return std::nullopt;
        }
    }
    return std::nullopt;
}

EndReason ReceiverSession::Run() {
    std::array<uint8_t, 8192> buf;
    uint64_t now = NowNs();
    uint64_t last_rx = now;
    uint64_t next_ping = now;
    uint64_t next_window = now + uint64_t(cfg_.stats_interval_ms) * 1'000'000ull;
    {
        std::lock_guard lk(state_mu_);
        stats_.Reset(now);
    }

    // Process frames that arrived together with HELLO.
    while (auto f = reader_.Next()) HandleFrame(*f, now);

    while (!end_) {
        if (stop_.load()) {
            end_ = EndReason::LocalStop;
            break;
        }
        int n = conn_->Read(buf, 20);
        now = NowNs();
        if (n < 0) {
            end_ = stop_.load() ? EndReason::LocalStop : EndReason::PeerClosed;
            break;
        }
        if (n > 0) {
            reader_.Feed({buf.data(), static_cast<size_t>(n)});
            while (!end_) {
                auto f = reader_.Next();
                if (!f) break;
                last_rx = now;
                HandleFrame(*f, now);
            }
            std::lock_guard lk(state_mu_);
            crc_errors_ = reader_.crc_errors();
        }
        if (end_) break;

        if (now - last_rx > uint64_t(cfg_.peer_timeout_ms) * 1'000'000ull) {
            Send(Bye{2});
            end_ = EndReason::Timeout;
            break;
        }
        if (now >= next_ping) {
            const uint32_t id = next_ping_id_++;
            const uint64_t t1 = NowNs();
            pending_pings_[id] = t1;
            // Forget pings that were never answered.
            std::erase_if(pending_pings_, [&](const auto& kv) { return id - kv.first > 16; });
            if (!Send(Ping{id, t1})) {
                end_ = EndReason::PeerClosed;
                break;
            }
            next_ping = now + uint64_t(cfg_.ping_interval_ms) * 1'000'000ull;
        }
        if (now >= next_window) {
            WindowReport w;
            bool streaming;
            Stats st;
            {
                std::lock_guard lk(state_mu_);
                w = stats_.TakeWindow(now);
                streaming = streaming_;
                st.stream_id = stream_.stream_id;
                st.packets_received = static_cast<uint32_t>(stats_.total_packets());
                st.packets_lost = static_cast<uint32_t>(stats_.total_lost());
                auto best = clock_.Best();
                st.rtt_us = best ? static_cast<uint32_t>(best->rtt_ns / 1000) : 0;
            }
            st.bytes_per_sec = w.seconds > 0 ? static_cast<uint32_t>(double(w.wire_bytes) / w.seconds) : 0;
            st.latency_us = w.latency ? static_cast<int32_t>(w.latency->avg_ns / 1000) : -1;
            st.buffer_ms = 0;
            if (streaming) Send(st);
            if (ev_.on_window) ev_.on_window(*this, w, Info());
            next_window = now + uint64_t(cfg_.stats_interval_ms) * 1'000'000ull;
        }
    }
    conn_->Shutdown();
    return *end_;
}

void ReceiverSession::HandleFrame(const RawFrame& f, uint64_t arrival_ns) {
    const size_t wire = f.payload.size() + kFrameOverhead;
    if (f.version != kVersion) {
        SendHelloAck(Status::VersionUnsupported);
        end_ = EndReason::ProtocolError;
        return;
    }
    auto d = DecodePayload(f.type, f.payload);
    if (auto* e = std::get_if<DecodeError>(&d)) {
        if (*e == DecodeError::Malformed) {
            std::lock_guard lk(state_mu_);
            ++malformed_;
        }
        return;  // unknown types are ignored
    }
    Message& m = std::get<Message>(d);

    if (auto* a = std::get_if<Audio>(&m)) {
        std::optional<int64_t> latency;
        uint32_t lost = 0;
        {
            std::lock_guard lk(state_mu_);
            if (!streaming_ || a->stream_id != stream_.stream_id) {
                stats_.OnOtherBytes(wire);
                return;
            }
            const size_t expect = size_t(a->sample_count) * stream_.channels * 2;
            if (stream_.codec == static_cast<uint8_t>(Codec::Pcm16) && a->data.size() != expect) {
                ++malformed_;
                return;
            }
            if (a->capture_time_ns != 0)
                if (auto pc = clock_.PhoneToPc(a->capture_time_ns))
                    latency = static_cast<int64_t>(arrival_ns - *pc);
            lost = stats_.OnPacket(a->seq, wire, latency);
        }
        if (ev_.on_audio) ev_.on_audio(*this, *a, lost, latency);
        return;
    }

    {
        std::lock_guard lk(state_mu_);
        stats_.OnOtherBytes(wire);
    }

    if (auto* p = std::get_if<Ping>(&m)) {
        Send(Pong{p->ping_id, p->t1, arrival_ns, NowNs()});
    } else if (auto* po = std::get_if<Pong>(&m)) {
        auto it = pending_pings_.find(po->ping_id);
        if (it != pending_pings_.end() && it->second == po->t1) {
            std::lock_guard lk(state_mu_);
            clock_.AddSample(po->t1, po->t2, po->t3, arrival_ns);
            pending_pings_.erase(it);
        }
    } else if (auto* s = std::get_if<StreamStart>(&m)) {
        const bool ok = (s->channels == 1 || s->channels == 2) && s->frame_samples > 0 && s->codec <= 31 &&
                        (cfg_.codec_mask & (1u << s->codec)) && (cfg_.rate_mask & RateToMaskBit(s->sample_rate));
        Send(StreamStartAck{s->stream_id, static_cast<uint8_t>(ok ? Status::Ok : Status::FormatUnsupported)});
        if (!ok) {
            Log("rejected stream format: codec " + std::to_string(s->codec) + ", " + std::to_string(s->sample_rate) +
                " Hz, " + std::to_string(s->channels) + " ch");
            return;
        }
        {
            std::lock_guard lk(state_mu_);
            streaming_ = true;
            stream_ = *s;
            stats_.Reset(arrival_ns);
        }
        if (ev_.on_stream_start) ev_.on_stream_start(*this, *s);
    } else if (auto* st = std::get_if<StreamStop>(&m)) {
        bool was;
        {
            std::lock_guard lk(state_mu_);
            was = streaming_ && st->stream_id == stream_.stream_id;
            if (was) streaming_ = false;
        }
        if (was && ev_.on_stream_stop) ev_.on_stream_stop(*this, *st);
    } else if (std::get_if<Bye>(&m)) {
        end_ = EndReason::PeerBye;
    } else if (auto* e = std::get_if<Error>(&m)) {
        Log("peer error " + std::to_string(e->code) + ": " + e->message);
    }
    // HELLO after handshake, HELLO_ACK, STREAM_START_ACK, CONTROL, STATS are not valid A->W
    // traffic here and are ignored.
}

// ---------------------------------------------------------------------------------------

SessionManager::SessionManager(ReceiverConfig cfg, ReceiverEvents ev) : cfg_(std::move(cfg)), ev_(std::move(ev)) {}

SessionManager::~SessionManager() {
    StopAll();
    std::list<std::thread> ts;
    {
        std::lock_guard lk(mu_);
        ts.swap(threads_);
    }
    for (auto& t : ts)
        if (t.joinable()) t.join();
}

void SessionManager::StopAll() {
    std::list<std::shared_ptr<ReceiverSession>> all;
    {
        std::lock_guard lk(mu_);
        all = all_;
    }
    for (auto& s : all) s->RequestStop(1);
}

std::shared_ptr<ReceiverSession> SessionManager::Active() const {
    std::lock_guard lk(mu_);
    return active_;
}

void SessionManager::Reap() {
    // mu_ held by caller
    for (auto it = threads_.begin(); it != threads_.end();) {
        auto f = std::find(finished_.begin(), finished_.end(), it->get_id());
        if (f != finished_.end()) {
            it->join();
            finished_.erase(f);
            it = threads_.erase(it);
        } else {
            ++it;
        }
    }
}

void SessionManager::Adopt(std::unique_ptr<Connection> conn) {
    auto s = std::make_shared<ReceiverSession>(std::move(conn), cfg_, ev_);
    std::lock_guard lk(mu_);
    Reap();
    all_.push_back(s);
    threads_.emplace_back([this, s] { Serve(s); });
}

void SessionManager::Serve(std::shared_ptr<ReceiverSession> s) {
    auto log = [&](const std::string& m) {
        if (ev_.on_log) ev_.on_log(m);
    };
    log("connection from " + s->peer_name());
    if (auto hello = s->AwaitHello()) {
        std::shared_ptr<ReceiverSession> replaced;
        bool busy = false;
        {
            std::lock_guard lk(mu_);
            if (active_ && active_->hello().session_id != hello->session_id) {
                busy = true;
            } else {
                replaced = active_;
                active_ = s;
            }
        }
        if (busy) {
            log("rejecting " + s->peer_name() + ": another phone is connected");
            s->SendHelloAck(proto::Status::Busy);
        } else {
            if (replaced) {
                log("same phone reconnected; replacing stale connection");
                replaced->RequestStop(3);
            }
            s->SendHelloAck(proto::Status::Ok);
            log("handshake OK: \"" + hello->device_name + "\" app " + hello->app_version);
            EndReason r = s->Run();
            log("session ended: " + std::string(EndReasonName(r)));
            bool current;
            {
                std::lock_guard lk(mu_);
                current = active_ == s;
                if (current) active_.reset();
            }
            // A dropped link never delivers STREAM_STOP: end the stream here so listeners close
            // recordings. Skipped for a replaced session, whose successor may already be streaming.
            if (current) {
                const SessionInfo info = s->Info();
                if (info.streaming && ev_.on_stream_stop)
                    ev_.on_stream_stop(*s, proto::StreamStop{info.stream.stream_id, 1});
            }
        }
    }
    std::lock_guard lk(mu_);
    all_.remove(s);
    finished_.push_back(std::this_thread::get_id());
}

}  // namespace micpick
